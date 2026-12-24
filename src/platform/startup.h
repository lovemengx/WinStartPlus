#pragma once
#include <windows.h>
#include <string>
namespace plusmenu::startup {
inline constexpr wchar_t runPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline std::wstring launchCommand() {
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr, exe, 32768);
    return std::wstring(L"\"") + exe + L"\"";
}
inline constexpr wchar_t approvalPath[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
inline bool disabledByWindows(HKEY root = HKEY_CURRENT_USER) {
    DWORD data[3]{};
    DWORD len = sizeof(data);
    return RegGetValueW(root, approvalPath, L"WinStartPlus", RRF_RT_REG_BINARY, nullptr, data, &len) ==
               ERROR_SUCCESS &&
           len >= sizeof(DWORD) && (data[0] == 3 || data[0] == 7);
}
inline bool enabled(HKEY root = HKEY_CURRENT_USER) {
    wchar_t buf[32768]{};
    DWORD len = sizeof(buf);
    return RegGetValueW(root, runPath, L"WinStartPlus", RRF_RT_REG_SZ, nullptr, buf, &len) == ERROR_SUCCESS &&
           !_wcsicmp(launchCommand().c_str(), buf) && !disabledByWindows(root);
}
inline LSTATUS setEnabled(bool enable, HKEY root = HKEY_CURRENT_USER) {
    if (!enable) {
        auto rc = RegDeleteKeyValueW(root, runPath, L"WinStartPlus");
        return rc == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : rc;
    }
    auto cmd = launchCommand();
    if (cmd.size() > 260)
        return ERROR_FILENAME_EXCED_RANGE;
    return RegSetKeyValueW(root, runPath, L"WinStartPlus", REG_SZ, cmd.c_str(),
                           DWORD((cmd.size() + 1) * sizeof(wchar_t)));
}
// 仅在退出后 DLL 被锁定且没有正常登录启动时使用。清理模式不会再次登记。
inline LSTATUS scheduleCacheCleanup(HKEY root = HKEY_CURRENT_USER) {
    auto cmd = launchCommand() + L" --cleanup-dlls";
    if (cmd.size() >= 260)
        return ERROR_FILENAME_EXCED_RANGE;
    return RegSetKeyValueW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
                           L"WinStartPlus.Cleanup", REG_SZ, cmd.c_str(),
                           DWORD((cmd.size() + 1) * sizeof(wchar_t)));
}
} // namespace plusmenu::startup
