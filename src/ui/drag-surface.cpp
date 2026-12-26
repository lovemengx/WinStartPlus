#include "session.h"
#include "drag-feedback.h"

namespace plusmenu::ui {

// 仅移动目标组的预览副本，松手之前不改变分组或命中区域。
void Session::previewMove(size_t group, size_t gap) {
    if (drag.empty() || group >= state.groups.size() || reorder.matches(group, gap))
        return;
    highlightTarget({});
    reorder.stopMotion();
    const auto projection = plan.preview(state, drag, group, gap, columns);
    reorder.show(group, gap, projection, dragOffsets, slots);
}

// 松手时直接把预览放到最终位置。跨组时源组可能少一行，不能沿用拖动时的占位坐标。
void Session::commitDrop() {
    pressed.clear();
    drag.clear();
    dragging = false;
    reorder.stopMotion(false);
    toggleZones(false);
    if (state.pruneEmptyGroups())
        pendingEdit = -1;
    if (dragSurface) {
        const GridPlan finalPlan(state, columns);
        for (size_t g = 0; g < state.groups.size(); ++g) {
            const auto& group = state.groups[g];
            if (group.collapsed)
                continue;
            for (size_t i = 0; i < group.items.size(); ++i) {
                const auto& key = group.items[i];
                auto it = dragTiles.find(key);
                if (it == dragTiles.end())
                    continue;
                const auto slot =
                    state.tileSlot(finalPlan.starts[g], int(i), columns, Layout::headerHeight(group));
                const auto old = slots.at(key);
                const auto offset = dragOffsets.at(key);
                if (offset.X() != slot.left - old.X)
                    offset.X(slot.left - old.X);
                if (offset.Y() != slot.top - old.Y)
                    offset.Y(slot.top - old.Y);
                if (!it->second.Opacity())
                    it->second.Opacity(1.);
            }
        }
    }
    saveState();
}

void Session::settleFolder() {
    if (!dragSurface || transition.released)
        return;
    transition.finish(GetTickCount64());
    timer.Interval(std::chrono::milliseconds(16));
    reorder.stopMotion();
    highlightTarget({});
    indicate(-1, 0);
    // Newly realized GridViewItems do not inherit the old cells' opacity.
    // Hide their common parent, leaving the sibling Canvas and modal intact.
    dragVisibility.put(list, UIElement::OpacityProperty(), box_value(0.));
}

void Session::clearDragSurface() {
    if (transition.released || transition.fromFolder || revealAt || reorderPending) {
        reorderPending = false;
        revealAt = 0;
        transition = {};
        timer.Interval(std::chrono::milliseconds(150));
    }
    if (!dragSurface)
        return;
    highlightTarget({});
    dragTiles.clear();
    for (auto& [host, token] : folderDragHandlers)
        host.DragOver(token);
    folderDragHandlers.clear();
    dragVisibility.restore();
    removeChild(overlay, dragSurface);
    dragOffsets.clear();
    dragSurface = nullptr;
}

void Session::beginDragSurface(bool snapshot) {
    snapshot |= transition.fromFolder;
    // The native GridView animates its entire flat list during a drag. Keep its
    // hit testing and folder handlers live underneath a non-interactive tile layer.
    if (dragSurface || (drag.empty() && !snapshot) || !overlay || containers.size() != ids.size())
        return;
    dragSurface = Canvas();
    dragSurface.IsHitTestVisible(false);
    const double extent = state.tile();
    for (size_t i = 0; i < ids.size(); ++i) {
        auto& key = ids[i];
        if (!slots.contains(key))
            continue;
        auto cell = containers[i];
        Canvas tile;
        tile.Width(extent);
        tile.Height(extent);
        tile.Background(tileBrush);
        auto copyImage = [&](const Image& src, double x, double y, double size) {
            Image copy;
            copy.Source(src.Source());
            copy.Width(size);
            copy.Height(size);
            Canvas::SetLeft(copy, x);
            Canvas::SetTop(copy, y);
            tile.Children().Append(copy);
        };
        double n = state.iconSize(), x = (extent - n) / 2., y = state.iconTop();
        if (auto logos = find(cell, L"LogosItemsControl")) {
            tile.Children().Append(FolderPreviews::snapshot(state, logos));
        } else if (auto img = find(cell, L"Logo").try_as<Image>())
            copyImage(img, x, y, n);
        bool admin = state.runAsAdmin.contains(key);
        if (state.showLabels)
            if (auto labelText = find(cell, L"DisplayName").try_as<TextBlock>()) {
                TextBlock caption;
                caption.Text(labelText.Text());
                caption.FontSize(labelText.FontSize());
                caption.Foreground(labelText.Foreground());
                caption.TextAlignment(TextAlignment::Center);
                caption.Width(state.labelWidth(admin));
                caption.TextTrimming(TextTrimming::CharacterEllipsis);
                Canvas::SetLeft(caption, state.labelInset());
                Canvas::SetTop(caption, extent - state.labelHeight());
                tile.Children().Append(caption);
            }
        if (admin) {
            auto badge = adminBadge();
            double corner = extent - state.adminBadgeSize() - 1;
            Canvas::SetLeft(badge, corner);
            Canvas::SetTop(badge, corner);
            tile.Children().Append(badge);
        }
        Canvas::SetLeft(tile, slots.at(key).X);
        Canvas::SetTop(tile, slots.at(key).Y);
        TranslateTransform offset;
        tile.RenderTransform(offset);
        dragOffsets.emplace(key, offset);
        dragTiles.emplace(key, tile);
        dragSurface.Children().Append(tile);
        if (key == drag) {
            // 拖动中由系统绘制鼠标下的图标，提前准备好落点图像供松手时立即显示。
            tile.Opacity(0.);
            continue;
        }
        if (snapshot)
            continue;
        if (Layout::isFolder(key)) {
            if (auto wrapper = find(cell, L"DroppedFlickerWorkaroundWrapper"))
                dragVisibility.put(wrapper, Panel::BackgroundProperty(), clearBrush());
            // Keep the native folder visible to Windows. Only replace its artwork.
            auto host = find(cell, L"LogosContainer");
            for (const auto& view : folders.views()) {
                if (view.host != host)
                    continue;
                dragVisibility.hide(view.grid);
                if (auto caption = find(cell, L"DisplayName"))
                    dragVisibility.put(caption, UIElement::OpacityProperty(), box_value(0.));
                dragVisibility.put(view.host, UIElement::AllowDropProperty(), box_value(true));
                auto token = view.host.DragOver(handler([](Session& s, auto, DragEventArgs e) {
                    // Leave Drop unhandled so the system commits the folder membership.
                    if (!s.drag.empty() && !Layout::isFolder(s.drag)) {
                        hideMoveBadge(e);
                        e.AcceptedOperation(DataPackageOperation::Move);
                    }
                }));
                folderDragHandlers.emplace_back(view.host, token);
                break;
            }
        } else
            dragVisibility.put(cell, UIElement::OpacityProperty(), box_value(0.));
    }
    overlay.Children().InsertAt(0, dragSurface);
    if (snapshot)
        dragVisibility.put(list, UIElement::OpacityProperty(), box_value(0.));
}

void Session::toggleZones(bool on) {
    if (!on) {
        reorder.stopMotion();
        // 松手时原生网格可能仍在撤销文件夹悬停和插入动画。保留预览，
        // 由 layout 在同一帧换成新顺序的快照，避免露出未对齐的原生磁贴。
        if (zonesEnabled && dragSurface && !transition.released && !resizingSurface) {
            reorderPending = true;
            dirty = true;
            dragVisibility.put(list, UIElement::OpacityProperty(), box_value(0.));
            highlightTarget({});
            timer.Interval(std::chrono::milliseconds(16));
        } else if (!transition.released && !reorderPending)
            clearDragSurface();
        indicate(-1, 0);
    } else
        beginDragSurface();
    // 热区只在开始或结束拖动时切换，普通弹出不逐个重写控件属性。
    if (zonesEnabled == on)
        return;
    zonesEnabled = on;
    if (overlay)
        for (auto e : overlay.Children())
            if (auto z = e.try_as<Border>(); z && z.Name() != L"WinStartPlusBlank" && !reorder.isMarker(z))
                z.IsHitTestVisible(on);
}

void Session::followDrag() {
    // The native drag manager can lay out the flat grid again while hovering.
    // Compensate using the original UI containers, not shifting native indices.
    if (!reorder.active() && list.Items().Size() == ids.size() && containers.size() == ids.size())
        position();
    // 悬停后系统可能给拖动项临时留空一格。根据控件真实位移补偿一次，
    // 以免把相邻应用交给 Windows 合并。
    if (!highlighted.empty() && !Layout::isFolder(highlighted) && offsets.contains(highlighted)) {
        auto delta = offsets.at(highlighted);
        if (auto shift = list.RenderTransform().try_as<TranslateTransform>()) {
            double x = delta.X(), y = delta.Y();
            NativeDropGrid grid(columns, int(list.ActualWidth()));
            if (grid.isNeighborShift(x, y)) {
                shift.X(shift.X() + x);
                shift.Y(shift.Y() + y);
                position();
            }
        }
    }
    rememberMerge(drag);
    if (reorder.active() || GetTickCount64() - mergeTime > 120)
        highlightTarget({});
    else
        highlightTarget(mergeTarget);
    if (folderZoom) {
        double t = std::min(1., double(GetTickCount64() - zoomStart) / 120.);
        double scale = 1 + std::min(.08, 6. / state.tile()) * (1 - (1 - t) * (1 - t));
        folderZoom.ScaleX(scale);
        folderZoom.ScaleY(scale);
    }
}

void Session::alignNativeTarget(const Key& key) {
    // Windows 按原始列表行列判断合并目标。将隐藏的命中层对齐到目标磁贴，
    // 鼠标和预览仍使用固定的 overlay 坐标，松手或离开时由 hintChanges 还原。
    auto index = std::find(ids.begin(), ids.end(), key);
    if (index != ids.end() && slots.contains(key)) {
        int nativeIndex = int(index - ids.begin());
        auto wrap = list.ItemsPanelRoot().as<ItemsWrapGrid>();
        NativeDropGrid grid(columns, int(list.ActualWidth()));
        hintChanges.put(wrap, ItemsWrapGrid::MaximumRowsOrColumnsProperty(), box_value(grid.columns));
        hintChanges.put(wrap, ItemsWrapGrid::ItemWidthProperty(), box_value(double(grid.width)));
        hintChanges.put(wrap, ItemsWrapGrid::ItemHeightProperty(), box_value(double(grid.height)));
        auto dest = slots.at(key);
        TranslateTransform shift;
        shift.X(dest.X + state.tile() / 2. - grid.centerX(nativeIndex));
        shift.Y(dest.Y + state.tile() / 2. - grid.centerY(nativeIndex));
        hintChanges.put(list, UIElement::RenderTransformProperty(), shift);
        position();
    }
}

void Session::highlightTarget(const Key& key) {
    if (highlighted == key)
        return;
    folderZoom = nullptr;
    hintChanges.restore();
    highlighted.clear();
    if (active && !transition.released && list.Items().Size() == ids.size() &&
        containers.size() == ids.size())
        position();
    if (!dragTiles.contains(key) || Layout::isFolder(drag))
        return;
    highlighted = key;
    alignNativeTarget(key);
    auto tile = dragTiles.at(key);
    auto accent = Windows::UI::ViewManagement::UISettings().GetColorValue(
        Windows::UI::ViewManagement::UIColorType::Accent);
    accent.A = 38;
    hintChanges.put(tile, Panel::BackgroundProperty(), SolidColorBrush(accent));
    if (Layout::isFolder(key)) {
        // Scale the visual copy only. Native drop bounds and all nine slots stay anchored.
        folderZoom = ScaleTransform();
        folderZoom.CenterX(state.tile() * .5);
        folderZoom.CenterY(state.tile() * .5);
        zoomStart = GetTickCount64();
        hintChanges.put(tile, UIElement::RenderTransformProperty(), folderZoom);
        return;
    }
    for (auto child : tile.Children()) {
        if (auto caption = child.try_as<TextBlock>()) {
            hintChanges.hide(caption);
            continue;
        }
        // Make space for the native drag image without changing its hit test.
        CompositeTransform corner;
        corner.ScaleX(.52);
        corner.ScaleY(.52);
        corner.TranslateX(5 - (state.tile() - state.iconSize()) * .26);
        corner.TranslateY(5 - state.iconTop() * .52);
        hintChanges.put(child, UIElement::RenderTransformProperty(), corner);
    }
}

void Session::rememberMerge(const Key& key) {
    POINT mouse{};
    if (!GetCursorPos(&mouse))
        return;
    auto o = origin(overlay, nullptr);
    double x = (mouse.x - screen.left) / dpi - o.X, y = (mouse.y - screen.top) / dpi - o.Y;
    observeCenter(key, x, y);
}

void Session::observeCenter(const Key& key, double x, double y) {
    for (auto& [other, slot] : slots) {
        if (key != other && x >= slot.X + state.pitch() / 4 && x < slot.X + state.pitch() * 3 / 4 &&
            y >= slot.Y && y < slot.Y + state.tile()) {
            if (Layout::isFolder(other) && !Layout::isFolder(key))
                reorder.stopMotion();
            mergeTarget = other;
            mergeSource = key;
            mergeTime = GetTickCount64();
            if (dragSurface && !reorder.active())
                highlightTarget(other);
            return;
        }
    }
}

} // namespace plusmenu::ui
