#include "session.h"
#include "drag-feedback.h"

namespace plusmenu::ui {

void Session::newGroupZone(int x, int y, int width, int height, size_t gap, bool blank) {
    if (height < 1)
        return;
    Border z;
    z.Width(width);
    z.Height(height);
    z.AllowDrop(true);
    z.Background(clearBrush());
    z.IsHitTestVisible(false);
    if (blank)
        blankMenu(z);
    Canvas::SetTop(z, y);
    Canvas::SetLeft(z, x);
    z.DragOver(handler([y, height](Session& s, auto, DragEventArgs e) {
        if (s.drag.empty())
            return;
        hideMoveBadge(e);
        int h = std::min(height, 28);
        s.indicate(y + std::min(6, (height - h) / 2), h);
        e.AcceptedOperation(DataPackageOperation::Move);
        e.Handled(true);
    }));
    z.DragLeave(handler([](Session& s, auto, auto) { s.indicate(-1, 0); }));
    z.Drop(handler([gap](Session& s, auto, DragEventArgs e) {
        if (s.drag.empty())
            return;
        e.AcceptedOperation(DataPackageOperation::Move);
        e.Handled(true);
        s.newGroup(s.drag, gap);
    }));
    overlay.Children().Append(z);
}

void Session::newGroup(Key key, size_t gap) {
    pressed.clear();
    drag.clear();
    dragging = false;
    toggleZones(false);
    if (state.split(key, gap))
        saveState();
}

void Session::dropZone(int x, int y, int w, int h, size_t g, size_t gap, bool blank) {
    if (w <= 0)
        return;
    Border zone;
    zone.Width(w);
    zone.Height(h);
    zone.Background(clearBrush());
    zone.AllowDrop(true);
    Canvas::SetTop(zone, y);
    Canvas::SetLeft(zone, x);
    zone.DragOver(handler([g, gap](Session& s, auto, DragEventArgs e) {
        if (!s.drag.empty() && s.dragGroup < 0) {
            hideMoveBadge(e);
            s.previewMove(g, gap);
            e.AcceptedOperation(DataPackageOperation::Move);
            e.Handled(true);
        }
    }));
    zone.DragLeave(handler([](Session& s, auto, auto) { s.reorder.stopMotion(); }));
    zone.Drop(handler([g, gap](Session& s, auto, DragEventArgs e) {
        s.reorder.stopMotion(false);
        if (s.dragGroup >= 0 || s.drag.empty())
            return;
        s.state.move(s.drag, g, gap);
        e.AcceptedOperation(DataPackageOperation::Move);
        e.Handled(true);
        s.drag.clear();
        s.pressed.clear();
        s.dragging = false;
        s.saveState();
    }));
    zone.IsHitTestVisible(false);
    if (blank)
        blankMenu(zone);
    overlay.Children().Append(zone);
}

void Session::installDrag() {
    DragEventHandler hideBadge = handler([](Session& s, auto, DragEventArgs e) {
        if (!s.drag.empty() || s.transition.fromFolder)
            hideMoveBadge(e);
    });
    auto enter = main.DragEnter(hideBadge);
    auto over = main.DragOver(hideBadge);
    clean.push_back([host = main, enter, over] {
        host.DragEnter(enter);
        host.DragOver(over);
    });
    DragEventHandler observe = handler([](Session& s, auto, DragEventArgs e) {
        if (s.drag.empty())
            return;
        hideMoveBadge(e);
        auto p = e.GetPosition(s.overlay);
        s.observeCenter(s.drag, p.X, p.Y);
    });
    if (auto boxed = observe.try_as<Inspectable>()) {
        list.AddHandler(UIElement::DragOverEvent(), boxed, true);
        clean.push_back([boxed, grid = list] { grid.RemoveHandler(UIElement::DragOverEvent(), boxed); });
    } else {
        auto token = list.DragOver(observe);
        clean.push_back([token, grid = list] { grid.DragOver(token); });
    }
    auto blank = panel.ContextRequested(handler([](Session& s, auto, ContextRequestedEventArgs e) {
        Point p{};
        if (e.Handled() || !e.TryGetPosition(s.list, p))
            return;
        for (auto& [key, slot] : s.slots)
            if (p.X >= slot.X && p.X < slot.X + s.state.tile() && p.Y >= slot.Y &&
                p.Y < slot.Y + s.state.tile())
                return;
        s.showOptions(e);
    }));
    clean.push_back([blank, grid = panel] { grid.ContextRequested(blank); });
    PointerEventHandler press = handler([](Session& s, auto, PointerRoutedEventArgs e) {
        s.hideTileName();
        auto point = e.GetCurrentPoint(s.list);
        auto pos = point.Position();
        for (auto& [key, p] : s.slots) {
            if (pos.X < p.X || pos.Y < p.Y || pos.X >= p.X + s.state.pitch() || pos.Y >= p.Y + s.state.row())
                continue;
            if (point.Properties().IsRightButtonPressed()) {
                s.context = key;
                s.lastPopup = {};
                s.warmupTicks = 8;
                s.timer.Interval(std::chrono::milliseconds(16));
            }
            if (!s.state.locked && point.Properties().IsLeftButtonPressed()) {
                s.pressed = key;
                s.mergeTarget.clear();
                s.mergeSource.clear();
                GetCursorPos(&s.firstPoint);
                s.dragging = false;
            }
            break;
        }
    });
    if (auto boxed = press.try_as<Inspectable>()) {
        list.AddHandler(UIElement::PointerPressedEvent(), boxed, true);
        clean.push_back(
            [boxed, grid = list] { grid.RemoveHandler(UIElement::PointerPressedEvent(), boxed); });
    } else {
        auto token = list.PointerPressed(press);
        clean.push_back([token, grid = list] { grid.PointerPressed(token); });
    }
    auto start = list.DragItemsStarting(handler([](Session& s, auto, DragItemsStartingEventArgs e) {
        s.restoreClick();
        if (s.state.locked) {
            e.Cancel(true);
            return;
        }
        if (e.Items().Size()) {
            if (s.transition.released || s.revealAt || s.reorderPending)
                s.clearDragSurface();
            auto c = s.list.ContainerFromItem(e.Items().GetAt(0)).try_as<FE>();
            if (c)
                s.drag = AutomationProperties::GetAutomationId(c);
            if (s.drag.empty())
                s.drag = s.pressed;
            s.dragging = true;
            s.timer.Interval(std::chrono::milliseconds(16));
            s.toggleZones(true);
        }
    }));
    auto stop = list.DragItemsCompleted(handler([](Session& s, auto, auto) {
        if (!s.drag.empty()) {
            s.rememberMerge(s.drag);
            if (s.mergeSource == s.drag && GetTickCount64() - s.mergeTime < 150)
                s.settleFolder();
        }
        if (!s.transition.released && !s.reorderPending && !s.revealAt)
            s.timer.Interval(std::chrono::milliseconds(150));
        s.drag.clear();
        if (s.zonesEnabled)
            s.toggleZones(false);
    }));
    clean.push_back([=, grid = list] {
        grid.DragItemsStarting(start);
        grid.DragItemsCompleted(stop);
    });
}

// 原生控件可能先消费 Drop。只有尚未处理的按下记录才走松手兜底。
void Session::trackDrop() {
    if (pressed.empty())
        return;
    POINT mouse{};
    GetCursorPos(&mouse);
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
        if (std::abs(firstPoint.x - mouse.x) > 6 || std::abs(firstPoint.y - mouse.y) > 6) {
            dragging = true;
            drag = pressed;
            rememberMerge(pressed);
        }
        return;
    }
    auto key = std::exchange(pressed, {});
    if (dragging && dragSurface && !(GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
        rememberMerge(key);
        if (key == mergeSource && GetTickCount64() - mergeTime < 150)
            settleFolder();
    }
    drag.clear();
    toggleZones(false);
    if (!std::exchange(dragging, false) || (GetAsyncKeyState(VK_ESCAPE) & 0x8000))
        return;
    auto o = origin(overlay, nullptr);
    int x = int((mouse.x - screen.left) / dpi - o.X), y = int((mouse.y - screen.top) / dpi - o.Y);
    if (x < 0 || x >= menuWidth() + 24 || y < 0 || plan.starts.empty() ||
        y >= std::max(list.ActualHeight(), main.ActualHeight() - 152.))
        return;
    auto target = plan.hitTest(state, columns, x, y);
    switch (target.kind) {
    case DropKind::NewGroup:
        newGroup(key, target.group);
        break;
    case DropKind::Insert:
        state.move(key, target.group, target.gap);
        saveState();
        break;
    case DropKind::NativeFolder:
        rememberMerge(key);
        break;
    case DropKind::Ignore:
        break;
    }
}

} // namespace plusmenu::ui
