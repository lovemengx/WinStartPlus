#pragma once
#include "../identity.h"
#include <filesystem>

namespace plusmenu {
inline constexpr UINT startDismissMs = 220;

inline bool dismissStart(HWND foreground) {
    // Windows 11 打开开始菜单时也可能由 SearchHost 持有键盘焦点。
    if (!foreground || GetForegroundWindow() != foreground)
        return false;
    DWORD pid{};
    GetWindowThreadProcessId(foreground, &pid);
    wchar_t path[MAX_PATH]{};
    DWORD count = MAX_PATH;
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process) {
        QueryFullProcessImageNameW(process, 0, path, &count);
        CloseHandle(process);
    }
    if ((isStartHost(pid) || !_wcsicmp(std::filesystem::path(path).filename().c_str(), L"SearchHost.exe")) &&
        GetForegroundWindow() == foreground) {
        INPUT escape[2]{};
        for (auto& key : escape) {
            key.type = INPUT_KEYBOARD;
            key.ki.wVk = VK_ESCAPE;
        }
        escape[1].ki.dwFlags = KEYEVENTF_KEYUP;
        return SendInput(2, escape, sizeof(INPUT)) == 2;
    }
    return false;
}
} // namespace plusmenu
