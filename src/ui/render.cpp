#include "session.h"

namespace plusmenu::ui {

// 清理旧的视图引用，再按同一份网格坐标建立标题、磁贴和拖放热区。
void Session::layout(bool localPlacement) {
    const bool afterResize = resizingSurface;
    resizingSurface = false;
    const bool afterDrop = transition.released != 0 || reorderPending;
    reorder.stopMotion();
    clearDragSurface();
    // 本地插入和移动不更换原生容器。保留其图像、事件订阅和运行状态。
    bool reuse = localPlacement && !afterResize && !afterDrop &&
                 columns == state.columnsForList(int(menuWidth())) && tileTheme == main.ActualTheme() &&
                 list.Items().Size() == ids.size() &&
                 std::ranges::all_of(ids, [&](auto& key) { return offsets.contains(key); });
    if (!reuse) {
        ++generation;
        folders.clearPreviews();
        tileHovers.clear();
        marks.clear();
        appClicks.clear();
        for (auto& [_, view] : shortcutsByKey)
            view.nativeVisibility.restore();
        cells.restore();
        offsets.clear();
    }
    const bool keepTitles =
        reuse && !editBox && rows.size() == state.groups.size() && editors.size() == state.groupCount();
    slots.clear();
    plan = {};
    closeEditor(true);
    // 拖放和改名回调使用原分组下标，等操作结束后再清理并重建布局。
    if (state.pruneEmptyGroups()) {
        pendingEdit = -1;
        saveState();
    }
    // 本地磁贴换行时标题和编辑器没有变化。保留已加载的控件，只重建拖放热区和分隔线。
    if (keepTitles && rows.size() == state.groups.size()) {
        rows.pop_back();
        auto children = overlay.Children();
        for (unsigned i = children.Size(); i > 0; --i) {
            auto row = children.GetAt(i - 1).try_as<Grid>();
            if (!row || std::ranges::find(rows, row) == rows.end())
                children.RemoveAt(i - 1);
        }
    } else {
        rows.clear();
        editors.clear();
        overlay.Children().Clear();
    }
    zonesEnabled = false;
    auto wrap = list.ItemsPanelRoot().try_as<ItemsWrapGrid>();
    if (!wrap)
        return;
    int width = int(menuWidth());
    if (width < state.tile())
        return;
    int pitch = state.pitch(), row = state.row();
    tileTheme = main.ActualTheme();
    auto color =
        tileTheme == ElementTheme::Dark ? Windows::UI::Colors::White() : Windows::UI::Colors::Black();
    color.A = tileTheme == ElementTheme::Dark ? 25 : 15;
    if (Windows::UI::ViewManagement::AccessibilitySettings().HighContrast())
        color.A = 0;
    tileBrush = SolidColorBrush(color);
    columns = state.columnsForList(width);
    cells.put(wrap, ItemsWrapGrid::ItemWidthProperty(), box_value(double(pitch)));
    cells.put(wrap, ItemsWrapGrid::ItemHeightProperty(), box_value(double(row)));
    cells.put(wrap, ItemsWrapGrid::MaximumRowsOrColumnsProperty(), box_value(columns));
    plan = GridPlan(state, columns);
    constexpr int x = 0; // Overlay and native list share the same grid column.
    for (size_t idx = 0; idx < state.groups.size(); ++idx) {
        auto& g = state.groups[idx];
        int header = Layout::headerHeight(g);
        int y = plan.starts[idx];
        if (g.unassigned) {
            Grid divider;
            rows.push_back(divider);
            if (g.items.empty())
                continue;
            divider.Height(header);
            divider.Width(width);
            divider.IsHitTestVisible(false);
            Border line;
            line.Height(1);
            line.VerticalAlignment(VerticalAlignment::Top);
            line.Margin({0, 4, 0, 0});
            line.Background(SolidColorBrush(tileTheme == ElementTheme::Dark ? Windows::UI::Colors::White()
                                                                            : Windows::UI::Colors::Black()));
            line.Opacity(.24);
            divider.Children().Append(line);
            TextBlock hint;
            hint.Name(L"WinStartPlusGroupHint");
            hint.FontSize(12);
            hint.Opacity(.72);
            hint.Margin({0, 9, 0, 0});
            hint.VerticalAlignment(VerticalAlignment::Top);
            hint.TextAlignment(TextAlignment::Left);
            hint.TextTrimming(TextTrimming::CharacterEllipsis);
            if (state.locked)
                hint.Text(tr(L"布局已锁定", L"Layout locked"));
            else if (width < 136)
                hint.Text(tr(L"向上拖动", L"Drag up"));
            else if (!state.groupCount() || width < 320)
                hint.Text(tr(L"拖到分隔线新建分组", L"Drag to the line to create a group"));
            else
                hint.Text(tr(L"将下方图标拖入上方分组，或拖到分隔线上新建分组",
                             L"Drag icons up to join a group, or onto the line to create one."));
            divider.Children().Append(hint);
            Canvas::SetTop(divider, y);
            overlay.Children().Append(divider);
        } else if (idx < rows.size()) {
            Canvas::SetTop(rows[idx], y);
        } else {
            heading(idx, y);
        }
        auto [bandTop, bandEnd] = state.creationBand(idx, y);
        if (bandEnd < y + header)
            dropZone(x, y, width, header, idx, SIZE_MAX);
        newGroupZone(x, bandTop, width, bandEnd - bandTop, idx);

        if (g.collapsed)
            continue;
        for (size_t j = 0; j < g.items.size(); ++j) {
            auto rect = state.tileSlot(y, int(j), columns, header);
            int a = rect.left, b = rect.top;
            slots[g.items[j]] = {float(a), float(b)};
            const int split = state.insertSplit();
            dropZone(x + a, b, split, row, idx, j);
            dropZone(x + a + split, b, pitch - split, row, idx, j + 1);
        }
        int count = int(g.items.size());
        for (int first = 0; first < count; first += columns) {
            int end = std::min(first + columns, count);
            int left = (end - first) * pitch;
            dropZone(left, y + header + first / columns * row, width + 24 - left, row, idx, end, true);
        }
    }
    int y = plan.bottom;
    int tail = std::max(40, int(main.ActualHeight()) - 152 - y);
    newGroupZone(x, y, width + 24, tail, state.groupCount(), true);
    reorder.mount(overlay, state.tile());
    indicator = insertionHint();
    indicator.Visibility(Visibility::Collapsed);
    overlay.Children().Append(indicator);
    // 透明热区超出父控件时会被裁剪。填充可用空间，但不能把末尾的拖放提示计入滚动范围。
    int height = std::max(plan.bottom, int(main.ActualHeight()) - 172);
    for (auto e : {FE(list), pinned, FE(wrap)}) {
        cells.put(e, FE::MinHeightProperty(), box_value(double(height)));
        cells.put(e, FE::MaxHeightProperty(), box_value(double(height)));
    }
    for (unsigned i = 0; i < (reuse ? 0 : ids.size()); ++i) {
        auto c = list.ContainerFromIndex(i).try_as<FE>();
        if (!c)
            continue;
        if (!slots.contains(ids[i])) {
            cells.put(c, UIElement::OpacityProperty(), box_value(0.));
            cells.put(c, UIElement::IsHitTestVisibleProperty(), box_value(false));
            cells.put(c, Control::IsTabStopProperty(), box_value(false));
            continue;
        }
        {
            styleTile(c);
            watchTileName(c, false);
            watchAppClicks(list, c);
            if (state.iconSize() > 32 && !state.previewScale && !state.previewTile)
                if (auto image = find(c, L"Logo").try_as<Image>())
                    sharpen(weak_from_this(), make_weak(image), ids[i], generation,
                            int(std::ceil(state.iconSize() * dpi)));
        }
        TranslateTransform delta;
        cells.put(c, UIElement::RenderTransformProperty(), delta);
        offsets.emplace(ids[i], delta);
    }
    if (!state.localApps.empty() || localHost)
        drawShortcuts(reuse);
    list.UpdateLayout();
    // Use the arranged bounds so theme-specific grid row heights do not offset the icon.
    for (unsigned i = 0; i < (reuse ? 0 : ids.size()); ++i) {
        auto item = list.ContainerFromIndex(i).try_as<FE>();
        if (!item || !offsets.contains(ids[i]))
            continue;
        for (auto name : {L"LogoContainer", L"DisplayNameAndDownloadIconContainer"}) {
            auto part = find(item, name);
            if (!part || part.ActualHeight() <= 0)
                continue;
            bool logo = part.Name() != L"DisplayNameAndDownloadIconContainer";
            auto p = origin(part, item);
            // The native folder hover animations own these parts' RenderTransform.
            double dx = (logo ? (state.tile() - part.ActualWidth()) / 2 : state.labelInset()) - p.X;
            double dy = (logo ? state.iconTop() + (state.iconSize() - part.ActualHeight()) / 2
                              : state.tile() - part.ActualHeight() - state.labelBottom()) -
                        p.Y;
            if (std::abs(dx) > .5 || std::abs(dy) > .5) {
                auto m = part.Margin();
                cells.put(part, FE::MarginProperty(),
                          box_value(Thickness{m.Left + dx, m.Top + dy, m.Right - dx, m.Bottom - dy}));
            }
        }
    }
    position();
    if (shortcutsByKey.size() > state.localApps.size())
        updateAliases();
    dirty = false;
    if (afterDrop || afterResize) {
        // New items can still play their native entrance at the flat list position.
        // Present the reconciled slots while the underlying controls finish arranging.
        beginDragSurface(true);
        revealAt = GetTickCount64() + (afterResize ? 260 : 420);
        timer.Interval(std::chrono::milliseconds(16));
    }
}

void Session::position() {
    folders.refresh();
    for (unsigned i = 0; i < ids.size(); ++i) {
        if (ids[i] == drag)
            continue;
        auto off = offsets.find(ids[i]);
        if (off == offsets.end())
            continue;
        auto c = containers.at(i);
        if (!c || !c.IsLoaded())
            continue;
        auto p = origin(c, overlay), goal = slots.at(ids[i]);
        if (std::abs(p.X - goal.X) > 0.5)
            off->second.X(off->second.X() + goal.X - p.X);
        if (std::abs(p.Y - goal.Y) > 0.5)
            off->second.Y(off->second.Y() + goal.Y - p.Y);
    }
}

} // namespace plusmenu::ui
