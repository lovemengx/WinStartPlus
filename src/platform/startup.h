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
inline bool enabled() {
    wchar_t buf[32768]{};
    DWORD len = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, runPath, L"WinStartPlus", RRF_RT_REG_SZ, nullptr, buf, &len) ==
               ERROR_SUCCESS &&
           launchCommand() == buf;
}
inline LSTATUS toggle() {
    auto cmd = launchCommand();
    return enabled() ? RegDeleteKeyValueW(HKEY_CURRENT_USER, runPath, L"WinStartPlus")
                     : RegSetKeyValueW(HKEY_CURRENT_USER, runPath, L"WinStartPlus", REG_SZ, cmd.c_str(),
                                       DWORD((cmd.size() + 1) * sizeof(wchar_t)));
}
} // namespace plusmenu::startup
