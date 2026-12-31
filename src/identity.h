#pragma once
#include <windows.h>
#include <string>
#include "version.h"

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
inline std::wstring teardownEventName(HWND controller) {
    return L"Local\\WinStartPlus.Teardown." + std::to_wstring(reinterpret_cast<UINT_PTR>(controller));
}
inline constexpr wchar_t controllerClass[] = L"WinStartPlus.Controller.b27e96dc";
inline constexpr UINT notifyStatus = WM_APP + 27;
inline constexpr UINT notifyTray = WM_APP + 28;
inline constexpr wchar_t stateProp[] = L"WinStartPlus.State";
inline constexpr wchar_t probeProp[] = L"WinStartPlus.Preview";
inline constexpr wchar_t brand[] = L"WinStartPlus v" WSP_WIDE(WSP_VERSION_TEXT);
inline constexpr UINT notifyUpdate = WM_APP + 29;
inline constexpr ULONG_PTR pickerLight = 0x57535010, pickerDark = 0x57535011;
inline constexpr UINT notifyShortcut = WM_APP + 30;
inline constexpr UINT observeCatalog = WM_APP + 34, notifyAppCatalogChange = WM_APP + 35;
inline constexpr wchar_t appsRevision[] = L"WinStartPlus.AppsRevision";
inline constexpr UINT notifyCatalog = WM_APP + 33;
inline constexpr UINT notifyAdminTile = WM_APP + 32;
inline constexpr wchar_t updateProp[] = L"WinStartPlus.Update";
namespace footerUpdate {
// 单个窗口属性同时携带下载目标的三段版本号和进度，避免跨进程传递指针。
inline constexpr UINT_PTR pack(unsigned major, unsigned minor, unsigned patch, int state) {
    return (UINT_PTR(major) << 40) | (UINT_PTR(minor) << 24) | (UINT_PTR(patch) << 8) | UINT_PTR(state);
}
inline std::wstring target(UINT_PTR packed) {
    return L"v" + std::to_wstring((packed >> 40) & 65535) + L"." + std::to_wstring((packed >> 24) & 65535) +
           L"." + std::to_wstring((packed >> 8) & 65535);
}
inline constexpr int available = 1, downloading = 2, checking = 103, restarting = 104;
} // namespace footerUpdate
