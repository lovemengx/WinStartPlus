#include "elevation.h"
#include "installer.h"
#include "transaction.h"
#include "../platform/cleanup.h"
#include "../identity.h"
#include <shellapi.h>
#include <objbase.h>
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
} // namespace

Install startInstall(HWND owner, const Release& r) {
    if (!needsPermission())
        return Install::Direct;
    if (worker || !parseVersion(r.tag) || !r.installable())
        return Install::Failed;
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
    auto path = executable();
    auto dir = path.parent_path();
    auto args = L"--install-update " + std::to_wstring(GetCurrentProcessId()) + L" " + id + L" " + r.tag +
                L" " + std::to_wstring(r.size) + L" " + r.digest;
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.hwnd = owner;
    info.lpVerb = L"runas";
    info.lpFile = path.c_str();
    info.lpDirectory = dir.c_str();
    info.lpParameters = args.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info))
        return GetLastError() == ERROR_CANCELLED ? Install::Cancelled : Install::Failed;
    ch->process.reset(info.hProcess);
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
    std::wstring id, extra;
    if (!(input >> pid >> id >> release.tag >> release.size >> release.digest) || input >> extra || !pid ||
        id.size() != 38 || !release.installable())
        return 1;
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
    if (WaitForSingleObject(parent.process.get(), 0) != WAIT_TIMEOUT || !install(release, bytes))
        return 1;
    // 只向已验证的托盘进程移交这个旧映像的删除权，不开放安装目录。
    if (auto mapped = transaction().retiredImage()) {
        HANDLE local{};
        if (!DuplicateHandle(GetCurrentProcess(), mapped, parent.process.get(), &local,
                             DELETE | FILE_READ_ATTRIBUTES, FALSE, 0)) {
            transaction().rollback();
            return 1;
        }
        parent.status->retired = local;
    }
    InterlockedExchange(&parent.status->ready, 1);
    while (!parent.status->decision && WaitForSingleObject(parent.process.get(), 50) == WAIT_TIMEOUT) {
    }
    if (parent.status->decision != 1)
        return transaction().rollback() ? 0 : 1;
    // 备份是独立的临时副本，不再被父进程或安装进程的映像映射占用。
    transaction().commit();
    return 0;
} catch (...) {
    return 1;
}
} // namespace plusmenu::update
