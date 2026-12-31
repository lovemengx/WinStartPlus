#include "session.h"
#include <winrt/Windows.UI.Xaml.Data.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include "../platform/catalog.h"
#include "../platform/start-menu.h"
#include "../core/app-menu.h"

namespace plusmenu::ui {
std::vector<Key> Session::folderApps() {
    std::vector<Key> children;
    if (folderModels.empty())
        return children;
    auto collect = [&](ItemsControl members) {
        if (!members)
            return;
        for (unsigned j = 0; j < members.Items().Size(); ++j)
            try {
                Key id;
                if (auto child = members.ContainerFromIndex(j).try_as<FE>())
                    id = appId(Key(AutomationProperties::GetAutomationId(child)));
                if (id.empty()) {
                    auto model = members.Items().GetAt(j);
                    if (auto props = model.try_as<Windows::UI::Xaml::Data::ICustomPropertyProvider>())
                        for (auto field : {L"AppUserModelId", L"AppId", L"TileId"})
                            if (auto prop = props.GetCustomProperty(field)) {
                                Key raw(unbox_value_or<hstring>(prop.GetValue(model), L""));
                                id = raw.starts_with(L"tile-") ? appId(raw) : raw;
                                if (!id.empty())
                                    break;
                            }
                }
                if (!id.empty())
                    children.push_back(id);
            } catch (...) {
            }
    };
    for (auto& f : folderGrids)
        if (f.grid.IsLoaded())
            collect(f.grid);
    for (size_t i = 0; i < ids.size(); ++i) {
        if (!Layout::isFolder(ids[i]))
            continue;
        auto logos = find(containers.at(i), L"LogosItemsControl");
        if (logos)
            collect(logos.try_as<ItemsControl>());
    }
    return children;
}
void Session::drawShortcuts(bool reuse) {
    if (!localHost) {
        unsigned index{};
        if (!panel.Children().IndexOf(overlay, index))
            return;
        localHost = Canvas();
        span(localHost);
        panel.Children().InsertAt(index, localHost);
    }
    for (auto& [k, a] : state.localApps) {
        auto& c = shortcutsByKey[k];
        auto tile = c.root;
        bool existing = bool(tile.Parent());
        if (!existing) {
            c.target = a.target();
            tile.RenderTransform(c.shift);
            tile.Children().Append(c.icon);
            tile.Children().Append(c.caption);
            c.icon.Name(L"Logo");
            c.caption.Name(L"DisplayName");
            c.caption.TextAlignment(TextAlignment::Center);
            c.caption.TextTrimming(TextTrimming::CharacterEllipsis);
            c.caption.VerticalAlignment(VerticalAlignment::Bottom);
            c.icon.VerticalAlignment(VerticalAlignment::Top);
            AutomationProperties::SetAutomationId(tile, L"WinStartPlus.LocalApp");
            wirePointer(tile, k, a, c.icon);
            tile.ContextRequested(handler([k](Session& owner, auto, ContextRequestedEventArgs e) {
                e.Handled(true);
                Point p{};
                if (e.TryGetPosition(owner.main, p))
                    owner.shortcutCommands(k, p);
            }));
            localHost.Children().Append(tile);
        }
        auto at = slots.find(k);
        if (reuse && existing && at != slots.end() && tile.Visibility() == Visibility::Visible) {
            if (Canvas::GetLeft(tile) != at->second.X)
                Canvas::SetLeft(tile, at->second.X);
            if (Canvas::GetTop(tile) != at->second.Y)
                Canvas::SetTop(tile, at->second.Y);
            continue;
        }
        tile.Visibility(at == slots.end() ? Visibility::Collapsed : Visibility::Visible);
        if (at == slots.end())
            continue;
        AutomationProperties::SetName(tile, a.name);
        c.caption.Text(a.name);
        Canvas::SetLeft(tile, at->second.X);
        Canvas::SetTop(tile, at->second.Y);
        tile.Width(state.tile());
        tile.Height(state.tile());
        tile.Background(tileBrush);
        c.shift.Y(0);
        offsets.insert_or_assign(k, c.shift);
        c.caption.FontSize(state.compactLabel() ? 10 : 12);
        c.caption.Width(state.labelWidth(state.runAsAdmin.contains(k)));
        c.caption.Margin({0, 0, 0, double(state.labelBottom())});
        c.caption.Visibility(state.showLabels ? Visibility::Visible : Visibility::Collapsed);
        c.icon.Width(state.iconSize());
        c.icon.Height(state.iconSize());
        c.icon.Margin({0, double(state.iconTop()), 0, 0});
        int pixels = int(std::ceil(state.iconSize() * dpi));
        if (!c.pixels && c.icon.Source())
            c.pixels = int(std::ceil(32 * dpi));
        if (pixels > c.pixels) {
            sharpen(weak_from_this(), make_weak(c.icon), c.target, 0, pixels);
            c.pixels = pixels;
        }
        watchTileName(tile, false);
        paintMark(tile, c.target, k, false, tile);
    }
    updateAliases();
}
// 只在匹配的原生控件与本地格子对齐且图像可用时交接。
void Session::updateAliases() {
    std::erase_if(shortcutsByKey, [&](auto& pair) {
        auto& [key, tile] = pair;
        if (state.localApps.contains(key))
            return false;
        auto match = std::find_if(ids.begin(), ids.end(),
                                  [&](auto& id) { return sameApp(appId(id), appId(tile.target)); });
        if (match != ids.end() && slots.contains(*match) && tile.root.IsLoaded()) {
            auto cell = containers.at(match - ids.begin());
            auto goal = slots.at(*match);
            Canvas::SetLeft(tile.root, goal.X);
            Canvas::SetTop(tile.root, goal.Y);
            auto image = find(cell, L"Logo").template try_as<Image>();
            bool ready = cell.IsLoaded() && image && image.Source() && image.ActualWidth() > 0;
            if (ready) {
                auto p = origin(cell, overlay);
                ready = std::abs(p.X - goal.X) <= .5 && std::abs(p.Y - goal.Y) <= .5;
            }
            if (!ready) {
                // 不让尚在原生网格位置的同一图标接收点击或透过本地图标显示。
                if (tile.nativeVisibility.changes.empty()) {
                    tile.nativeVisibility.put(cell, UIElement::OpacityProperty(), box_value(0.));
                    tile.nativeVisibility.put(cell, UIElement::IsHitTestVisibleProperty(), box_value(false));
                }
                return false;
            }
        }
        tile.nativeVisibility.restore();
        removeChild(localHost, tile.root);
        return true;
    });
    if (shortcutsByKey.empty() && localHost) {
        removeChild(panel, localHost);
        localHost = nullptr;
    }
}
void Session::placeMenu(MenuFlyout menu, Point p) {
    float width = float(main.ActualWidth()), height = float(main.ActualHeight());
    Style style(Windows::UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter",
                                                     Windows::UI::Xaml::Interop::TypeKind::Metadata});
    auto limit = [&](DependencyProperty property, double value) {
        Setter setter;
        setter.Property(property);
        setter.Value(box_value(value));
        style.Setters().Append(setter);
    };
    limit(FE::MinWidthProperty(), std::min(120.f, width));
    limit(FE::MaxWidthProperty(), std::min(292.f, width));
    limit(FE::MaxHeightProperty(), height);
    menu.MenuFlyoutPresenterStyle(style);
    float extent = std::min(height, 24.f + 44.f * menu.Items().Size());
    float gap = std::min(width / 2, 154.f);
    p.X = std::clamp(p.X, gap, width - gap);
    bool below = p.Y < height * .5f;
    p.Y = below ? std::min(p.Y, height - extent) : std::max(p.Y, extent);
    FlyoutShowOptions opts;
    opts.Position(p);
    opts.Placement(below ? FlyoutPlacementMode::Bottom : FlyoutPlacementMode::Top);
    menu.ShowAt(main, opts);
}
static fire_and_forget openApplication(Key id) {
    try {
        auto hwnd = GetForegroundWindow();
        co_await resume_background();
        auto item = catalog::resolve(id);
        if (!item)
            throw hresult_error(E_FAIL);
        PIDLIST_ABSOLUTE raw{};
        check_hresult(SHGetIDListFromObject(item.get(), &raw));
        std::unique_ptr<std::remove_pointer_t<PIDLIST_ABSOLUTE>, decltype(&CoTaskMemFree)> keep(
            raw, CoTaskMemFree);
        SHELLEXECUTEINFOW operation{sizeof(operation)};
        operation.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        operation.lpIDList = raw;
        operation.nShow = SW_SHOWNORMAL;
        check_bool(ShellExecuteExW(&operation));
        if (GetForegroundWindow() == hwnd)
            dismissStart(hwnd);
    } catch (...) {
        MessageBoxW(nullptr, tr(L"无法打开应用，请检查是否已安装。", L"Unable to open this app."),
                    L"WinStartPlus", MB_OK | MB_ICONWARNING);
    }
}
void Session::launchShortcut(Key key) {
    auto it = state.localApps.find(key);
    if (it == state.localApps.end())
        return;
    auto target = it->second.target();
    if (state.runAsAdmin.contains(key)) {
        if (catalog::resolve(it->second.id))
            launchAdmin(controller, target, false);
    } else
        openApplication(it->second.id);
}
// Shell 仅提供当前应用支持的动作。按正式菜单的白名单筛选，忽略系统固定动词。
void Session::shortcutCommands(Key key, Point point) try {
    auto it = state.localApps.find(key);
    if (it == state.localApps.end())
        return;
    auto app = it->second;
    auto target = app.target();
    context.clear();
    MenuFlyout fly;
    auto add = [&](Key name, const wchar_t* glyph, auto callback) {
        MenuFlyoutItem item;
        item.Text(name);
        FontIcon icon;
        icon.Glyph(glyph);
        icon.FontSize(16);
        item.Icon(icon);
        item.Click(handler(callback));
        fly.Items().Append(item);
        return item;
    };
    auto remove =
        add(tr(L"从开始菜单中移除", L"Remove from Start menu"), L"\uE74D", [key](Session& s, auto, auto) {
            if (!s.state.locked && s.state.eraseLocal(key)) {
                s.saveState();
                s.layout();
                s.refreshShelf();
            }
        });
    auto item = catalog::resolve(app.id);
    com_ptr<IContextMenu> verbs;
    if (item && SUCCEEDED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(verbs.put())))) {
        std::shared_ptr<std::remove_pointer_t<HMENU>> menu(CreatePopupMenu(), DestroyMenu);
        if (menu && SUCCEEDED(verbs->QueryContextMenu(menu.get(), 0, 1, 0x6fff, CMF_NORMAL))) {
            for (int n = 0; n < GetMenuItemCount(menu.get()); ++n) {
                UINT id = GetMenuItemID(menu.get(), n);
                if (!id || id > 0x6fff ||
                    GetMenuState(menu.get(), n, MF_BYPOSITION) & (MF_DISABLED | MF_GRAYED))
                    continue;
                wchar_t body[512]{}, verb[128]{};
                GetMenuStringW(menu.get(), n, body, 512, MF_BYPOSITION);
                verbs->GetCommandString(id - 1, GCS_VERBW, nullptr, reinterpret_cast<char*>(verb), 128);
                Key label(body);
                if (auto p = label.find(L"(&"); p != Key::npos)
                    label.resize(p);
                std::erase(label, L'&');
                while (!label.empty() && label.back() == L' ')
                    label.pop_back();
                if (!_wcsicmp(verb, L"runas"))
                    label = tr(L"以管理员身份运行", L"Run as administrator");
                auto action = appmenu::identify(label).action;
                if (action == appmenu::Count || action == appmenu::Start)
                    continue;
                auto glyph = action == appmenu::Uninstall ? L"\uE74D"
                             : action == appmenu::Taskbar ? L"\uE718"
                                                          : L"\uE8B7";
                add(label, glyph, [verbs, menu, id, key](Session& s, auto, auto) {
                    if (!s.state.localApps.contains(key))
                        return;
                    CMINVOKECOMMANDINFO info{sizeof(info)};
                    info.lpVerb = MAKEINTRESOURCEA(id - 1);
                    info.nShow = SW_SHOWNORMAL;
                    verbs->InvokeCommand(&info);
                });
            }
        }
    }
    decorateMenu(fly.Items(), key, target, false);
    remove.IsEnabled(!state.locked);
    placeMenu(fly, point);
} catch (...) {
}
} // namespace plusmenu::ui
