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

void Session::refreshRunning() {
    if (!scanning.expired() || (marks.empty() && folderMarks.empty()) ||
        (phase != 1 && GetTickCount64() < nextScan))
        return;
    auto pins = std::make_shared<std::map<Key, Key>>();
    for (auto group : {&marks, &folderMarks})
        for (auto& [key, mark] : *group) {
            auto it = targets.find(key);
            pins->emplace(key, it == targets.end() ? Key{} : it->second);
        }
    scanning = pins;
    nextScan = GetTickCount64() + 1500;
    scanWindows(weak_from_this(), std::move(pins));
}

fire_and_forget Session::scanWindows(std::weak_ptr<Session> weak, std::shared_ptr<std::map<Key, Key>> pins) {
    try {
        apartment_context ui;
        co_await resume_background();
        OpenApps apps;
        EnumWindows(OpenApps::collect, reinterpret_cast<LPARAM>(&apps));
        decltype(running) open;
        for (auto& [key, target] : *pins) {
            auto id = key.substr(7);
            if (target.empty()) {
                target = id;
                if (key.starts_with(L"tile-W~"))
                    try {
                        auto path = pinTarget(key);
                        if (path.is_absolute() && !_wcsicmp(path.extension().c_str(), L".exe"))
                            target = path.native();
                    } catch (...) {
                    }
            }
            if (auto windows = apps.matches(id, target); !windows.empty())
                open.emplace(key, std::move(windows));
        }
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
fire_and_forget Session::switchRunning(std::weak_ptr<Session> weak, Key key, Key target) {
    try {
        apartment_context ui;
        auto foreground = GetForegroundWindow();
        co_await resume_background();
        OpenApps apps;
        EnumWindows(OpenApps::collect, reinterpret_cast<LPARAM>(&apps));
        auto windows = apps.matches(key.substr(7), target);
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
                                 SMTO_ABORTIFHUNG | SMTO_BLOCK, 1500, &result) || !result)
            co_return;
        // 系统菜单尚未释放前台权限时，托盘不能自行抢到焦点。由前台宿主完成交接。
        co_await ui;
        HWND picker = reinterpret_cast<HWND>(result);
        DWORD owner{};
        if (GetWindowThreadProcessId(picker, &owner) && owner == trayPid && GetForegroundWindow() == current)
            SetForegroundWindow(picker);
    } catch (...) {
    }
}
} // namespace plusmenu::ui
