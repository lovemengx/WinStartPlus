#include "../../src/platform/startup.h"
#include <cassert>

void testStartup() {
    using namespace plusmenu::startup;
    auto path = L"Software\\WinStartPlus.Tests-" + std::to_wstring(GetCurrentProcessId());
    HKEY root{};
    DWORD disposition{};
    assert(RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &root,
                           &disposition) == ERROR_SUCCESS);
    assert(disposition == REG_CREATED_NEW_KEY);
    assert(!enabled(root));
    assert(setEnabled(true, root) == ERROR_SUCCESS);
    assert(enabled(root));
    wchar_t exe[MAX_PATH]{}, command[MAX_PATH + 1]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    DWORD size = sizeof(command);
    assert(RegGetValueW(root, runPath, L"WinStartPlus", RRF_RT_REG_SZ, nullptr, command, &size) ==
           ERROR_SUCCESS);
    assert(std::wstring(L"\"") + exe + L"\"" == command);
    for (DWORD state : {3u, 7u, 2u, 6u}) {
        DWORD data[3]{state};
        assert(RegSetKeyValueW(root, approvalPath, L"WinStartPlus", REG_BINARY, data, sizeof(data)) ==
               ERROR_SUCCESS);
        assert(enabled(root) == (state == 2 || state == 6));
    }
    assert(setEnabled(false, root) == ERROR_SUCCESS);
    assert(!enabled(root));
    assert(RegGetValueW(root, runPath, L"WinStartPlus", RRF_RT_ANY, nullptr, nullptr, nullptr) ==
           ERROR_FILE_NOT_FOUND);
    assert(scheduleCacheCleanup(root) == ERROR_SUCCESS);
    size = sizeof(command);
    assert(RegGetValueW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
                        L"WinStartPlus.Cleanup", RRF_RT_REG_SZ, nullptr, command, &size) == ERROR_SUCCESS);
    assert(command == launchCommand() + L" --cleanup-dlls" && !enabled(root));
    RegCloseKey(root);
    assert(RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()) == ERROR_SUCCESS);
}
