#include "migration.h"
#include "transaction.h"
#include "../admin/account.h"
#include "../admin/broker.h"
#include "../admin/policy.h"
#include "../admin/target.h"
#include "../identity.h"
#include "../platform/cleanup.h"
#include <shellapi.h>
#include <winsvc.h>
#include <fstream>
#include <sstream>

namespace plusmenu::update {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
using Service = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, decltype(&CloseServiceHandle)>;
constexpr int installed = 0, unchanged = 1, restored = 2, recoveryFailed = 3;

struct Signals {
    Handle ready{nullptr, CloseHandle}, accept{nullptr, CloseHandle}, reject{nullptr, CloseHandle};
    bool connect(DWORD pid, bool create) {
        auto prefix = L"Local\\WinStartPlus.Migration." + std::to_wstring(pid);
        auto event = [&](const wchar_t* suffix) -> HANDLE {
            auto name = prefix + suffix;
            if (!create)
                return OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, name.c_str());
            auto raw = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
            if (raw && GetLastError() == ERROR_ALREADY_EXISTS) {
                CloseHandle(raw);
                return nullptr;
            }
            return raw;
        };
        ready.reset(event(L".Ready"));
        accept.reset(event(L".Accept"));
        reject.reset(event(L".Reject"));
        return ready && accept && reject;
    }
};

bool older(const std::wstring& path) {
    DWORD ignored{};
    auto size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!size || size > 1024 * 1024)
        return false;
    std::vector<BYTE> bytes(size);
    void* raw{};
    UINT length{};
    if (!GetFileVersionInfoW(path.c_str(), 0, size, bytes.data()) ||
        !VerQueryValueW(bytes.data(), L"\\", &raw, &length) || length < sizeof(VS_FIXEDFILEINFO))
        return false;
    auto& info = *static_cast<VS_FIXEDFILEINFO*>(raw);
    Version previous{HIWORD(info.dwProductVersionMS), LOWORD(info.dwProductVersionMS),
                     HIWORD(info.dwProductVersionLS)};
    auto current = parseVersion(WSP_WIDE(WSP_VERSION_TEXT));
    return current && previous < *current && validImage(path, previous);
}

bool trayInfo(HWND window, DWORD& pid, admin::Account& tray) {
    auto progress = UINT_PTR(GetPropW(window, updateProp)) & 255;
    return window && GetPropW(window, stateProp) && !GetPropW(window, probeProp) &&
           progress <= footerUpdate::available && GetWindowThreadProcessId(window, &pid) &&
           admin::accountFromProcess(pid, tray) && !tray.elevated && !tray.system &&
           tray.session == tray.processSession && older(tray.image);
}

bool serviceState(SC_HANDLE service, DWORD wanted) {
    SERVICE_STATUS status{};
    for (int i = 0; i < 150; ++i) {
        if (!QueryServiceStatus(service, &status))
            return false;
        if (status.dwCurrentState == wanted)
            return true;
        Sleep(100);
    }
    return false;
}

bool stop(SC_HANDLE service) {
    SERVICE_STATUS status{};
    return (ControlService(service, SERVICE_CONTROL_STOP, &status) ||
            GetLastError() == ERROR_SERVICE_NOT_ACTIVE) && serviceState(service, SERVICE_STOPPED);
}

bool start(SC_HANDLE service) {
    return (StartServiceW(service, 0, nullptr) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING) &&
           serviceState(service, SERVICE_RUNNING);
}

bool runTray(const std::wstring& path, bool upgraded) {
    std::wstring command = L"\"" + path + (upgraded ? L"\" --migrated" : L"\" --restored");
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        fs::path(path).parent_path().c_str(), &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    Handle child(pi.hProcess, CloseHandle);
    for (int i = 0; i < 200; ++i) {
        if (WaitForSingleObject(child.get(), 100) != WAIT_TIMEOUT)
            return false;
        auto window = FindWindowW(controllerClass, nullptr);
        DWORD pid{};
        if (window && GetWindowThreadProcessId(window, &pid) && pid == pi.dwProcessId &&
            GetPropW(window, stateProp))
            return true;
    }
    TerminateProcess(child.get(), 1);
    WaitForSingleObject(child.get(), 5000);
    return false;
}

bool matches(const std::wstring& path, const std::wstring& hash) {
    admin::FileFingerprint image;
    return admin::inspectFile(path, image) && !_wcsicmp(path.c_str(), image.path.c_str()) &&
           image.hash == hash;
}
} // namespace

bool canMigrate(HWND prior) {
    DWORD pid{};
    admin::Account tray, self;
    if (!admin::accountFromToken(GetCurrentProcessToken(), self) || self.elevated ||
        !trayInfo(prior, pid, tray) || tray.sid != self.sid || tray.session != self.session)
        return false;
    Service manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT), CloseServiceHandle);
    if (!manager)
        return false;
    Service service(OpenServiceW(manager.get(), admin::serviceName, SERVICE_QUERY_STATUS), CloseServiceHandle);
    SERVICE_STATUS status{};
    return service && QueryServiceStatus(service.get(), &status) && status.dwCurrentState == SERVICE_RUNNING;
}

Migration migrate(HWND prior) {
    Signals signals;
    DWORD pid{};
    admin::Account tray;
    admin::FileFingerprint source, original;
    HANDLE raw{};
    if (!canMigrate(prior) || !trayInfo(prior, pid, tray) || !signals.connect(GetCurrentProcessId(), true) ||
        !admin::inspectFile(tray.image, original) || !admin::inspectFile(executable().wstring(), source, &raw))
        return Migration::Unchanged;
    Handle lock(raw, CloseHandle);
    auto args = std::wstring(migrationCommand) + std::to_wstring(GetCurrentProcessId()) + L" " +
                std::to_wstring(pid);
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = source.path.c_str();
    info.lpParameters = args.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info))
        return GetLastError() == ERROR_CANCELLED ? Migration::Cancelled : Migration::Unchanged;
    Handle helper(info.hProcess, CloseHandle);
    HANDLE wait[]{helper.get(), signals.ready.get()};
    bool launched = false;
    if (WaitForMultipleObjects(2, wait, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        launched = matches(original.path, source.hash) && runTray(original.path, true);
        SetEvent(launched ? signals.accept.get() : signals.reject.get());
    }
    DWORD result{};
    if (WaitForSingleObject(helper.get(), INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(helper.get(), &result))
        return Migration::Failed;
    if (result == installed && launched)
        return Migration::Updated;
    if (result == restored && matches(original.path, original.hash) && runTray(original.path, false))
        return Migration::Restored;
    return result == unchanged ? Migration::Unchanged : Migration::Failed;
}

// 旧代理无法理解 PrepareRebind。仅由用户确认提权的新版本执行迁移，命令行不接收路径或安装包。
int migrationWorker(const wchar_t* args) try {
    DWORD parentPid{}, oldPid{}, owner{};
    std::wistringstream input(args);
    std::wstring extra;
    admin::Account self, parent, tray;
    HWND window = FindWindowW(controllerClass, nullptr);
    if (!(input >> parentPid >> oldPid) || input >> extra || !oldPid || !parentPid ||
        !admin::accountFromToken(GetCurrentProcessToken(), self) || !self.elevated || self.system ||
        !admin::accountFromProcess(parentPid, parent) || parent.elevated || parent.sid != self.sid ||
        parent.session != self.session || parent.processSession != self.session ||
        !trayInfo(window, owner, tray) || owner != oldPid || tray.sid != self.sid ||
        tray.session != self.session || tray.logonId.LowPart != parent.logonId.LowPart ||
        tray.logonId.HighPart != parent.logonId.HighPart)
        return unchanged;
    Handle launcher(OpenProcess(SYNCHRONIZE, FALSE, parentPid), CloseHandle);
    Handle old(OpenProcess(SYNCHRONIZE, FALSE, oldPid), CloseHandle);
    Signals signals;
    admin::FileFingerprint source, parentImage;
    HANDLE raw{};
    if (!launcher || !old || !signals.connect(parentPid, false) ||
        !admin::inspectFile(parent.image, parentImage) ||
        !admin::inspectFile(executable().wstring(), source, &raw))
        return unchanged;
    Handle lock(raw, CloseHandle);
    const auto version = parseVersion(WSP_WIDE(WSP_VERSION_TEXT));
    if (!admin::fingerprintMatches(source, parentImage) || !version || !validImage(source.path, *version))
        return unchanged;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(raw, &size) || size.QuadPart <= 0 || size.QuadPart > 64 * 1024 * 1024)
        return unchanged;
    std::string bytes(size_t(size.QuadPart), '\0');
    DWORD read{};
    if (!ReadFile(raw, bytes.data(), DWORD(bytes.size()), &read, nullptr) || read != bytes.size())
        return unchanged;
    Release release{L"", L"", L"v" WSP_WIDE(WSP_VERSION_TEXT), L"sha256:" + source.hash, bytes.size()};
    if (sha256(bytes) != release.digest)
        return unchanged;

    // 只接受系统服务和受保护策略中共同登记的原始映像，拒绝降级、路径替换及未授权用户。
    Service manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT), CloseServiceHandle);
    if (!manager)
        return unchanged;
    Service service(OpenServiceW(manager.get(), admin::serviceName,
                                 SERVICE_QUERY_STATUS | SERVICE_STOP | SERVICE_START), CloseServiceHandle);
    SERVICE_STATUS_PROCESS status{};
    DWORD needed{};
    auto broker = admin::serviceExecutable();
    admin::Account system;
    if (!service || !QueryServiceStatusEx(service.get(), SC_STATUS_PROCESS_INFO,
                                          reinterpret_cast<LPBYTE>(&status), sizeof(status), &needed) ||
        status.dwCurrentState != SERVICE_RUNNING || !admin::accountFromProcess(status.dwProcessId, system) ||
        !system.system || _wcsicmp(system.image.c_str(), broker.c_str()) ||
        !admin::ensureProtectedDirectory(admin::protectedDirectory()))
        return unchanged;
    admin::PolicyStore store;
    if (!store.load())
        return unchanged;
    auto found = store.find(self.sid);
    if (!found || _wcsicmp(tray.image.c_str(), found->trayPath.c_str()) ||
        !matches(found->trayPath, found->trayHash) || !matches(broker, found->trayHash))
        return unchanged;
    const auto original = *found;
    auto next = original;
    next.trayHash = source.hash;
    auto expected = L"sha256:" + original.trayHash;
    if (WaitForSingleObject(launcher.get(), 0) != WAIT_TIMEOUT ||
        WaitForSingleObject(old.get(), 0) != WAIT_TIMEOUT ||
        !GetWindowThreadProcessId(window, &owner) || owner != oldPid ||
        !PostMessageW(window, WM_CLOSE, 0, 0) || WaitForSingleObject(old.get(), 20000) != WAIT_OBJECT_0)
        return unchanged;

    Transaction app, agent;
    bool appChanged = false, agentChanged = false, policyChanged = false;
    auto restore = [&]() -> int {
        if (!stop(service.get()))
            return recoveryFailed;
        bool ok = true;
        if (policyChanged) {
            admin::PolicyStore latest;
            if (!latest.load())
                ok = false;
            else {
                auto current = latest.find(self.sid);
                ok = current && current->trayHash == next.trayHash && current->trayPath == next.trayPath &&
                     latest.enroll(original);
            }
        }
        if (agentChanged && !agent.rollback())
            ok = false;
        if (appChanged && !app.rollback())
            ok = false;
        return start(service.get()) && ok ? restored : recoveryFailed;
    };

    try {
        if (!stop(service.get()))
            return restore();
        // 停服后重读，保留其他账户刚刚写入的策略，也不能恢复已撤销的授权。
        admin::PolicyStore current;
        if (!current.load())
            return restore();
        auto registered = current.find(self.sid);
        if (!registered || registered->trayPath != original.trayPath || registered->trayHash != original.trayHash)
            return restore();
        appChanged = app.apply(original.trayPath, release, bytes, expected);
        if (!appChanged)
            return restore();
        agentChanged = agent.apply(broker, release, bytes, expected);
        if (!agentChanged || !matches(broker, source.hash) || !matches(original.trayPath, source.hash))
            return restore();
        policyChanged = current.enroll(next);
        if (!policyChanged || !start(service.get()) || !SetEvent(signals.ready.get()))
            return restore();
        HANDLE wait[]{signals.accept.get(), signals.reject.get(), launcher.get()};
        if (WaitForMultipleObjects(3, wait, FALSE, 35000) != WAIT_OBJECT_0)
            return restore();
        app.commit();
        agent.commit();
        return installed;
    } catch (...) {
        return restore();
    }
} catch (...) {
    return recoveryFailed;
}
} // namespace plusmenu::update
