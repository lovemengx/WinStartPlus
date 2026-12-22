#pragma once
#include <windows.h>
#include <string>

inline constexpr GUID winStartPlusTap = {
    0xb27e96dc, 0x98c7, 0x4912, {0xba, 0x16, 0x4c, 0x21, 0x96, 0x35, 0x79, 0xc2}};

inline bool isStartHost(DWORD pid) {
    auto p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p)
        return false;
    wchar_t path[MAX_PATH]{}, dir[MAX_PATH]{};
    DWORD size = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(p, 0, path, &size) && GetWindowsDirectoryW(dir, MAX_PATH);
    CloseHandle(p);
    auto expected =
        std::wstring(dir) +
        L"\\SystemApps\\Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy\\StartMenuExperienceHost.exe";
    DWORD a = 0, b = 0;
    return ok && !_wcsicmp(path, expected.c_str()) && ProcessIdToSessionId(pid, &a) &&
           ProcessIdToSessionId(GetCurrentProcessId(), &b) && a == b;
}
inline constexpr wchar_t controllerClass[] = L"WinStartPlus.Controller.b27e96dc";
inline constexpr UINT notifyStatus = WM_APP + 27;
inline constexpr UINT notifyTray = WM_APP + 28;
inline constexpr wchar_t stateProp[] = L"WinStartPlus.State";
inline constexpr wchar_t revisionProp[] = L"WinStartPlus.Revision";
inline constexpr wchar_t probeProp[] = L"WinStartPlus.Preview";
inline constexpr wchar_t brand[] = L"WinStartPlus v0.5.9";
