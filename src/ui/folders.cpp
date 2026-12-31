#include "session.h"
#include "../platform/cleanup.h"
#include "../core/app-menu.h"
#include <propkey.h>

namespace plusmenu::ui {
void Session::unwatchFolders() {
    tryCleanup([&] { hideTileName(); });
    folderHovers.clear();
    folderMarks.clear();
    folderClicks.clear();
    for (auto& f : folderGrids) {
        tryCleanup([&] { f.grid.DragItemsStarting(f.start); });
        tryCleanup([&] { f.grid.DragItemsCompleted(f.stop); });
    }
    folderGrids.clear();
}

std::filesystem::path pinTarget(const Key& key) {
    auto id = key.substr(7);
    std::filesystem::path target(id);
    if (!target.is_absolute() || !_wcsicmp(target.extension().c_str(), L".lnk")) {
        auto name = target.is_absolute() ? id : L"shell:AppsFolder\\" + id;
        com_ptr<IShellItem2> app;
        check_hresult(SHCreateItemFromParsingName(name.c_str(), nullptr, IID_PPV_ARGS(app.put())));
        constexpr PROPERTYKEY property = INIT_PKEY_Link_TargetParsingPath;
        PWSTR raw{};
        check_hresult(app->GetString(property, &raw));
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
        if (!path)
            throw hresult_error(E_FAIL);
        target = path.get();
    }
    return target;
}

// 链接的“打开文件位置”只保证能定位快捷方式，不保证它指向磁盘文件。
static bool canRevealTarget(const Key& key) noexcept try {
    const auto path = pinTarget(key);
    if (!path.is_absolute())
        return false;
    // 不在菜单线程探测网络共享和可移动设备。
    const auto root = path.root_path();
    if (root.native().starts_with(L"\\\\") || GetDriveTypeW(root.c_str()) != DRIVE_FIXED)
        return true;
    const auto attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES)
        return true;
    const auto error = GetLastError();
    return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
} catch (...) {
    return false;
}

// 只定位目标，不执行快捷方式，也不把启动参数拼进路径。
static fire_and_forget revealTarget(Key key) {
    try {
        co_await resume_background();
        auto target = pinTarget(key);
        if (target.is_absolute() && std::filesystem::exists(target)) {
            PIDLIST_ABSOLUTE raw{};
            check_hresult(SHParseDisplayName(target.c_str(), nullptr, &raw, 0, nullptr));
            std::unique_ptr<std::remove_pointer_t<PIDLIST_ABSOLUTE>, decltype(&ILFree)> item(raw, ILFree);
            check_hresult(SHOpenFolderAndSelectItems(item.get(), 0, nullptr, 0));
            co_return;
        }
    } catch (...) {
    }
    MessageBoxW(nullptr, tr(L"无法定位该应用的目标文件。", L"Could not locate the target file."),
                L"WinStartPlus", MB_OK | MB_ICONWARNING);
}

// 复用 Windows 提供的原始菜单项；管理员命令统一转交普通权限托盘。
static bool appCommands(const Windows::Foundation::Collections::IVector<MenuFlyoutItemBase>& source,
                        const ToggleMenuFlyoutItem& option, const Key& key, const MenuFlyoutItem& activate,
                        HWND controller, bool inFolder) {
    appmenu::Selection selection;
    for (unsigned i = 0; i < source.Size(); ++i) {
        auto item = source.GetAt(i).try_as<MenuFlyoutItem>();
        if (item && item.IsEnabled() && item.Visibility() == Visibility::Visible)
            selection.add(appmenu::identify(item.Text()).action, int(i));
    }
    if (std::ranges::all_of(selection.index, [](int index) { return index < 0; }))
        return false;
    const int targetIndex = int(source.Size());
    if (appmenu::hasTarget(key, selection.index[appmenu::Shortcut] >= 0) && canRevealTarget(key))
        selection.add(appmenu::Target, targetIndex);
    auto rows = selection.rows();
    std::vector<MenuFlyoutItemBase> items;
    if (activate) {
        items.emplace_back(activate);
        items.emplace_back(MenuFlyoutSeparator());
    }
    for (auto i : rows) {
        if (i < 0) {
            items.emplace_back(MenuFlyoutSeparator());
            continue;
        }
        if (i == targetIndex) {
            MenuFlyoutItem target;
            target.Text(tr(L"打开文件所在位置", L"Open file location"));
            FontIcon icon;
            icon.Glyph(L"\uE8B7");
            icon.FontSize(16);
            target.Icon(icon);
            target.Click([key](auto, auto) { revealTarget(key); });
            items.emplace_back(target);
            continue;
        }
        auto item = source.GetAt(i).as<MenuFlyoutItem>();
        auto text = item.Text();
        auto command = appmenu::identify(text);
        if (command.action == appmenu::Admin && option) {
            // 替换原命令，避免系统绑定和托盘各启动一次。
            item = MenuFlyoutItem();
            item.Text(text);
            FontIcon icon;
            icon.Glyph(L"\uEA18");
            item.Icon(icon);
            item.Click([controller, key, inFolder](auto, auto) { launchAdmin(controller, key, inFolder); });
        }
        if (command.label != std::wstring_view(text))
            item.Text(hstring(command.label));
        items.emplace_back(item);
        if (command.action == appmenu::Admin && option) {
            // Windows 为勾号和图标同时留位。按相邻系统命令的实际文字位置对齐。
            option.Loaded([item](const Inspectable& sender, auto) {
                auto row = sender.as<FE>();
                if (auto check = find(row, L"CheckGlyph").try_as<FontIcon>()) {
                    check.Glyph(L"\uE73E");
                    // 仅缩放绘制结果，避免撑宽图标列、挤动文字。
                    ScaleTransform scale;
                    scale.ScaleX(1.6);
                    scale.ScaleY(1.6);
                    check.RenderTransformOrigin({.5f, .5f});
                    check.RenderTransform(scale);
                    check.Foreground(item.Foreground());
                }
                auto label = find(row, L"TextBlock");
                auto reference = find(item, L"TextBlock");
                if (!label || !reference)
                    return;
                TranslateTransform shift;
                shift.X(origin(reference, item).X - origin(label, row).X);
                label.RenderTransform(shift);
            });
            items.emplace_back(option);
        }
    }
    source.ReplaceAll(items);
    return true;
}

bool Session::decorateMenu(Windows::Foundation::Collections::IVector<MenuFlyoutItemBase> source,
                           Key layoutKey, Key target, bool inFolder) {
    ToggleMenuFlyoutItem option{nullptr};
    if (target.starts_with(L"tile-") && target.size() > 7 && target[6] == L'~') {
        option = ToggleMenuFlyoutItem();
        option.Text(tr(L"默认以管理员身份运行", L"Always run as administrator"));
        option.IsChecked(state.runAsAdmin.contains(layoutKey));
        option.Click(handler([key = layoutKey](Session& s, const Inspectable& sender, auto) {
            if (sender.as<ToggleMenuFlyoutItem>().IsChecked())
                s.state.runAsAdmin.insert(key);
            else
                s.state.runAsAdmin.erase(key);
            s.saveState();
        }));
    }
    MenuFlyoutItem activate{nullptr};
    if (auto it = running.find(target);
        it != running.end() && std::ranges::any_of(it->second, &AppWindow::valid)) {
        activate = MenuFlyoutItem();
        activate.Text(tr(L"切换至正在运行", L"Switch to running window"));
        FontIcon icon;
        icon.Glyph(L"\uE8A7");
        icon.FontSize(16);
        activate.Icon(icon);
        activate.Click(handler([key = target](Session& s, auto, auto) {
            switchRunning(s.weak_from_this(), key, s.targets[key]);
        }));
    }

    return appCommands(source, option, target, activate, controller, inFolder);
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
            if (decorateMenu(source, context, context, bool(activeFolder))) {
                // 保留系统命令绑定，按整理后的实际大小将弹层移回开始菜单内。
                presenter.MaxWidth(main.ActualWidth());
                presenter.MaxHeight(main.ActualHeight());
                presenter.UpdateLayout();
                const auto p = origin(presenter, main);
                const auto dx = appmenu::menuOrigin(p.X, presenter.ActualWidth(), main.ActualWidth()) - p.X;
                const auto dy = appmenu::menuOrigin(p.Y, presenter.ActualHeight(), main.ActualHeight()) - p.Y;
                if (dx)
                    popup.HorizontalOffset(popup.HorizontalOffset() + dx);
                if (dy)
                    popup.VerticalOffset(popup.VerticalOffset() + dy);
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
                fresh.IsEnabled(!state.locked && (act == 2 ? j + 1 < items.size() : j > 0));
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
            auto start = grid.DragItemsStarting(handler([](Session& s, auto, DragItemsStartingEventArgs e) {
                s.restoreClick();
                if (s.state.locked) {
                    e.Cancel(true);
                    return;
                }
                if (s.revealAt)
                    s.clearDragSurface();
                if (s.dragSurface || s.ids.empty() || s.containers.size() != s.ids.size())
                    return;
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
    // Windows 11 26xxx 的文件夹标题不再使用旧名称；只要内部网格已加载，仍视为文件夹已打开。
    if (!target && !folderGrids.empty())
        target = folderGrids.front().grid;
    if (target == activeFolder && !dirty)
        return;
    folder.restore();
    if (target != activeFolder)
        hideTileName();
    folderHovers.clear();
    folderMarks.clear();
    folderClicks.clear();
    if (target)
        for (auto& f : folderGrids)
            for (unsigned i = 0; i < f.grid.Items().Size(); ++i)
                if (auto cell = f.grid.ContainerFromIndex(i).try_as<FE>()) {
                    watchTileName(cell, true);
                    watchAppClicks(f.grid, cell);
                }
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
