#include "../../src/platform/startup.h"
#include "../../src/platform/tile-request.h"
#include "../../src/platform/host-status.h"
#include <cassert>
#include <cstdio>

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

static void testAuthorization() {
    using plusmenu::Authorization;
    assert(Authorization::validTile(L"tile-W~C:\\Program Files\\Example\\Example.exe"));
    assert(Authorization::validTile(L"tile-W~Microsoft.Windows.Example"));
    assert(Authorization::validTile(L"tile-P~Package_family!App"));
    for (const auto* key :
         {L"", L"tile-W~", L"tile-X~bad", L"tile-W~https://example.com", L"tile-W~C:relative.exe",
          L"tile-W~\\\\server\\app.exe", L"tile-W~\"C:\\example.exe\" /extra", L"tile-P~C:\\example.exe"}) {
        assert(Authorization::launchTile(key) == ERROR_INVALID_PARAMETER);
    }
    std::wstring embedded = L"tile-W~Example";
    embedded.push_back(0);
    embedded += L"Extra";
    assert(!Authorization::validTile(embedded));
    assert(Authorization::moveWindow(nullptr, 0, nullptr) == ERROR_INVALID_PARAMETER);
    HANDLE child{};
    assert(Authorization::install(nullptr, GUID{}, {}, child) == ERROR_INVALID_PARAMETER && !child);
    plusmenu::TileRequest server;
    assert(server.listen());
    auto pid = GetCurrentProcessId();
    assert(!plusmenu::TileRequest::send(pid, L"tile-X~fake"));
    const std::wstring key = L"tile-W~Microsoft.Windows.Example";
    auto sender = plusmenu::TileRequest::send(pid, key);
    assert(sender && server.receive(pid + 1).empty());
    for (int i = 0; i < 3; ++i) {
        sender = plusmenu::TileRequest::send(pid, key);
        assert(sender && server.receive(pid) == key);
        assert(server.receive(pid).empty());
    }
}

void testStartup() {
    testAuthorization();
    testHostStatus();
    using namespace plusmenu::startup;
    auto path = L"Software\\WinStartPlus.Tests-" + std::to_wstring(GetCurrentProcessId());
    HKEY root{};
    DWORD disposition{};
    auto created = RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &root,
                                   &disposition);
    if (created == ERROR_ACCESS_DENIED) {
        std::fprintf(stderr, "Startup registry assertions skipped: registry access denied by the test environment\n");
        return;
    }
    assert(created == ERROR_SUCCESS);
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
