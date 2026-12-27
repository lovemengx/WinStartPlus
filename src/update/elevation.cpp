#include "elevation.h"
#include "installer.h"
#include "transaction.h"
#include "../platform/cleanup.h"
#include "../identity.h"
#include "../platform/authorization.h"
#include "../admin/broker.h"
#include "../admin/target.h"
#include "../admin/policy.h"
#include <objbase.h>
#include <winsvc.h>
#include <memory>
#include <sstream>

namespace plusmenu::update {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
// 只传递进度与事务状态。安装目录和下载地址均由子进程自行确定。
struct Status {
    volatile LONG progress, ready, decision;
    HANDLE retired;
};
struct Channel {
    Handle mapping{nullptr, CloseHandle};
    Handle process{nullptr, CloseHandle};
    Status* status{};
    bool map(HANDLE raw) {
        mapping.reset(raw);
        if (mapping)
            status = static_cast<Status*>(MapViewOfFile(raw, FILE_MAP_WRITE, 0, 0, sizeof(Status)));
        return status != nullptr;
    }
    ~Channel() {
        if (status)
            UnmapViewOfFile(status);
    }
};
std::unique_ptr<Channel> worker;
std::wstring channelName(const std::wstring& id) {
    return L"Local\\WinStartPlus.Update." + id;
}

bool needsPermission() {
    auto stage = executable().wstring() + L".probe-" + std::to_wstring(GetCurrentProcessId());
    HANDLE file = CreateFileW(stage.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(file);
    file = CreateFileW(executable().c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(file);
    return false;
}
// 新版托盘就绪且事务提交后，把同一新版映像同步到受保护服务副本。
bool refreshBrokerImage(const fs::path& newImage, const std::wstring& approvedHash) {
    auto active = plusmenu::admin::serviceExecutable();
    if (active.empty()) return true;
    if (!std::filesystem::exists(newImage)) return false;
    plusmenu::admin::FileFingerprint expected, stagedPrint;
    if (!plusmenu::admin::inspectFile(newImage.wstring(), expected) || expected.hash != approvedHash)
        return false;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE service = OpenServiceW(scm, plusmenu::admin::serviceName, SERVICE_QUERY_STATUS | SERVICE_STOP | SERVICE_START);
    if (!service) { CloseServiceHandle(scm); return false; }
    struct CloseService { SC_HANDLE scm, service; ~CloseService(){ CloseServiceHandle(service); CloseServiceHandle(scm); } } close{scm,service};
    SERVICE_STATUS status{};
    auto getStatus = [&]{ return QueryServiceStatus(service, &status) != FALSE; };
    auto waitState = [&](DWORD wanted, int attempts) { for (int i=0;i<attempts;++i) { if(!getStatus()) return false; if(status.dwCurrentState==wanted) return true; Sleep(100); } return getStatus() && status.dwCurrentState==wanted; };
    if (!getStatus()) return false;
    bool wasRunning = status.dwCurrentState == SERVICE_RUNNING;
    if (status.dwCurrentState != SERVICE_STOPPED) {
        if (ControlService(service, SERVICE_CONTROL_STOP, &status) || GetLastError() == ERROR_SERVICE_NOT_ACTIVE) {
            if (!waitState(SERVICE_STOPPED, 120)) { if(wasRunning) StartServiceW(service, 0, nullptr); return false; }
        } else return false;
    }
    auto restoreOld = [&](const fs::path& backup, const fs::path& staged) {
        DeleteFileW(staged.c_str());
        if (getStatus() && status.dwCurrentState != SERVICE_STOPPED) {
            ControlService(service, SERVICE_CONTROL_STOP, &status);
            waitState(SERVICE_STOPPED, 80);
        }
        if (std::filesystem::exists(backup)) {
            for (int i = 0; i < 20 && !DeleteFileW(active.c_str()); ++i) {
                if (GetLastError() == ERROR_FILE_NOT_FOUND) break;
                Sleep(50);
            }
            if (MoveFileExW(backup.c_str(), active.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) &&
                (StartServiceW(service, 0, nullptr) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING))
                waitState(SERVICE_RUNNING, 80);
        } else if (wasRunning) {
            StartServiceW(service, 0, nullptr); waitState(SERVICE_RUNNING, 80);
        }
        return false;
    };
    auto backup = active + L".update-backup-" + std::to_wstring(GetCurrentProcessId());
    auto staged = active + L".update-new-" + std::to_wstring(GetCurrentProcessId());
    DeleteFileW(backup.c_str()); DeleteFileW(staged.c_str());
    if (!CopyFileW(newImage.c_str(), staged.c_str(), TRUE)) return restoreOld(backup, staged);
    if (!plusmenu::admin::inspectFile(staged, stagedPrint) ||
        CompareStringOrdinal(expected.hash.c_str(), 64, stagedPrint.hash.c_str(), 64, TRUE) != CSTR_EQUAL)
        return restoreOld(backup, staged);
    if (!MoveFileExW(active.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return restoreOld(backup, staged);
    if (!MoveFileExW(staged.c_str(), active.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return restoreOld(backup, staged);
    if (!StartServiceW(service, 0, nullptr) && GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) return restoreOld(backup, staged);
    // 多观察一个轮询周期，避免只把短暂启动误判为健康。
    if (!waitState(SERVICE_RUNNING, 80) || !getStatus() || status.dwCurrentState != SERVICE_RUNNING) return restoreOld(backup, staged);
    Sleep(150);
    if (!getStatus() || status.dwCurrentState != SERVICE_RUNNING) return restoreOld(backup, staged);
    DeleteFileW(backup.c_str());
    return true;
}
} // namespace

Install startInstall(HWND owner, const Release& r) {
    if (worker || !parseVersion(r.tag) || !r.installable())
        return Install::Failed;
    auto mode = plusmenu::admin::queryMode();
    const bool active = mode.status == plusmenu::admin::Status::Active;
    if (!active && !needsPermission())
        return Install::Direct;
    GUID guid{};
    wchar_t id[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, 40))
        return Install::Failed;
    auto ch = std::make_unique<Channel>();
    auto raw = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Status),
                                  channelName(id).c_str());
    bool exists = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!ch->map(raw) || exists)
        return Install::Failed;
    ch->status->progress = footerUpdate::downloading;
    HANDLE child{};
    bool rebind = active;
    if (active) {
        DWORD childPid{};
        auto status = plusmenu::admin::installUpdateApproved(id, r.tag, r.digest, r.size, childPid);
        if (status == plusmenu::admin::Status::Ok) {
            ch->process.reset(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, childPid));
            if (!ch->process)
                return Install::Failed;
            worker = std::move(ch);
            return Install::Pending;
        }
        if (status != plusmenu::admin::Status::Disabled && status != plusmenu::admin::Status::Unavailable &&
            status != plusmenu::admin::Status::NotAuthorized)
            return Install::Failed;
        if (status == plusmenu::admin::Status::Disabled)
            rebind = false;
    }
    auto error = Authorization::install(owner, guid, r, child, rebind);
    if (error)
        return error == ERROR_CANCELLED ? Install::Cancelled : Install::Failed;
    ch->process.reset(child);
    if (!ch->process)
        return Install::Failed;
    worker = std::move(ch);
    return Install::Pending;
}

Install pollInstall(int& progress) {
    if (!worker)
        return Install::Failed;
    if (WaitForSingleObject(worker->process.get(), 0) != WAIT_TIMEOUT) {
        worker.reset();
        return Install::Failed;
    }
    progress = worker->status->progress;
    return worker->status->ready ? Install::Ready : Install::Pending;
}

HANDLE takeRetiredImage() {
    if (!worker)
        return transaction().takeRetiredImage();
    return std::exchange(worker->status->retired, nullptr);
}

bool finishInstall(bool commit) {
    if (!worker)
        return false;
    auto ch = std::move(worker);
    InterlockedExchange(&ch->status->decision, commit ? 1 : -1);
    if (commit)
        return true;
    DWORD result{};
    return WaitForSingleObject(ch->process.get(), 5000) == WAIT_OBJECT_0 &&
           GetExitCodeProcess(ch->process.get(), &result) && result == 0;
}

bool rollback() {
    return worker ? finishInstall(false) : transaction().rollback();
}

int installWorker(const wchar_t* args) try {
    std::wistringstream input(args);
    DWORD pid{};
    Release release;
    std::wstring id, option;
    if (!(input >> pid >> id >> release.tag >> release.size >> release.digest) || !pid ||
        id.size() != 38 || !release.installable())
        return 1;
    bool trackAdmin = false;
    if (input >> option) {
        if (option != L"rebind" || input >> option) return 1;
        trackAdmin = true;
    }
    GUID guid{};
    auto version = parseVersion(release.tag);
    wchar_t canonical[40]{};
    if (id.front() != L'{' || FAILED(CLSIDFromString(id.c_str(), &guid)) ||
        !StringFromGUID2(guid, canonical, 40) || id != canonical || !version ||
        *version <= parseVersion(WSP_WIDE(WSP_VERSION_TEXT)).value())
        return 1;
    Channel parent;
    parent.process.reset(
        OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_DUP_HANDLE, FALSE, pid));
    wchar_t image[32768]{};
    DWORD count = 32768, session{}, own{};
    auto target = executable();
    if (!parent.process || !ProcessIdToSessionId(pid, &session) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &own) || session != own ||
        !QueryFullProcessImageNameW(parent.process.get(), 0, image, &count) ||
        _wcsicmp(target.c_str(), image) ||
        !parent.map(OpenFileMappingW(FILE_MAP_WRITE, FALSE, channelName(id).c_str())))
        return 1;
    // 不接收外部文件、目标路径或启动命令。只下载官方仓库中用户选定的版本。
    auto bytes = download(release, [&](int value) { InterlockedExchange(&parent.status->progress, value); });
    tryCleanup([] { cleanCommitted(); });
    plusmenu::admin::FileFingerprint oldImage;
    const auto nextHash = release.digest.substr(7);
    if (trackAdmin && (!plusmenu::admin::inspectFile(target.wstring(), oldImage) ||
                       !plusmenu::admin::prepareRebind(pid, release.digest)))
        return 1;
    if (WaitForSingleObject(parent.process.get(), 0) != WAIT_TIMEOUT || !install(release, bytes))
        return 1;
    if (trackAdmin && !plusmenu::admin::rebindApproved(nextHash)) {
        transaction().rollback();
        return 1;
    }
    auto restore = [&] {
        return transaction().rollback() && (!trackAdmin || plusmenu::admin::rebindApproved(oldImage.hash));
    };
    // 只向已验证的托盘进程移交这个旧映像的删除权，不开放安装目录。
    if (auto mapped = transaction().retiredImage()) {
        HANDLE local{};
        if (!DuplicateHandle(GetCurrentProcess(), mapped, parent.process.get(), &local,
                             DELETE | FILE_READ_ATTRIBUTES, FALSE, 0)) {
            restore();
            return 1;
        }
        parent.status->retired = local;
    }
    InterlockedExchange(&parent.status->ready, 1);
    while (!parent.status->decision && WaitForSingleObject(parent.process.get(), 50) == WAIT_TIMEOUT) {
    }
    if (parent.status->decision != 1)
        return restore() ? 0 : 1;
    // 备份是独立的临时副本，不再被父进程或安装进程的映像映射占用。
    transaction().commit();
    if (trackAdmin)
        tryCleanup([&] { refreshBrokerImage(target, nextHash); });
    return 0;
} catch (...) {
    return 1;
}
} // namespace plusmenu::update
