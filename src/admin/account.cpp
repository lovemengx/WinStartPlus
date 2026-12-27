#include "account.h"
#include <sddl.h>
#include <malloc.h>
#include <memory>

namespace plusmenu::admin {
std::wstring currentSid() {
    Account a;
    return accountFromToken(GetCurrentProcessToken(), a) ? a.sid : std::wstring{};
}
bool validSidText(const std::wstring& sid) {
    if (sid.empty() || sid.size() > 184)
        return false;
    PSID raw{};
    if (!ConvertStringSidToSidW(sid.c_str(), &raw) || !raw)
        return false;
    LocalFree(raw);
    return true;
}
bool isSystemSid(const std::wstring& sid) {
    return sid == L"S-1-5-18";
}
bool accountFromToken(HANDLE token, Account& out) {
    out = {};
    DWORD bytes{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
    if (!bytes)
        return false;
    std::unique_ptr<BYTE[]> user(new BYTE[bytes]);
    if (!GetTokenInformation(token, TokenUser, user.get(), bytes, &bytes))
        return false;
    auto sid = reinterpret_cast<TOKEN_USER*>(user.get())->User.Sid;
    LPWSTR text{};
    if (!ConvertSidToStringSidW(sid, &text))
        return false;
    out.sid = text;
    LocalFree(text);
    TOKEN_ELEVATION elevation{};
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &bytes))
        out.elevated = elevation.TokenIsElevated != 0;
    DWORD session{};
    if (GetTokenInformation(token, TokenSessionId, &session, sizeof(session), &bytes))
        out.session = session;
    TOKEN_STATISTICS stats{};
    if (!GetTokenInformation(token, TokenStatistics, &stats, sizeof(stats), &bytes))
        return false;
    out.logonId = stats.AuthenticationId;
    out.system = isSystemSid(out.sid);
    return true;
}
bool processImage(DWORD pid, std::wstring& out) {
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p)
        return false;
    std::wstring image(32768, L'\0');
    DWORD n = DWORD(image.size());
    bool ok = QueryFullProcessImageNameW(p, 0, image.data(), &n);
    CloseHandle(p);
    if (!ok || !n)
        return false;
    image.resize(n);
    out = std::move(image);
    return true;
}
bool accountFromProcess(DWORD pid, Account& out) {
    out = {};
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), token{};
    if (!p)
        return false;
    FILETIME created{}, exited{}, kernel{}, user{};
    bool haveTimes = GetProcessTimes(p, &created, &exited, &kernel, &user) != FALSE;
    bool ok = OpenProcessToken(p, TOKEN_QUERY, &token);
    CloseHandle(p);
    if (!ok)
        return false;
    ok = accountFromToken(token, out);
    CloseHandle(token);
    if (!ok || !haveTimes)
        return false;
    out.created = (ULONGLONG(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    out.image.clear();
    processImage(pid, out.image);
    DWORD session{};
    if (ProcessIdToSessionId(pid, &session))
        out.processSession = session;
    else
        out.processSession = 0xFFFFFFFF;
    return !out.sid.empty();
}
bool enablePrivilege(const wchar_t* name) {
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return false;
    LUID luid{};
    bool ok = LookupPrivilegeValueW(nullptr, name, &luid) != FALSE;
    if (ok) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) &&
             GetLastError() == ERROR_SUCCESS;
    }
    CloseHandle(token);
    return ok;
}
} // namespace plusmenu::admin
