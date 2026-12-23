#include "session.h"
#include "../core/app-menu.h"

namespace plusmenu::ui {

void Session::unwatchFolders() {
    for (auto& f : folderGrids) {
        f.grid.DragItemsStarting(f.start);
        f.grid.DragItemsCompleted(f.stop);
    }
    folderGrids.clear();
}

// 复用 Windows 提供的原始菜单项，保留图标、命令绑定和系统确认流程。
static bool appCommands(const Windows::Foundation::Collections::IVector<MenuFlyoutItemBase>& source) {
    appmenu::Selection selection;
    for (unsigned i = 0; i < source.Size(); ++i) {
        auto item = source.GetAt(i).try_as<MenuFlyoutItem>();
        if (item && item.IsEnabled() && item.Visibility() == Visibility::Visible)
            selection.add(appmenu::identify(item.Text()).action, int(i));
    }
    auto rows = selection.rows();
    if (rows.empty())
        return false;
    std::vector<MenuFlyoutItemBase> items;
    for (auto i : rows) {
        if (i < 0) {
            items.emplace_back(MenuFlyoutSeparator());
            continue;
        }
        auto item = source.GetAt(i).as<MenuFlyoutItem>();
        auto text = item.Text();
        auto command = appmenu::identify(text);
        if (command.label != std::wstring_view(text))
            item.Text(hstring(command.label));
        items.emplace_back(item);
    }
    source.ReplaceAll(items);
    return true;
}

void Session::menuCommands() {
    if (context.empty() && !activeFolder)
        return;
    for (auto const& popup : VisualTreeHelper::GetOpenPopupsForXamlRoot(list.XamlRoot())) {
        auto presenter = popup.Child().try_as<MenuFlyoutPresenter>();
        if (!presenter || presenter == lastPopup.get())
            continue;
        auto source =
            presenter.ItemsSource().try_as<Windows::Foundation::Collections::IVector<MenuFlyoutItemBase>>();
        if (!source)
            continue;
        if (activeFolder || !Layout::isFolder(context)) {
            if (appCommands(source)) {
                lastPopup = make_weak(presenter);
                context.clear();
            }
            continue;
        }
        auto key = context;
        for (size_t group = 0; group < state.groups.size(); ++group) {
            auto& items = state.groups[group].items;
            auto loc = std::find(items.begin(), items.end(), key);
            if (loc == items.end())
                continue;
            size_t j = loc - items.begin();
            for (unsigned i = 0; i < source.Size(); ++i) {
                auto old = source.GetAt(i).try_as<MenuFlyoutItem>();
                if (!old)
                    continue;
                auto text = old.Text();
                int act = 0;
                if (text == L"左移" || text == L"Move left")
                    act = 1;
                if (text == L"右移" || text == L"Move right")
                    act = 2;
                if (text == L"移到前面" || text == L"Move to front")
                    act = 3;
                if (!act)
                    continue;
                MenuFlyoutItem fresh;
                fresh.Text(text);
                auto glyph = old.Icon().try_as<FontIcon>();
                FontIcon icon;
                if (glyph) {
                    icon.FontFamily(glyph.FontFamily());
                    icon.FontSize(glyph.FontSize());
                    icon.Glyph(glyph.Glyph());
                } else
                    icon.Glyph(act == 1 ? L"\uE72B" : act == 2 ? L"\uE72A" : L"\uE74A");
                fresh.Icon(icon);
                fresh.IsEnabled(act == 2 ? j + 1 < items.size() : j > 0);
                auto gap = act == 1 ? (j ? j - 1 : 0) : act == 2 ? j + 2 : 0;
                fresh.Click(handler([group, key, gap](Session& s, auto, auto) {
                    s.state.move(key, group, gap);
                    s.saveState();
                }));
                source.SetAt(i, fresh);
            }
            lastPopup = make_weak(presenter);
            break;
        }
    }
}

void Session::checkFolder() {
    auto modal = find(main, L"StartFolderModal");
    // These lists are separate drag sources, not children of PinnedList.
    if (!folderGrids.empty() && (!modal || !folderGrids.front().grid.IsLoaded()))
        unwatchFolders();
    if (modal && modal.IsLoaded()) {
        for (auto name : {L"LevelOneGridView", L"LevelTwoGridView"}) {
            auto grid = find(modal, name).try_as<GridView>();
            if (!grid ||
                std::any_of(folderGrids.begin(), folderGrids.end(), [&](auto& f) { return f.grid == grid; }))
                continue;
            auto start = grid.DragItemsStarting(handler([](Session& s, auto, auto) {
                if (s.revealAt)
                    s.clearDragSurface();
                if (s.dragSurface || s.ids.empty() || s.containers.size() != s.ids.size())
                    return;
                s.mergeSource.clear();
                s.mergeTarget.clear();
                s.pressed.clear();
                s.transition.fromFolder = true;
                s.beginDragSurface();
                s.timer.Interval(std::chrono::milliseconds(16));
            }));
            auto stop = grid.DragItemsCompleted(handler([](Session& s, auto, auto) {
                if (s.transition.fromFolder)
                    s.settleFolder();
            }));
            folderGrids.push_back({grid, start, stop});
        }
    }
    auto target = modal ? find(modal, L"ExpandedFolderNameTextBox") : FE(nullptr);
    if (target == activeFolder && !dirty)
        return;
    folder.restore();
    activeFolder = target;
    if (target && state.iconSize() != 32) {
        std::function<void(DependencyObject)> visit = [&](DependencyObject node) {
            if (auto cell = node.try_as<GridViewItem>()) {
                sizeItem(cell, folder);
                folder.w(cell, state.pitch());
                folder.h(cell, state.row());
                return;
            }
            if (auto wrap = node.try_as<ItemsWrapGrid>()) {
                folder.put(wrap, ItemsWrapGrid::ItemWidthProperty(), box_value(double(state.pitch())));
                folder.put(wrap, ItemsWrapGrid::ItemHeightProperty(), box_value(double(state.row())));
            }
            for (int i = 0; i < VisualTreeHelper::GetChildrenCount(node); ++i)
                visit(VisualTreeHelper::GetChild(node, i));
        };
        visit(modal);
    }
}

} // namespace plusmenu::ui
