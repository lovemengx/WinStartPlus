#include "session.h"

namespace plusmenu::ui {

void Session::locate() {
    HWND host = nullptr;
    while ((host = FindWindowExW(nullptr, host, L"Windows.UI.Core.CoreWindow", nullptr))) {
        DWORD pid{};
        GetWindowThreadProcessId(host, &pid);
        if (pid == GetCurrentProcessId())
            break;
    }
    RECT work{};
    if (!host || !GetWindowRect(host, &work))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromRect(&work, MONITOR_DEFAULTTOPRIMARY), &info);
    const auto scale = std::max(0.5, frame.XamlRoot().RasterizationScale());
    if (scale != dpi) {
        dpi = scale;
        dirty = true;
    }
    screen = {work.left, work.top, int((work.right - work.left) / dpi), int((work.bottom - work.top) / dpi)};
    if (device != info.szDevice) {
        if (!device.empty() && !state.screens.contains(info.szDevice)) {
            dimensions.restore();
            compactChrome(380);
        }
        device = info.szDevice;
        dirty = true;
    }
    if (firstRun)
        state.initializeFirstUse(device, screen);
}

Bounds Session::visible() {
    auto p = origin(main, nullptr);
    return {int(std::round(p.X)), int(std::round(p.Y)), int(main.ActualWidth()), int(main.ActualHeight())};
}

void Session::compactChrome(int width) {
    if (narrow == (width < 380))
        return;
    narrow = width < 380;
    footerWidth = -1;
    compact.restore();
    if (!narrow)
        return;
    compact.hide(find(footer, L"UserTileNameText"));
    compact.put(footer, FE::MarginProperty(), box_value(Thickness{2, 0, 2, 0}));
    if (auto user = find(footer, L"UserTileButton"))
        compact.put(user, Control::PaddingProperty(), box_value(Thickness{4, 0, 4, 0}));
    if (auto search = find(main, L"SearchBoxToggleButton")) {
        compact.hide(find(search, L"PlaceholderText"));
        if (auto caret = find(search, L"TextCaret"))
            compact.put(caret, UIElement::OpacityProperty(), box_value(0.));
        compact.w(search, 48);
        compact.put(search, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Center));
    }
}

void Session::resize(Bounds b) {
    b = fitPanel(b, screen, state.tile());
    // 内部导航页的推荐组件在窄宽度下可能终止宿主，外侧网格仍按用户尺寸裁剪。
    if (b.width < 360)
        if (auto page = find(main, L"StartFrame"); page && page.MinWidth() < 360)
            dimensions.put(page, FE::MinWidthProperty(), box_value(360.));
    compactChrome(b.width);
    dimensions.w(animation, b.width);
    dimensions.h(animation, b.height);
    dimensions.w(main, b.width);
    dimensions.put(animation, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Left));
    dimensions.put(animation, FE::VerticalAlignmentProperty(), box_value(VerticalAlignment::Top));
    int bottom = screen.height - b.height - b.top;
    dimensions.put(frame, FE::MaxHeightProperty(), box_value(double(std::max(890, b.height + 24))));
    // The native frame reserves a 12-DIP shadow on every side. Let the shadow,
    // not the content, extend beyond the work area at the top and right edges.
    dimensions.put(frame, FE::MarginProperty(), box_value(Thickness{b.left - 12., -12., -12., bottom - 12.}));
    dirty = true;
}
// Reflow only the presentation layer while Windows recycles the grid.
// Keep the original containers, group membership and drop zones untouched.

// 缩放期间只重排快照，保留原有分组和顺序。
void Session::resizeTiles(int width) {
    if (!resizingSurface || rows.size() != state.groups.size())
        return;
    const int available = std::max(1, width - listInset);
    const int cols = state.columnsForList(available);
    // 仅跨过换行临界点时才需要重算行坐标。
    const auto resized = cols == columns ? GridPlan{} : GridPlan(state, cols);
    for (size_t i = 0; i < rows.size(); ++i) {
        auto& group = state.groups[i];
        rows[i].Width(group.unassigned || available < 164 ? available : available - 24.);
        if (!group.unassigned) {
            auto text = rows[i].Children().GetAt(0).as<TextBlock>();
            double right = available < 164 ? 0. : 72.;
            if (text.Margin().Right != right)
                text.Margin({0, 0, right, 0});
        }
        if (cols != columns) {
            int y = resized.starts[i];
            Canvas::SetTop(rows[i], y);
            if (!group.collapsed)
                for (size_t j = 0; j < group.items.size(); ++j) {
                    auto item = dragTiles.find(group.items[j]);
                    if (item == dragTiles.end())
                        continue;
                    auto rect = state.tileSlot(y, int(j), cols, Layout::headerHeight(group));
                    Canvas::SetLeft(item->second, rect.left);
                    Canvas::SetTop(item->second, rect.top);
                }
        }
    }
    columns = cols;
}

void Session::dragEdge() {
    POINT p{};
    if (!side || !GetCursorPos(&p))
        return;
    auto b = resizePanel(initial, screen, side, int((p.x - cursor.x) / dpi), int((p.y - cursor.y) / dpi),
                         state.tile());
    if (!resizeChanged && b.width == initial.width && b.height == initial.height)
        return;
    if (!resizeChanged && !dragSurface && !ids.empty() && containers.size() == ids.size() &&
        rows.size() == state.groups.size()) {
        listInset = initial.width - int(menuWidth());
        beginDragSurface(true);
        resizingSurface = bool(dragSurface);
    }
    resize(b);
    state.screens[device] = b;
    resizeTiles(b.width);
    resizeChanged = true;
}

void Session::addEdge(int mask) {
    Border edge;
    span(edge);
    edge.IsHitTestVisible(!state.locked);
    edge.Background(clearBrush());
    if (mask & 3) {
        edge.Width(mask & 12 ? 10 : 5);
        edge.HorizontalAlignment(mask & 1 ? HorizontalAlignment::Left : HorizontalAlignment::Right);
    }
    if (mask & 12) {
        edge.Height(mask & 3 ? 10 : 5);
        edge.VerticalAlignment(mask & 4 ? VerticalAlignment::Top : VerticalAlignment::Bottom);
    }
    edge.PointerPressed(handler([mask](Session& s, const Inspectable& sender, PointerRoutedEventArgs e) {
        if (!e.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed())
            return;
        if (s.side || !s.drag.empty() || s.transition.fromFolder || s.transition.released)
            return;
        if (!sender.as<Border>().CapturePointer(e.Pointer()))
            return;
        if (s.revealAt)
            s.clearDragSurface();
        s.resizeChanged = false;
        s.pressed.clear();
        s.pinSync.clear();
        s.side = mask;
        s.initial = s.visible();
        GetCursorPos(&s.cursor);
        e.Handled(true);
    }));
    edge.PointerMoved(handler([](Session& s, auto, PointerRoutedEventArgs e) {
        if (!s.side)
            return;
        s.dragEdge();
        e.Handled(true);
    }));
    auto release = handler([](Session& s, const Inspectable& sender, PointerRoutedEventArgs) {
        if (!s.side)
            return;
        s.side = 0;
        sender.as<Border>().ReleasePointerCaptures();
        if (s.resizeChanged) {
            s.resizeGuard.finish(GetTickCount64());
            s.timer.Interval(std::chrono::milliseconds(16));
            s.saveState();
            s.resizeChanged = false;
        }
    });
    edge.PointerReleased(handler([release](Session& s, const Inspectable& sender, PointerRoutedEventArgs e) {
        s.dragEdge();
        release(sender, e);
    }));
    edge.PointerCaptureLost(release);
    edge.PointerEntered(handler([mask](Session&, auto, auto) {
        auto cursorType = mask == 5 || mask == 10  ? CoreCursorType::SizeNorthwestSoutheast
                          : mask == 6 || mask == 9 ? CoreCursorType::SizeNortheastSouthwest
                          : mask & 3               ? CoreCursorType::SizeWestEast
                                                   : CoreCursorType::SizeNorthSouth;
        if (auto w = CoreWindow::GetForCurrentThread())
            w.PointerCursor(CoreCursor(cursorType, 0));
    }));
    edge.PointerExited(handler([](Session&, auto, auto) {
        if (auto w = CoreWindow::GetForCurrentThread())
            w.PointerCursor(CoreCursor(CoreCursorType::Arrow, 0));
    }));
    main.Children().Append(edge);
    edges.push_back(edge);
}

} // namespace plusmenu::ui
