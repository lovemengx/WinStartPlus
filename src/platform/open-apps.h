#pragma once
#include "cleanup.h"
#include <windows.h>
#include <appmodel.h>
#include <shlobj.h>
#include <shellapi.h>
#include <propkey.h>
#include <winrt/base.h>
#include <map>
#include <algorithm>
#include <set>
#include <vector>
#include <dwmapi.h>
#include <string>

namespace plusmenu {
struct AppIdLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

struct AppWindow {
    HWND hwnd;
    DWORD pid;
    DWORD reserved{};

    // WINDOWPLACEMENT 对普通窗口使用工作区坐标，工具窗口使用屏幕坐标。
    static RECT relocated(RECT normal, const MONITORINFO& from, const MONITORINFO& to, bool tool) {
        auto axis = [](LONG& lo, LONG& hi, LONG origin, LONG destination, LONG space) {
            LONG length = std::min(hi - lo, space);
            lo = destination + std::clamp(lo - origin, 0L, space - length);
            hi = lo + length;
        };
        auto& source = tool ? from.rcWork : from.rcMonitor;
        auto& target = tool ? to.rcWork : to.rcMonitor;
        axis(normal.left, normal.right, source.left, target.left, to.rcWork.right - to.rcWork.left);
        axis(normal.top, normal.bottom, source.top, target.top, to.rcWork.bottom - to.rcWork.top);
        return normal;
    }

    enum class Move {
        Unchanged,
        Moved,
        Denied
    };

    Move moveTo(HMONITOR destination) const {
        auto source = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (!destination || source == destination)
            return Move::Unchanged;
        MONITORINFO from{}, to{};
        from.cbSize = to.cbSize = sizeof(from);
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!GetMonitorInfoW(source, &from) || !GetMonitorInfoW(destination, &to) ||
            !GetWindowPlacement(hwnd, &placement) || IsRectEmpty(&placement.rcNormalPosition))
            return Move::Unchanged;
        bool maximize = placement.showCmd == SW_SHOWMAXIMIZED || (placement.flags & WPF_RESTORETOMAXIMIZED);
        placement.rcNormalPosition =
            relocated(placement.rcNormalPosition, from, to,
                      (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0);
        placement.ptMaxPosition = {-1, -1};
        placement.flags = WPF_ASYNCWINDOWPLACEMENT;
        placement.showCmd = SW_SHOWNORMAL;
        // 两次操作按顺序交给目标线程，避免在原屏最大化或阻塞开始菜单。
        if (!SetWindowPlacement(hwnd, &placement))
            return GetLastError() == ERROR_ACCESS_DENIED ? Move::Denied : Move::Unchanged;
        if (maximize)
            ShowWindowAsync(hwnd, SW_MAXIMIZE);
        return Move::Moved;
    }

    // 仅跨屏请求被拒绝时返回 false，由托盘决定是否发起系统授权。
    bool activate(HMONITOR destination = nullptr) const {
        if (!valid())
            return true;
        auto result = moveTo(destination);
        if (result == Move::Denied)
            return false;
        // 管理员控制台可能拒绝普通权限进程的 ShowWindowAsync。
        // 让目标窗口处理系统菜单的“还原”命令，避免阻塞开始菜单线程。
        if (result == Move::Unchanged && IsIconic(hwnd) && !ShowWindowAsync(hwnd, SW_RESTORE) && valid() &&
            IsIconic(hwnd))
            PostMessageW(hwnd, WM_SYSCOMMAND, SC_RESTORE, 0);
        SetForegroundWindow(hwnd);
        return true;
    }

    bool valid() const {
        DWORD current{};
        if (!GetWindowThreadProcessId(hwnd, &current) || current != pid || !IsWindowVisible(hwnd))
            return false;
        DWORD cloaked{};
        DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        return !cloaked;
    }
};

struct OpenApps {
    struct Process {
        std::wstring id, path;
    };
    std::map<DWORD, Process> processes;
    std::map<std::wstring, std::vector<AppWindow>, AppIdLess> windows;

    // 先列出标识匹配项，再补上只有路径的窗口。同一 HWND 最多出现一次。
    std::vector<AppWindow> matches(const std::wstring& id, const std::wstring& target) const {
        std::vector<AppWindow> result;
        std::set<HWND> seen;
        for (auto key : {&id, &target}) {
            if (auto it = windows.find(*key); it != windows.end())
                for (auto app : it->second)
                    if (seen.insert(app.hwnd).second)
                        result.push_back(app);
        }
        return result;
    }
    void record(const std::wstring& key, AppWindow window) {
        if (key.empty())
            return;
        auto& entries = windows[key];
        if (entries.empty() || entries.back().hwnd != window.hwnd)
            entries.push_back(window);
    }

    void recordApp(AppWindow app, const std::wstring& windowId, const Process& process) {
        // 同一宿主可承载不同应用。显式标识优先，不把另一应用的窗口挂到共用路径上。
        const auto& id = windowId.empty() ? process.id : windowId;
        record(id.empty() ? process.path : id, app);
    }

    static Process identify(DWORD pid) {
        Process result;
        winrt::handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (!process)
            return result;
        wchar_t id[256]{};
        UINT32 size = ARRAYSIZE(id);
        if (GetApplicationUserModelId(process.get(), &size, id) == ERROR_SUCCESS)
            result.id = id;
        std::wstring path(32768, L'\0');
        DWORD length = DWORD(path.size());
        if (QueryFullProcessImageNameW(process.get(), 0, path.data(), &length))
            result.path.assign(path.data(), length);
        return result;
    }

    void add(HWND window) {
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        AppWindow app{window, pid};
        if (!pid || pid == GetCurrentProcessId() || window == GetShellWindow() || !app.valid())
            return;
        auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        if (!(style & WS_EX_APPWINDOW) &&
            ((style & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) || GetWindow(window, GW_OWNER)))
            return;
        wchar_t name[64]{};
        GetClassNameW(window, name, ARRAYSIZE(name));
        if (!wcscmp(name, L"Shell_TrayWnd") || !wcscmp(name, L"Shell_SecondaryTrayWnd") ||
            !wcscmp(name, L"WorkerW"))
            return;
        std::wstring windowId;
        winrt::com_ptr<IPropertyStore> store;
        if (SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(store.put())))) {
            constexpr PROPERTYKEY property = INIT_PKEY_AppUserModel_ID;
            PROPVARIANT value{};
            ScopeExit clear([&] { PropVariantClear(&value); });
            if (SUCCEEDED(store->GetValue(property, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
                windowId = value.pwszVal;
        }
        auto [it, inserted] = processes.try_emplace(pid);
        if (inserted)
            it->second = identify(pid);
        recordApp(app, windowId, it->second);
    }
    static BOOL CALLBACK collect(HWND window, LPARAM data) noexcept {
        try {
            reinterpret_cast<OpenApps*>(data)->add(window);
        } catch (...) {
        }
        return TRUE;
    }
};
} // namespace plusmenu
