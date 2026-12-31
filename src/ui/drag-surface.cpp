#include "session.h"

namespace plusmenu::ui {

// 原生拖动使用快照，指针拖动平移可见磁贴。两者均按原布局命中。
void Session::previewMove(size_t group, size_t gap) {
    const bool pointer = bool(gesture.ghost);
    if ((!pointer && drag.empty()) || group >= state.groups.size() || reorder.matches(group, gap))
        return;
    reorder.stopMotion();
    const auto projection = plan.preview(state, pointer ? gesture.key : drag, group, gap, columns);
    reorder.show(group, gap, projection, pointer ? offsets : dragOffsets, slots);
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
    indicate(-1, 0);
    // Newly realized GridViewItems do not inherit the old cells' opacity.
    // Hide their common parent, leaving the sibling Canvas and modal intact.
    if (localHost)
        dragVisibility.put(localHost, UIElement::OpacityProperty(), box_value(0.));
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
    dragTiles.clear();
    dragVisibility.restore();
    removeChild(overlay, dragSurface);
    dragOffsets.clear();
    dragSurface = nullptr;
}

void Session::beginDragSurface(bool snapshot) {
    snapshot |= transition.fromFolder;
    // 使用独立快照，避免原生列表动画影响分组位置。
    if (dragSurface || (drag.empty() && !snapshot) || !overlay || containers.size() != ids.size())
        return;
    dragSurface = Canvas();
    dragSurface.IsHitTestVisible(transition.fromFolder);
    const double extent = state.tile();
    auto local = state.localApps.begin();
    for (size_t i = 0; i < ids.size() + state.localApps.size(); ++i) {
        bool native = i < ids.size();
        const auto& key = native ? ids[i] : (local++)->first;
        if (!slots.contains(key) || (!native && !shortcutsByKey.contains(key)))
            continue;
        const auto slot = slots.at(key);
        FE cell = native ? containers[i] : FE(shortcutsByKey.at(key).root);
        Canvas tile;
        tile.Width(extent);
        tile.Height(extent);
        tile.Background(tileBrush);
        // 从已有文件夹移出时仍允许放到空白处，但不能落入另一块磁贴。
        if (transition.fromFolder) {
            tile.AllowDrop(true);
            DragEventHandler reject = [](auto&&, DragEventArgs e) {
                e.AcceptedOperation(DataPackageOperation::None);
                e.Handled(true);
            };
            tile.DragOver(reject);
            tile.Drop(reject);
        }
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
        Canvas::SetLeft(tile, slot.X);
        Canvas::SetTop(tile, slot.Y);
        TranslateTransform offset;
        tile.RenderTransform(offset);
        dragOffsets.emplace(key, offset);
        dragTiles.emplace(key, tile);
        dragSurface.Children().Append(tile);
        if (key == drag) {
            // 拖动中由系统绘制鼠标下的图标，提前准备好落点图像供松手时立即显示。
            tile.Opacity(0.);
        }
    }
    overlay.Children().InsertAt(0, dragSurface);
    if (localHost)
        dragVisibility.put(localHost, UIElement::OpacityProperty(), box_value(0.));
    dragVisibility.put(list, UIElement::OpacityProperty(), box_value(0.));
}

void Session::toggleZones(bool on) {
    if (!on) {
        reorder.stopMotion();
        // 松手时原生网格可能仍在撤销拖动动画。保留预览，
        // 由 layout 在同一帧换成新顺序的快照，避免露出未对齐的原生磁贴。
        if (zonesEnabled && dragSurface && !transition.released && !resizingSurface) {
            reorderPending = true;
            dirty = true;
            if (localHost)
                dragVisibility.put(localHost, UIElement::OpacityProperty(), box_value(0.));
            dragVisibility.put(list, UIElement::OpacityProperty(), box_value(0.));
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
}

} // namespace plusmenu::ui
