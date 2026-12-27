#include <windows.h>
#include <sddl.h>
#include <shlobj.h>
#include <fstream>
#include <string>
int wmain() {
    TOKEN_ELEVATION e{};
    DWORD n{};
    GetTokenInformation(GetCurrentProcessToken(), TokenElevation, &e, sizeof(e), &n);
    DWORD session{};
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    wchar_t user[256]{};
    DWORD un = 256;
    GetUserNameW(user, &un);
    wchar_t integrity[128] = L"unknown";
    HANDLE token{};
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        DWORD sz = 0;
        GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &sz);
        if (sz) {
            auto b = new BYTE[sz]{};
            if (GetTokenInformation(token, TokenIntegrityLevel, b, sz, &sz)) {
                PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(b)->Label.Sid;
                LPWSTR text{};
                if (ConvertSidToStringSidW(sid, &text)) {
                    wcscpy_s(integrity, text);
                    LocalFree(text);
                }
            }
            delete[] b;
        }
        CloseHandle(token);
    }
    wchar_t app[MAX_PATH]{};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, 0, 0, app);
    std::wstring dir = std::wstring(app) + L"\\WinStartPlus";
    CreateDirectoryW(dir.c_str(), nullptr);
    auto file = dir + L"\\admin-target-marker.txt";
    std::wofstream out(file, std::ios::binary | std::ios::trunc);
    out << "elevated=" << (e.TokenIsElevated ? 1 : 0) << "\nsession=" << session
        << "\npid=" << GetCurrentProcessId() << "\nuser=" << user << "\nintegrity=" << integrity << "\n";
    return 0;
}