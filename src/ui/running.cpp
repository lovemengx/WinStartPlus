#include "session.h"
#include "../platform/open-apps.h"

namespace plusmenu::ui {
void Session::updateMark(const Key& key, RunningMark& mark) {
    auto it = running.find(key);
    WindowDots dots(it == running.end() ? 0 : it->second.size(), state.tile());
    if (dots.count == mark.count)
        return;
    if (dots.count) {
        GeometryGroup group;
        // 圆角端点和矩形重叠的部分也要填充。
        group.FillRule(FillRule::Nonzero);
        auto children = group.Children();
        auto circle = [&](float x, float radius) {
            EllipseGeometry dot;
            dot.Center({x, dots.diameter * .5f});
            dot.RadiusX(radius);
            dot.RadiusY(radius);
            children.Append(dot);
        };
        if (int line = dots.lineWidth()) {
            RectangleGeometry bar;
            bar.Rect({1, (dots.diameter - 2) * .5f, float(line - 2), 2});
            children.Append(bar);
            circle(1, 1);
            circle(float(line - 1), 1);
        }
        const float radius = dots.diameter * .5f;
        for (int i = 0; i < dots.circles(); ++i)
            circle(dots.width() - radius - i * dots.pitch, radius);
        mark.shape.Data(group);
        mark.shape.Width(dots.width());
        mark.shape.Height(dots.diameter);
    }
    if (!dots.count || !mark.count)
        mark.shape.Visibility(dots.count ? Visibility::Visible : Visibility::Collapsed);
    mark.count = dots.count;
}

static std::shared_ptr<const LaunchArgs> shortcutArgs(const Key& key) {
    auto id = key.substr(7);
    std::filesystem::path path(id);
    if (path.is_absolute() && !_wcsicmp(path.extension().c_str(), L".exe"))
        return std::make_shared<const LaunchArgs>();
    auto name = path.is_absolute() ? id : L"shell:AppsFolder\\" + id;
    com_ptr<IShellItem2> item;
    if (FAILED(SHCreateItemFromParsingName(name.c_str(), nullptr, IID_PPV_ARGS(item.put()))))
        return {};
    constexpr PROPERTYKEY property = INIT_PKEY_Link_Arguments;
    PROPVARIANT value{};
    ScopeExit clear([&] { PropVariantClear(&value); });
    if (FAILED(item->GetProperty(property, &value)))
        return {};
    if (value.vt == VT_EMPTY || value.vt == VT_NULL)
        return std::make_shared<const LaunchArgs>();
    if (value.vt != VT_LPWSTR || !value.pwszVal)
        return {};
    auto args = launchArgs((Key(L"app.exe ") + value.pwszVal).c_str());
    return args ? std::make_shared<const LaunchArgs>(std::move(*args)) : nullptr;
}

void Session::refreshRunning() {
    if (!scanning.expired() || (marks.empty() && folderMarks.empty()) ||
        (phase != 1 && GetTickCount64() < nextScan))
        return;
    auto pins = std::make_shared<WindowTargets>();
    bool changed = false;
    auto include = [&](const Key& key) {
        auto it = targets.find(key);
        changed |= it == targets.end();
        pins->try_emplace(key, it == targets.end() ? WindowTarget{} : it->second);
    };
    for (auto group : {&marks, &folderMarks})
        for (auto& [key, mark] : *group)
            include(key);
    // 折叠分组不会改变同一可执行文件的快捷方式归属。
    for (auto& key : ids)
        if (key.starts_with(L"tile-W~") && !pins->contains(key))
            include(key);
    changed |= pins->size() != targets.size();
    scanning = pins;
    nextScan = GetTickCount64() + 1500;
    scanWindows(weak_from_this(), std::move(pins), changed);
}

fire_and_forget Session::scanWindows(std::weak_ptr<Session> weak, std::shared_ptr<WindowTargets> pins,
                                     bool changed) {
    try {
        apartment_context ui;
        co_await resume_background();
        OpenApps apps;
        EnumWindows(OpenApps::collect, reinterpret_cast<LPARAM>(&apps));
        if (changed) {
            for (auto& [key, target] : *pins) {
                if (!target.path.empty() || !key.starts_with(L"tile-W~"))
                    continue;
                try {
                    auto path = pinTarget(key);
                    if (path.is_absolute() && !_wcsicmp(path.extension().c_str(), L".exe"))
                        target.path = path.native();
                } catch (...) {
                    // 解析失败时仍可使用应用标识。
                }
            }
            groupTargets(*pins, shortcutArgs);
        }
        WindowMatcher matcher(apps);
        decltype(running) open;
        for (auto& [key, target] : *pins)
            if (auto windows = matcher.matches(key.substr(7), target); !windows.empty())
                open.emplace(key, std::move(windows));
        co_await ui;
        auto s = weak.lock();
        if (!s || !s->active)
            co_return;
        s->targets = std::move(*pins);
        s->running = std::move(open);
        for (auto group : {&s->marks, &s->folderMarks})
            for (auto& [key, mark] : *group)
                s->updateMark(key, mark);
    } catch (...) {
        // 宿主退出时 UI 上下文可能已断开。
    }
}
// 右键菜单打开期间窗口可能增减。重新枚举后再决定直接激活还是显示选择器。
fire_and_forget Session::switchRunning(std::weak_ptr<Session> weak, Key key, WindowTarget target) {
    try {
        apartment_context ui;
        auto foreground = GetForegroundWindow();
        co_await resume_background();
        OpenApps apps;
        EnumWindows(OpenApps::collect, reinterpret_cast<LPARAM>(&apps));
        auto windows = WindowMatcher(apps).matches(key.substr(7), target);
        co_await ui;
        auto s = weak.lock();
        // XAML 关闭右键菜单后，焦点可能从弹出窗口返回宿主的主窗口。
        auto current = GetForegroundWindow();
        DWORD pid{};
        GetWindowThreadProcessId(current, &pid);
        if (!s || !s->active || (current != foreground && pid != GetCurrentProcessId()))
            co_return;
        if (windows.size() == 1 &&
            windows.front().activate(MonitorFromWindow(current, MONITOR_DEFAULTTONEAREST)))
            co_return;
        if (windows.empty() || windows.size() > MAXDWORD / sizeof(AppWindow))
            co_return;
        // 开始菜单收起时系统会隐藏宿主的所有窗口。只把窗口标识交给托盘，不传标题或画面。
        auto controller = s->controller;
        DWORD trayPid{};
        if (!GetWindowThreadProcessId(controller, &trayPid))
            co_return;
        AllowSetForegroundWindow(trayPid);
        auto theme = s->main.ActualTheme() == ElementTheme::Dark ? pickerDark : pickerLight;
        s.reset();
        co_await resume_background();
        COPYDATASTRUCT data{theme, DWORD(windows.size() * sizeof(AppWindow)), windows.data()};
        DWORD_PTR result{};
        if (!SendMessageTimeoutW(controller, WM_COPYDATA, WPARAM(current), LPARAM(&data),
                                 SMTO_ABORTIFHUNG | SMTO_BLOCK, 1500, &result) ||
            !result)
            co_return;
        // 系统菜单尚未释放前台权限时，托盘不能自行抢到焦点。由前台宿主完成交接。
        co_await ui;
        if (windows.size() == 1 && result == TRUE) {
            // 单窗口没有选择器接管前台。由仍在前台的开始菜单直接激活用户选中的窗口。
            auto app = windows.front();
            DWORD activePid{};
            GetWindowThreadProcessId(GetForegroundWindow(), &activePid);
            if (activePid == GetCurrentProcessId() && app.valid())
                SetForegroundWindow(app.hwnd);
            co_return;
        }
        HWND picker = reinterpret_cast<HWND>(result);
        DWORD owner{};
        if (GetWindowThreadProcessId(picker, &owner) && owner == trayPid && GetForegroundWindow() == current)
            SetForegroundWindow(picker);
    } catch (...) {
    }
}
} // namespace plusmenu::ui
