#include "../../src/platform/startup.h"
#include "../../src/platform/host-status.h"
#include <cassert>

static void testHostStatus() {
    using namespace plusmenu::hostStatus;
    HANDLE ready = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    HANDLE stopped = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    assert(ready && stopped);
    assert(waitForList(ready, stopped) == S_OK);
    assert(ResetEvent(ready) && SetEvent(stopped));
    assert(waitForList(ready, stopped) == S_FALSE);
    CloseHandle(stopped);
    CloseHandle(ready);

    HWND receiver = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    HWND source = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    assert(receiver && source);
    MSG msg{};
    send(receiver, S_OK);
    assert(PeekMessageW(&msg, receiver, notifyStatus, notifyStatus, PM_REMOVE));
    assert(msg.wParam == GetCurrentProcessId() && msg.lParam == S_OK);
    assert(!take(source));
    // 模拟普通权限宿主无法投递消息时的回传。确认成功值 0 和错误不会混淆。
    for (HRESULT hr : {S_OK, E_FAIL, E_NOINTERFACE}) {
        store(source, GetCurrentProcessId(), hr);
        assert(take(source) == hr);
        assert(!take(source));
    }
    store(source, GetCurrentProcessId() + 1, S_OK);
    assert(!take(source));
    store(source, GetCurrentProcessId(), S_OK);
    store(source, GetCurrentProcessId(), E_FAIL);
    assert(take(source) == E_FAIL);
    DestroyWindow(source);
    DestroyWindow(receiver);
}

void testStartup() {
    testHostStatus();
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
