#pragma once
#include "../identity.h"
#include <shellapi.h>
#include <utility>

namespace plusmenu {
enum class Shortcut : LPARAM {
    none,
    settings,
    devices
};

// 只接受两个固定命令。定时器消息可能已排队，消费后再次到达时不重复启动。
struct ShortcutQueue {
    Shortcut pending = Shortcut::none;
    ULONGLONG ready = 0;

    bool request(LPARAM value, ULONGLONG now) {
        auto command = Shortcut(value);
        if ((command != Shortcut::settings && command != Shortcut::devices) || pending != Shortcut::none ||
            now < ready)
            return false;
        pending = command;
        ready = now + 1500;
        return true;
    }
    Shortcut take() {
        return std::exchange(pending, Shortcut::none);
    }
};

inline bool openShortcut(HWND owner, Shortcut command) {
    wchar_t tool[MAX_PATH]{};
    if (command == Shortcut::devices) {
        auto length = GetSystemDirectoryW(tool, MAX_PATH);
        if (!length || length + ARRAYSIZE(L"\\devmgmt.msc") > MAX_PATH)
            return false;
        wcscat_s(tool, L"\\devmgmt.msc");
    } else if (command != Shortcut::settings)
        return false;

    SHELLEXECUTEINFOW info{sizeof(info)};
    info.hwnd = owner;
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.lpVerb = L"open";
    info.lpFile = command == Shortcut::settings ? L"ms-settings:" : tool;
    info.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&info) || GetLastError() == ERROR_CANCELLED;
}
} // namespace plusmenu
