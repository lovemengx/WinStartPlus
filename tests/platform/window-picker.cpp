#include "../../src/platform/window-picker.h"
#include <cassert>
#include <thread>

using namespace plusmenu;

static void checkPicker() {
    auto module = GetModuleHandleW(nullptr);
    auto source = [&](const wchar_t* title) {
        HWND h = CreateWindowExW(0, L"STATIC", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 20, 480, 300,
                                 nullptr, nullptr, module, nullptr);
        assert(h);
        return AppWindow{h, GetCurrentProcessId()};
    };
    auto a = source(L"A"), b = source(L"B");
    OpenApps apps;
    assert(apps.matches(L"Absent", L"").empty());
    apps.record(L"app", a);
    apps.record(L"APP", a);
    apps.record(L"app", b);
    apps.record(L"special", b);
    auto combined = apps.matches(L"special", L"app");
    assert(combined.size() == 2 && combined[0].hwnd == b.hwnd && combined[1].hwnd == a.hwnd);
    OpenApps shared;
    shared.recordApp(a, L"editor", {L"host", L"shared.exe"});
    shared.recordApp(b, L"", {L"", L"shared.exe"});
    assert(shared.matches(L"editor", L"SHARED.EXE").size() == 2);
    auto other = shared.matches(L"other", L"shared.exe");
    assert(other.size() == 1 && other.front().hwnd == b.hwnd);
    assert(shared.matches(L"host", L"").empty());
    auto both = apps.matches(L"unknown", L"App");
    assert(both.size() == 2 && both[0].hwnd == a.hwnd && both[1].hwnd == b.hwnd);
    WindowPicker picker;
    auto popup = [] { return FindWindowW(L"WinStartPlus.WindowPicker.b27e96dc", L"Test picker"); };
    picker.show(module, {}, false, L"Test picker");
    assert(!popup());
    for (int i = 0; i < 4; ++i) {
        picker.show(module, both, i % 2 != 0, L"Test picker");
        auto h = popup();
        assert(h && IsWindowVisible(h));
        DWORD cloaked{};
        assert(SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && !cloaked);
        RECT bounds{};
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        assert(GetWindowRect(h, &bounds));
        assert(GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &monitor));
        auto work = monitor.rcWork;
        assert(bounds.left >= work.left && bounds.right <= work.right && bounds.top >= work.top &&
               bounds.bottom <= work.bottom);
        assert((GetWindowLongW(h, GWL_STYLE) & (WS_CAPTION | WS_SYSMENU)) == (WS_CAPTION | WS_SYSMENU));
        assert(GetSystemMenu(h, FALSE));
        assert(GetClientRect(h, &bounds));
        if (GetDpiForWindow(h) == 96 && work.right - work.left >= 780 && work.bottom - work.top >= 360) {
            assert(bounds.right - bounds.left == 726 && bounds.bottom - bounds.top == 257);
            assert(picker.liveCount() == 2);
        } else {
            assert(picker.liveCount() >= 1);
        }
        UpdateWindow(h);
        SendMessageW(h, WM_KEYDOWN, VK_RIGHT, 0);
        SendMessageW(h, WM_KEYDOWN, i % 2 ? VK_RETURN : VK_ESCAPE, 0);
        assert(!popup() && picker.liveCount() == 0);
        if (i % 2)
            assert(GetActiveWindow() == b.hwnd);
    }
    std::vector<AppWindow> ten{a, b};
    for (int i = 3; i <= 10; ++i)
        ten.push_back(source(std::to_wstring(i).c_str()));
    picker.show(module, ten, false, L"Test picker");
    auto h = popup();
    assert(h);
    RECT bounds{};
    GetClientRect(h, &bounds);
    if (GetDpiForWindow(h) == 96 && bounds.right == 1089 && bounds.bottom == 731) {
        assert(picker.liveCount() == 9);
        SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
        assert(picker.liveCount() == 7);
        SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
        assert(picker.liveCount() == 9);
    }
    SendMessageW(h, WM_KEYDOWN, VK_END, 0);
    SendMessageW(h, WM_KEYDOWN, VK_RETURN, 0);
    assert(!popup() && GetActiveWindow() == ten.back().hwnd && picker.liveCount() == 0);
    for (size_t i = 2; i < ten.size(); ++i)
        DestroyWindow(ten[i].hwnd);
    DestroyWindow(b.hwnd);
    assert(!b.valid());
    ShowWindow(a.hwnd, SW_MINIMIZE);
    picker.show(module, both, false, L"Test picker");
    assert(!popup());
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        DispatchMessageW(&msg);
    assert(!IsIconic(a.hwnd));
    DestroyWindow(a.hwnd);
}

void testWindowPicker() {
    // 在未切换到前台的独立桌面上测试，不干扰用户的开始菜单和输入焦点。
    auto name = L"WinStartPlusPickerTest" + std::to_wstring(GetCurrentProcessId());
    auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    assert(desktop);
    std::thread worker([&] {
        assert(SetThreadDesktop(desktop));
        checkPicker();
    });
    worker.join();
    assert(CloseDesktop(desktop));
}
