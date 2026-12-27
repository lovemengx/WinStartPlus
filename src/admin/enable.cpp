#include "broker.h"
#include "account.h"
#include "policy.h"
#include "target.h"
#include <bcrypt.h>
#include <winsvc.h>
#include <filesystem>

namespace plusmenu::admin {
namespace {
bool stopDeleteService() {
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager)
        return false;
    SC_HANDLE service = OpenServiceW(manager, serviceName, SERVICE_STOP | DELETE | SERVICE_QUERY_STATUS);
    if (!service) {
        CloseServiceHandle(manager);
        return false;
    }
    SERVICE_STATUS status{};
    ControlService(service, SERVICE_CONTROL_STOP, &status);
    for (int i = 0; i < 80; ++i) {
        QueryServiceStatus(service, &status);
        if (status.dwCurrentState == SERVICE_STOPPED)
            break;
        Sleep(50);
    }
    bool ok = DeleteService(service) != FALSE || GetLastError() == ERROR_SERVICE_MARKED_FOR_DELETE;
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return ok;
}
bool startService() {
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager)
        return false;
    SC_HANDLE service = OpenServiceW(manager, serviceName, SERVICE_START | SERVICE_QUERY_STATUS);
    if (!service) {
        CloseServiceHandle(manager);
        return false;
    }
    bool ok = StartServiceW(service, 0, nullptr) != FALSE || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING;
    if (ok) {
        SERVICE_STATUS status{};
        for (int i = 0; i < 100; ++i) {
            if (QueryServiceStatus(service, &status) && status.dwCurrentState == SERVICE_RUNNING)
                break;
            Sleep(50);
        }
        ok = status.dwCurrentState == SERVICE_RUNNING;
    }
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return ok;
}
bool installService(bool& added) {
    added = false;
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_CREATE_SERVICE);
    if (!manager)
        return false;
    auto exe = serviceExecutable();
    auto binary = L"\"" + exe + L"\" --admin-service";
    SC_HANDLE service =
        CreateServiceW(manager, serviceName, L"WinStartPlus Administrator Broker", SERVICE_ALL_ACCESS,
                       SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, binary.c_str(),
                       nullptr, nullptr, nullptr, nullptr, nullptr);
    if (service)
        added = true;
    else if (GetLastError() == ERROR_SERVICE_EXISTS)
        service = OpenServiceW(manager, serviceName, SERVICE_ALL_ACCESS);
    CloseServiceHandle(manager);
    if (!service)
        return false;
    SERVICE_DESCRIPTIONW description{const_cast<wchar_t*>(
        L"Executes only verified WinStartPlus administrator operations for the authorized interactive user. "
        L"Disabling administrator enhanced mode removes this service.")};
    ChangeServiceConfig2W(service, SERVICE_CONFIG_DESCRIPTION, &description);
    CloseServiceHandle(service);
    return true;
}
bool sameHash(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) == CSTR_EQUAL;
}
} // namespace

int enableHelperMain(const wchar_t* args) {
    Account self;
    if (!accountFromToken(GetCurrentProcessToken(), self) || !self.elevated || isSystemSid(self.sid))
        return 1;
    wchar_t* end{};
    DWORD trayPid = wcstoul(args, &end, 10);
    if (!trayPid || end == args || *end)
        return 1;
    DWORD session{};
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) || session != self.session)
        return 1;
    wchar_t image[32768]{};
    auto length = GetModuleFileNameW(nullptr, image, ARRAYSIZE(image));
    if (!length || length >= ARRAYSIZE(image))
        return 1;
    FileFingerprint helperPrint;
    HANDLE helperFile = INVALID_HANDLE_VALUE;
    if (!inspectFile(image, helperPrint, &helperFile))
        return 1;
    struct CloseFile {
        HANDLE handle;
        ~CloseFile() {
            if (handle != INVALID_HANDLE_VALUE)
                CloseHandle(handle);
        }
    } hold{helperFile};
    Account tray;
    FileFingerprint trayPrint;
    if (!accountFromProcess(trayPid, tray) || tray.sid != self.sid || tray.session != self.session ||
        tray.processSession != tray.session || tray.elevated || tray.system ||
        !inspectFile(tray.image, trayPrint) || !fingerprintMatches(helperPrint, trayPrint))
        return 1;
    // 一次开启即授权增强模式覆盖的全部已验证操作，不再要求逐应用确认。
    auto dir = protectedDirectory();
    auto service = serviceExecutable();
    if (dir.empty() || service.empty() || !ensureProtectedDirectory(dir))
        return 3;
    bool copied = false;
    if (!std::filesystem::exists(service)) {
        if (!CopyFileW(helperPrint.path.c_str(), service.c_str(), TRUE)) {
            DWORD error = GetLastError();
            if (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION &&
                error != ERROR_USER_MAPPED_FILE)
                return 4;
        }
        copied = true;
    }
    FileFingerprint servicePrint;
    if (!inspectFile(service, servicePrint) || !sameHash(helperPrint.hash, servicePrint.hash))
        return 4;
    bool added = false;
    if (!installService(added)) {
        if (copied)
            DeleteFileW(service.c_str());
        return 5;
    }
    auto rollbackNew = [&] {
        if (added) {
            stopDeleteService();
            DeleteFileW(service.c_str());
        }
    };
    if (!startService()) {
        rollbackNew();
        return 6;
    }
    Request request;
    request.kind = Kind::Enroll;
    BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&request.id), sizeof(request.id),
                    BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (!request.id)
        request.id = 1;
    request.enrollment.sid = self.sid;
    request.enrollment.trayPath = helperPrint.path;
    request.enrollment.trayHash = helperPrint.hash;
    auto response = sendRequest(request, 6000);
    if (response.status != Status::Ok) {
        rollbackNew();
        return 7;
    }
    return 0;
}
} // namespace plusmenu::admin
