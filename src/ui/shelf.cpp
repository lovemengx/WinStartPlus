#include "session.h"
#include "../storage/settings.h"
#include "../platform/app-classifier.h"
#include <winrt/Windows.UI.Xaml.Media.Animation.h>
namespace plusmenu::ui {
namespace {
template <class T> T named(T item, const wchar_t* name) {
    AutomationProperties::SetAutomationId(item, L"WinStartPlus." + Key(name));
    return item;
}
bool matchesText(const Key& value, const Key& part) {
    return part.empty() ||
           FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | NORM_IGNORECASE, value.c_str(), -1,
                           part.c_str(), -1, nullptr, nullptr, nullptr, 0) >= 0;
}
struct Ordinal {
    bool operator()(const Key& a, const Key& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};
} // namespace
struct Session::Shelf : std::enable_shared_from_this<Shelf> {
    Session& s;
    Border frame;
    Grid content;
    StackPanel toolbar;
    TextBox search;
    ScrollViewer upper, view;
    Canvas surface;
    TextBlock count, message, hint;
    Border create;
    Grid newHint{nullptr};
    Changes margin;
    bool open = false, loading = true, error = false, added = false, inside = false;
    ULONGLONG closeAt{};
    double w{}, h{}, space{}, reserved{}, scale{};
    std::shared_ptr<std::atomic_bool> cancelled;
    struct Cell {
        Grid root;
        Image image;
        TextBlock name;
    };
    std::map<Key, Cell, Ordinal> cells;
    std::set<Key, Ordinal> ignored;
    std::vector<LocalApp> all, visible;
    enum Filter {
        All,
        System,
        User
    };
    static constexpr int FilterCount = 3;
    Filter selected = All;
    StackPanel tabs;
    Button buttons[FilterCount];
    double offsets[FilterCount]{};
    bool resetScroll = false;
    std::set<Key, Ordinal> systemApps;
    std::map<Key, ImageSource, Ordinal> iconCache;

    void choose(Filter next) {
        if (selected == next || !open || closing || s.gesture.owner)
            return;
        offsets[selected] = view.VerticalOffset();
        selected = next;
        resetScroll = true;
        s.refreshShelf();
    }
    void resetOffsets() {
        for (auto& offset : offsets)
            offset = 0;
        resetScroll = true;
    }
    void updateTabs(const int (&counts)[FilterCount]) {
        using namespace Windows::UI::ViewManagement;
        const wchar_t* labels[] = {tr(L"全部", L"All"), tr(L"系统内置", L"Built-in"),
                                   tr(L"用户安装", L"Installed")};
        const bool stackedTabs = w < 540;
        const double width = stackedTabs ? (w - 58) / FilterCount : 100.;
        tabs.Margin({0, stackedTabs ? 69. : 36., 0, 0});
        search.Margin({stackedTabs ? 0. : width * FilterCount + 12, 36, 0, 0});
        UISettings colors;
        auto accent =
            AccessibilitySettings().HighContrast()
                ? colors.UIElementColor(UIElementType::Highlight)
                : colors.GetColorValue(s.main.ActualTheme() == ElementTheme::Dark ? UIColorType::AccentLight1
                                                                                  : UIColorType::AccentDark1);
        for (int i = 0; i < FilterCount; ++i) {
            auto& button = buttons[i];
            auto text = Key(labels[i]) + L"  " + std::to_wstring(counts[i]);
            if (unbox_value_or<hstring>(button.Content(), L"") != text) {
                button.Content(box_value(hstring(text)));
                AutomationProperties::SetName(button, text);
            }
            button.Width(width);
            button.FontWeight(i == selected ? Windows::UI::Text::FontWeights::SemiBold()
                                            : Windows::UI::Text::FontWeights::Normal());
            button.BorderBrush(i == selected ? SolidColorBrush(accent) : clearBrush());
            AutomationProperties::SetItemStatus(button, i == selected ? tr(L"已选择", L"Selected") : L"");
        }
    }
    ~Shelf() {
        if (cancelled)
            *cancelled = true;
    }
    Shelf(Session& session, ScrollViewer viewer) : s(session), upper(viewer) {}
    Animation::Storyboard animation{nullptr};
    bool closing{};
    void animate(bool leave) {
        if (animation)
            animation.Stop();
        closing = leave;
        frame.IsHitTestVisible(!leave);
        create.IsHitTestVisible(!leave);
        if (!Windows::UI::ViewManagement::UISettings().AnimationsEnabled()) {
            if (leave)
                hide();
            return;
        }
        Animation::DoubleAnimation fade;
        fade.From(leave ? 1. : 0.);
        fade.To(leave ? 0. : 1.);
        fade.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(180)));
        animation = Animation::Storyboard();
        Animation::Storyboard::SetTarget(fade, frame);
        Animation::Storyboard::SetTargetProperty(fade, L"Opacity");
        animation.Children().Append(fade);
        if (leave)
            animation.Completed([weak = weak_from_this()](auto, auto) noexcept {
                try {
                    if (auto d = weak.lock(); d && d->closing)
                        d->hide();
                } catch (...) {
                }
            });
        animation.Begin();
    }
    void hide() {
        closing = false;
        if (animation)
            animation.Stop();
        open = false;
        margin.restore();
        reserved = 0;
        removeChild(s.main, frame);
        removeChild(s.main, create);
    }
    void setup() {
        span(frame);
        span(create);
        frame.VerticalAlignment(VerticalAlignment::Bottom);
        frame.CornerRadius({12, 12, 12, 12});
        frame.BorderThickness({1, 1, 1, 1});
        frame.Padding({12, 6, 12, 6});
        frame.Child(content);
        frame.BorderBrush(SolidColorBrush({52, 128, 128, 128}));
        create.VerticalAlignment(VerticalAlignment::Bottom);
        create.Height(26);
        create.Background(clearBrush());
        TextBlock label;
        label.FontSize(12);
        label.Text(tr(L"＋  拖到此处新建分组", L"+  Drop here to create a group"));
        label.HorizontalAlignment(HorizontalAlignment::Center);
        label.VerticalAlignment(VerticalAlignment::Center);
        Grid strip;
        newHint = s.insertionHint();
        newHint.Visibility(Visibility::Collapsed);
        newHint.Children()
            .GetAt(newHint.Children().Size() - 1)
            .as<Border>()
            .VerticalAlignment(VerticalAlignment::Bottom);
        strip.Children().Append(newHint);
        strip.Children().Append(label);
        create.Child(strip);
        create.ContextRequested(
            s.handler([](Session& owner, auto, ContextRequestedEventArgs e) { owner.showOptions(e); }));
        auto top = [&](FE e, int y, int height) {
            e.Margin({0, double(y), 0, 0});
            e.VerticalAlignment(VerticalAlignment::Top);
            e.Height(height);
            content.Children().Append(e);
        };
        StackPanel title;
        title.Orientation(Orientation::Horizontal);
        title.HorizontalAlignment(HorizontalAlignment::Left);
        label = TextBlock();
        label.Text(tr(L"未固定应用", L"Unpinned apps"));
        label.VerticalAlignment(VerticalAlignment::Center);
        label.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
        title.Children().Append(label);
        Border badge;
        badge.CornerRadius({10, 10, 10, 10});
        badge.Background(SolidColorBrush({35, 128, 128, 128}));
        badge.Margin({8, 5, 0, 5});
        badge.Padding({7, 0, 7, 0});
        count.FontSize(12);
        count.VerticalAlignment(VerticalAlignment::Center);
        badge.Child(named(count, L"Count"));
        title.Children().Append(badge);
        top(title, 0, 32);
        toolbar.HorizontalAlignment(HorizontalAlignment::Right);
        toolbar.Orientation(Orientation::Horizontal);
        top(toolbar, 0, 32);
        auto button = [&](const wchar_t* id, const wchar_t* caption, const wchar_t* glyph, auto action) {
            Button cmd = named(Button(), id);
            cmd.Background(clearBrush());
            cmd.BorderThickness({});
            cmd.MinWidth(36);
            if (glyph) {
                FontIcon icon;
                icon.Glyph(glyph);
                icon.FontSize(14);
                cmd.Content(icon);
            } else
                cmd.Content(box_value(hstring(caption)));
            ToolTipService::SetToolTip(cmd, box_value(hstring(caption)));
            AutomationProperties::SetName(cmd, caption);
            cmd.Click(s.handler([action](Session& owner, auto, auto) {
                if (auto page = owner.shelf)
                    action(*page);
            }));
            toolbar.Children().Append(cmd);
        };
        button(L"Refresh", tr(L"刷新", L"Refresh"), L"\uE72C", [](Shelf& d) { d.scan(); });
        button(L"Clear", tr(L"清空", L"Clear"), nullptr, [](Shelf& d) { d.s.dismissShelf(true); });
        button(L"Close", tr(L"关闭", L"Close"), L"\uE711", [](Shelf& d) { d.s.dismissShelf(false); });
        search.PlaceholderText(tr(L"筛选应用…", L"Filter apps…"));
        search.FontSize(12);
        top(named(search, L"Filter"), 36, 32);
        search.TextChanged(s.handler([](Session& owner, auto, auto) {
            if (auto page = owner.shelf)
                page->resetOffsets();
            owner.refreshShelf();
        }));
        tabs.Orientation(Orientation::Horizontal);
        tabs.HorizontalAlignment(HorizontalAlignment::Left);
        const wchar_t* tabIds[] = {L"AllApps", L"SystemApps", L"UserApps"};
        for (int i = 0; i < FilterCount; ++i) {
            auto& tab = buttons[i];
            named(tab, tabIds[i]);
            tab.Height(30);
            tab.FontSize(12);
            tab.Padding({2, 0, 2, 0});
            tab.BorderThickness({0, 0, 0, 2});
            tab.Background(clearBrush());
            tab.Click(s.handler([filter = Filter(i)](Session& owner, auto, auto) {
                if (auto page = owner.shelf)
                    page->choose(filter);
            }));
            tabs.Children().Append(tab);
        }
        top(tabs, 36, 32);
        view.HorizontalScrollMode(ScrollMode::Disabled);
        view.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        if (Windows::UI::ViewManagement::UISettings().AnimationsEnabled()) {
            Animation::TransitionCollection moves;
            moves.Append(Animation::RepositionThemeTransition());
            surface.ChildrenTransitions(moves);
        }
        view.Content(surface);
        view.Margin({0, 74, 0, 20});
        content.Children().Append(view);
        view.ViewChanged(s.handler([](Session& owner, auto, auto) {
            if (auto page = owner.shelf)
                page->paint();
        }));
        message.HorizontalAlignment(HorizontalAlignment::Center);
        message.VerticalAlignment(VerticalAlignment::Center);
        message.Margin({0, 74, 0, 20});
        message.IsHitTestVisible(false);
        content.Children().Append(message);
        hint.Text(tr(L"拖动应用到上方分组即可添加", L"Drag an app to a group above to add it"));
        hint.FontSize(12);
        hint.Opacity(.75);
        hint.VerticalAlignment(VerticalAlignment::Bottom);
        content.Children().Append(hint);
        frame.PointerEntered([weak = weak_from_this()](auto, auto) {
            if (auto d = weak.lock())
                d->inside = true;
        });
        frame.PointerExited([weak = weak_from_this()](auto, auto) {
            if (auto d = weak.lock())
                d->inside = false;
        });
    }
    static fire_and_forget fetch(std::weak_ptr<Shelf> weak, HWND controller,
                                 std::shared_ptr<std::atomic_bool> stop) {
        apartment_context ui;
        bool complete = false;
        std::vector<LocalApp> entries;
        std::set<Key, Ordinal> system;
        try {
            co_await resume_background();
            DWORD_PTR pipe{};
            if (!SendMessageTimeoutW(controller, notifyCatalog, GetCurrentProcessId(),
                                     LPARAM(GetForegroundWindow()), SMTO_ABORTIFHUNG, 3000, &pipe) ||
                !pipe)
                throw hresult_error(E_FAIL);
            catalog::Pipe input(HANDLE(pipe), CloseHandle);
            auto read = [&](void* p, DWORD n) {
                while (n) {
                    DWORD got{};
                    if (*stop || !ReadFile(input.get(), p, n, &got, nullptr) || !got)
                        return false;
                    p = static_cast<char*>(p) + got;
                    n -= got;
                }
                return true;
            };
            std::set<Key, Ordinal> seen;
            wchar_t dir[MAX_PATH]{};
            GetWindowsDirectoryW(dir, MAX_PATH);
            const Key windows(dir);
            DWORD n[2]{};
            while (!stop->load() && read(n, sizeof n)) {
                if (!n[0] && !n[1]) {
                    complete = true;
                    break;
                }
                if (!n[0] || !n[1] || n[0] > 32767 || n[1] > 32767)
                    break;
                LocalApp item{Key(n[0], 0), Key(n[1], 0)};
                if (!read(item.id.data(), n[0] * 2) || !read(item.name.data(), n[1] * 2))
                    break;
                if (seen.insert(item.id).second) {
                    if (catalog::builtIn(item.id, windows))
                        system.insert(item.id);
                    entries.push_back(std::move(item));
                }
            }
            std::stable_sort(entries.begin(), entries.end(), [](auto& a, auto& b) {
                return CompareStringEx(LOCALE_NAME_USER_DEFAULT, SORT_DIGITSASNUMBERS | NORM_IGNORECASE,
                                       a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr,
                                       0) == CSTR_LESS_THAN;
            });
        } catch (...) {
        }
        try {
            co_await ui;
            auto d = weak.lock();
            if (!d || *stop)
                co_return;
            d->all = std::move(entries);
            d->systemApps = std::move(system);
            d->loading = false;
            d->error = !complete;
            d->s.refreshShelf();
        } catch (...) {
        }
    }
    void scan() {
        s.catalogRevision = 0;
        if (cancelled)
            *cancelled = true;
        cancelled = std::make_shared<std::atomic_bool>();
        loading = true;
        error = added = false;
        ignored.clear();
        systemApps.clear();
        iconCache.clear();
        resetOffsets();
        all.clear();
        cells.clear();
        surface.Children().Clear();
        refresh();
        fetch(weak_from_this(), s.controller, cancelled);
    }
    int columns() const {
        return std::max(1, int((w - 74) / 78));
    }
    void refresh() {
        if (!open)
            return;
        auto native = s.folderApps();
        std::set<Key, Ordinal> excluded(ignored);
        for (auto& id : native)
            excluded.insert(id);
        for (auto& key : s.ids)
            excluded.insert(appId(key));
        for (auto& [_, item] : s.state.localApps)
            excluded.insert(item.id);
        Key query(search.Text());
        visible.clear();
        int counts[FilterCount]{};
        int total = 0;
        for (auto& a : all) {
            if (excluded.contains(a.id))
                continue;
            ++total;
            if (!matchesText(a.name, query))
                continue;
            ++counts[All];
            const auto filter = systemApps.contains(a.id) ? System : User;
            ++counts[filter];
            if (selected == All || selected == filter)
                visible.push_back(a);
        }
        if (!loading && !error && total && query.empty() && selected != All && !counts[selected]) {
            selected = All;
            resetScroll = true;
            visible.reserve(total);
            for (auto& a : all)
                if (!excluded.contains(a.id))
                    visible.push_back(a);
        }
        count.Text(std::to_wstring(total));
        if (scale != s.dpi) {
            scale = s.dpi;
            iconCache.clear();
            cells.clear();
            surface.Children().Clear();
        }
        // 同一帧连续刷新时，ActualHeight 可能尚未扣除刚设置的下边距。
        if (!reserved || h != s.main.ActualHeight() || w != s.main.ActualWidth())
            space = upper.ActualHeight() + reserved;
        w = s.main.ActualWidth();
        h = s.main.ActualHeight();
        auto bottom = std::max(64., h - origin(s.footer, s.main).Y);
        int rowCount = int(visible.size() + columns() - 1) / columns();
        double cap = std::min(360., std::floor(space * .4));
        if (w < 350 || space < 325) {
            s.dismissShelf(true);
            return;
        }
        updateTabs(counts);
        const double inset = w < 540 ? 102. : 74.;
        const double minimum = inset + 96;
        bool shortShelf = cap < minimum + 20;
        hint.Visibility(shortShelf ? Visibility::Collapsed : Visibility::Visible);
        view.Margin({0, inset, 0, shortShelf ? 0. : 20.});
        message.Margin(view.Margin());
        double height = std::min(std::max(cap, minimum), inset + 36. + 80. * std::max(rowCount, 1));
        frame.Margin({15, 0, 15, bottom + 4});
        frame.Height(height);
        create.Margin({20, 0, 20, bottom + height + 4});
        if (reserved != height + 30) {
            margin.restore();
            auto m = upper.Margin();
            reserved = height + 30;
            m.Bottom += reserved;
            margin.put(upper, FE::MarginProperty(), box_value(m));
        }
        const bool dark = s.main.ActualTheme() == ElementTheme::Dark;
        frame.Background(SolidColorBrush(dark ? Windows::UI::Color{255, 48, 48, 48}
                                              : Windows::UI::Color{255, 243, 243, 243}));
        surface.Width(w - 74);
        surface.Height(80. * rowCount);
        if (resetScroll) {
            resetScroll = false;
            view.UpdateLayout();
            view.ChangeView(nullptr,
                            box_value(std::min(offsets[selected], view.ScrollableHeight()))
                                .as<Windows::Foundation::IReference<double>>(),
                            nullptr, true);
        }
        message.Text(loading            ? tr(L"正在扫描未固定应用…", L"Scanning…")
                     : error            ? tr(L"扫描失败，请重试", L"Scan failed. Retry.")
                     : total            ? tr(L"未找到匹配的应用", L"No matches")
                     : added            ? tr(L"已全部添加", L"All apps added")
                     : !ignored.empty() ? tr(L"本次列表已清空", L"List cleared")
                                        : tr(L"暂无可添加的应用", L"No apps available"));
        message.Visibility(rowCount ? Visibility::Collapsed : Visibility::Visible);
        closeAt = !total && !loading && !error ? GetTickCount64() + 3000 : 0;
        paint();
    }

    void commands(LocalApp app, ImageSource image, Point p) {
        MenuFlyout menu;
        MenuFlyoutSubItem groups;
        groups.Text(tr(L"添加到分组", L"Add to group"));
        auto make = [&](Key text, DropTarget target) {
            MenuFlyoutItem item;
            item.Text(text);
            item.Click(s.handler([app, image, target](Session& owner, auto, auto) {
                if (!owner.shelf || owner.state.locked)
                    return;
                if (target.kind == DropKind::Ignore) {
                    owner.shelf->ignored.insert(app.id);
                    owner.refreshShelf();
                } else
                    owner.placeApp({}, app, image, target);
            }));
            return item;
        };
        for (size_t i = 0; i < s.state.groupCount(); ++i) {
            auto& g = s.state.groups[i];
            groups.Items().Append(make(g.title.empty() ? tr(L"未命名", L"Untitled") : g.title,
                                       {DropKind::Insert, i, g.items.size()}));
        }
        groups.IsEnabled(s.state.groupCount() > 0);
        menu.Items().Append(groups);
        menu.Items().Append(
            make(tr(L"添加到新分组", L"Add to new group"), {DropKind::NewGroup, s.state.groupCount()}));
        menu.Items().Append(MenuFlyoutSeparator());
        menu.Items().Append(make(tr(L"从本次列表移除", L"Dismiss from this list"), {}));
        s.placeMenu(menu, p);
    }
    void paint() {
        if (!open)
            return;
        int cols = columns();
        double pitch = (w - 74) / cols;
        int top = std::max(0, int(std::min(view.VerticalOffset(),
                                           std::max(0., surface.Height() - view.ActualHeight())) /
                                  80) -
                                  1) *
                  cols;
        // 360 DIP 抽屉最多显示四行，滚动时上下各预留一行。
        int end = std::min(int(visible.size()), top + cols * (top ? 6 : 5));
        std::set<Key, Ordinal> keep;
        for (int i = top; i < end; ++i) {
            auto app = visible[i];
            keep.insert(app.id);
            auto [it, fresh] = cells.try_emplace(app.id);
            auto& cell = it->second;
            if (fresh) {
                auto& tile = cell.root;
                tile.Height(80);
                tile.Background(clearBrush());
                tile.CornerRadius({6, 6, 6, 6});
                AutomationProperties::SetName(tile, app.name);
                ToolTipService::SetToolTip(tile, box_value(hstring(app.name)));
                auto icon = cell.image;
                icon.Name(L"Logo");
                icon.Width(32);
                icon.Height(32);
                icon.VerticalAlignment(VerticalAlignment::Top);
                icon.Margin({0, 4, 0, 0});
                tile.Children().Append(icon);
                auto label = cell.name;
                label.Text(app.name);
                label.FontSize(12);
                label.TextWrapping(TextWrapping::Wrap);
                label.MaxLines(2);
                label.TextTrimming(TextTrimming::CharacterEllipsis);
                label.TextAlignment(TextAlignment::Center);
                label.Margin({3, 40, 3, 0});
                tile.Children().Append(label);
                s.wirePointer(tile, {}, app, icon);
                tile.ContextRequested(
                    s.handler([app, icon](Session& owner, auto, ContextRequestedEventArgs e) {
                        Point pos{};
                        e.Handled(true);
                        if (auto page = owner.shelf; page && e.TryGetPosition(owner.main, pos))
                            page->commands(app, icon.Source(), pos);
                    }));
                surface.Children().Append(tile);
                if (auto cached = iconCache.find(app.id); cached != iconCache.end())
                    icon.Source(cached->second);
                else
                    Session::sharpen(s.weak_from_this(), make_weak(icon), app.target(), 0,
                                     int(std::ceil(32 * s.dpi)));
            }
            cell.root.Width(pitch);
            Canvas::SetLeft(cell.root, (i % cols) * pitch);
            Canvas::SetTop(cell.root, i / cols * 80.);
        }
        std::erase_if(cells, [&](auto& entry) {
            if (keep.contains(entry.first) || entry.second.root == s.gesture.owner)
                return false;
            if (iconCache.size() < 256 && entry.second.image.Source())
                iconCache.try_emplace(entry.first, entry.second.image.Source());
            removeChild(surface, entry.second.root);
            return true;
        });
    }
};
void Session::showShelf() try {
    if (state.locked)
        return;
    ScrollViewer upper{nullptr};
    for (auto node = parent(panel); node; node = parent(node))
        if ((upper = node.try_as<ScrollViewer>()))
            break;
    if (!upper || main.ActualWidth() < 350 || upper.ActualHeight() + (shelf ? shelf->reserved : 0) < 325) {
        Flyout f;
        TextBlock text;
        text.Text(tr(L"请适当放大开始菜单", L"Enlarge Start to show apps"));
        f.Content(text);
        f.ShowAt(footer);
        return;
    }
    bool fresh = !shelf;
    if (fresh) {
        shelf = std::make_shared<Shelf>(*this, upper);
        shelf->setup();
    }
    auto page = shelf;
    if (!page->open) {
        page->open = true;
        main.Children().Append(page->frame);
        main.Children().Append(page->create);
        page->animate(false);
    } else if (page->closing) {
        page->animate(false);
    }
    if (fresh)
        page->scan();
    else
        page->refresh();
    page->search.Focus(FocusState::Programmatic);
} catch (...) {
    dismissShelf(true);
}
void Session::dismissShelf(bool discard) {
    if (!shelf)
        return;
    if (!discard && shelf->open) {
        if (!shelf->closing)
            shelf->animate(true);
        return;
    }
    shelf->hide();
    if (discard)
        shelf.reset();
}
void Session::refreshShelf() try {
    if (auto page = shelf)
        page->refresh();
} catch (...) {
    dismissShelf(true);
}
void Session::shelfTick(bool showing) {
    auto page = shelf;
    if (!showing || state.locked) {
        dismissShelf(true);
        return;
    }
    if (!page->open || page->closing)
        return;
    if (page->scale != dpi || page->w != main.ActualWidth() || page->h != main.ActualHeight())
        refreshShelf();
    if (page->closeAt) {
        if (page->inside || gesture.owner || page->search.FocusState() == FocusState::Keyboard)
            page->closeAt = GetTickCount64() + 3000;
        else if (GetTickCount64() >= page->closeAt)
            dismissShelf(false);
    }
}
void Session::placeApp(Key key, LocalApp app, ImageSource source, DropTarget dest) {
    if (state.locked || dest.kind == DropKind::Ignore || dest.group >= state.groups.size())
        return;
    const bool adding = key.empty();
    if (adding) {
        if (!shelf || !shelf->open)
            return;
        key = newLocalKey();
        if (!state.addLocal(key, app, state.groupCount(), state.groups.back().items.size()))
            return;
        if (source)
            shortcutsByKey[key].icon.Source(source);
        shelf->added = true;
    } else if (!state.localApps.contains(key))
        return;
    const bool localPlacement = !dirty && dest.kind == DropKind::Insert;
    const bool reuse = localPlacement && !state.groups[dest.group].collapsed;
    const auto& items = state.groups[dest.group].items;
    const bool reorderOnly = !adding && reuse && std::ranges::find(items, key) != items.end();
    if (dest.kind == DropKind::NewGroup) {
        state.split(key, dest.group);
        pendingEdit = int(dest.group);
    } else
        state.move(key, dest.group, dest.gap);
    saveState();
    // 在现有行追加一个格子时，只替换行尾热区并定位这一组。
    // 换行、折叠和分组结构变化仍走常规路径。
    if ((adding || reorderOnly) && reuse && !dragSurface && !zonesEnabled &&
        dest.group < state.groupCount() && rows.size() == state.groups.size() &&
        columns == state.columnsForList(int(menuWidth())) && list.Items().Size() == ids.size() &&
        dragGroup < 0 && plan.starts.size() == state.groups.size()) {
        const auto& group = state.groups[dest.group];
        const auto last = group.items.size() - 1;
        int y = plan.starts[dest.group];
        auto positionGroup = [&] {
            for (size_t j = 0; j <= last; ++j) {
                auto rect = state.tileSlot(y, int(j), columns);
                slots[group.items[j]] = {float(rect.left), float(rect.top)};
            }
            drawShortcuts(true);
            if (reorderOnly || dest.gap < last)
                position();
            dirty = false;
        };
        // 组内排序不改变热区和其他组的位置，也不改变候选列表。
        if (reorderOnly) {
            positionGroup();
            return;
        }
        if (last % columns) {
            auto slot = state.tileSlot(y, int(last), columns);
            auto children = overlay.Children();
            for (unsigned i = children.Size(); i > 0; --i) {
                auto blank = children.GetAt(i - 1).try_as<Border>();
                if (!blank || blank.Name() != L"WinStartPlusBlank" || Canvas::GetTop(blank) != slot.top ||
                    Canvas::GetLeft(blank) != slot.left)
                    continue;
                children.RemoveAt(i - 1);
                int split = state.insertSplit(), right = slot.left + state.pitch();
                dropZone(slot.left, slot.top, split, state.row(), dest.group, last);
                dropZone(slot.left + split, slot.top, state.pitch() - split, state.row(), dest.group,
                         last + 1);
                dropZone(right, slot.top, int(menuWidth()) + 24 - right, state.row(), dest.group, last + 1,
                         true);
                positionGroup();
                refreshShelf();
                return;
            }
        }
    }
    layout(localPlacement);
    if (adding)
        refreshShelf();
}
} // namespace plusmenu::ui
namespace plusmenu::ui {
static ScrollViewer scrollParent(FE element) {
    for (auto p = parent(element); p; p = parent(p))
        if (auto view = p.try_as<ScrollViewer>())
            return view;
    return nullptr;
}
static bool within(const FE& view, const FE& root, Point p) {
    if (!view || !view.IsLoaded())
        return false;
    auto o = origin(view, root);
    return p.X >= o.X && p.Y >= o.Y && p.X < o.X + view.ActualWidth() && p.Y < o.Y + view.ActualHeight();
}
void Session::wirePointer(const FE& source, Key key, LocalApp app, Image icon) {
    source.PointerEntered([](const Inspectable& sender, auto) { sender.as<FE>().Opacity(.8); });
    source.PointerExited(handler([](Session& s, const Inspectable& sender, auto) {
        if (s.gesture.owner != sender || s.gesture.key.empty() || !s.gesture.ghost)
            sender.as<FE>().Opacity(1.);
    }));
    source.PointerPressed(handler([key, app, icon](Session& s, const Inspectable& sender,
                                                   PointerRoutedEventArgs e) {
        auto press = e.GetCurrentPoint(s.main);
        auto node = sender.as<FE>();
        if (s.gesture.owner || !press.Properties().IsLeftButtonPressed() || !node.CapturePointer(e.Pointer()))
            return;
        auto& g = s.gesture;
        g.owner = node;
        g.key = key;
        g.app = app;
        g.start = g.last = press.Position();
        g.pointer = e.Pointer().PointerId();
        g.source = icon.Source();
        node.Opacity(.58);
        e.Handled(true);
    }));
    source.PointerMoved(handler([](Session& s, const Inspectable& sender, PointerRoutedEventArgs e) {
        if (s.gesture.owner == sender && s.gesture.pointer == e.Pointer().PointerId()) {
            s.movePointer(e.GetCurrentPoint(s.main).Position());
            e.Handled(true);
        }
    }));
    source.PointerReleased(handler([](Session& s, const Inspectable& sender, PointerRoutedEventArgs e) {
        if (s.gesture.owner != sender || s.gesture.pointer != e.Pointer().PointerId())
            return;
        s.movePointer(e.GetCurrentPoint(s.main).Position());
        s.finishPointer(!(GetAsyncKeyState(VK_ESCAPE) & 0x8000));
        e.Handled(true);
    }));
    auto cancel = handler([](Session& s, const Inspectable& sender, auto) {
        if (s.gesture.owner == sender)
            s.finishPointer(false);
    });
    source.PointerCanceled(cancel);
    source.PointerCaptureLost(cancel);
}
void Session::movePointer(Point p, bool onTimer) {
    auto& g = gesture;
    g.last = p;
    if (!g.ghost) {
        if (state.locked || std::hypot(p.X - g.start.X, p.Y - g.start.Y) < 5)
            return;
        hideTileName();
        g.ghost = Image();
        if (g.source)
            g.ghost.Source(g.source);
        g.ghost.Width(state.iconSize());
        g.ghost.Height(state.iconSize());
        g.ghost.IsHitTestVisible(false);
        span(g.ghost);
        g.ghost.HorizontalAlignment(HorizontalAlignment::Left);
        g.ghost.VerticalAlignment(VerticalAlignment::Top);
        main.Children().Append(g.ghost);
        if (!g.key.empty())
            g.owner.Opacity(0.);
    }
    // 按下时可能仍在后台读取图标，拖动期间继续复用原控件加载的图像。
    if (!g.source) {
        if (auto image = find(g.owner, L"Logo").try_as<Image>()) {
            g.source = image.Source();
            if (g.source)
                g.ghost.Source(g.source);
        }
    }
    const auto radius = g.ghost.Width() / 2;
    g.ghost.Margin({p.X - radius, p.Y - radius, 0, 0});
    auto view = scrollParent(panel);
    auto at = origin(overlay, main);
    auto inNew = shelf && shelf->open && within(shelf->create, main, p);
    int x = int(p.X - at.X), y = int(p.Y - at.Y);
    indicate(-1, 0);
    if (shelf)
        shelf->newHint.Visibility(inNew ? Visibility::Visible : Visibility::Collapsed);
    if (!inNew && (!within(view, main, p) || x < 0 || x > menuWidth() + 16)) {
        g.hover = -1;
        g.scroll = {};
        reorder.stopMotion();
        return;
    }
    int edge = 0;
    if (!inNew) {
        auto top = origin(view, main).Y;
        edge = p.Y < top + 19 ? -1 : p.Y > top + view.ActualHeight() - 19 ? 1 : 0;
    }
    // 只有时钟回调推进滚动。鼠标移动和松手只更新方向及落点。
    if (int dy = g.scroll.advance(edge, GetTickCount64(), onTimer)) {
        const auto offset = std::clamp(view.VerticalOffset() + dy, 0., view.ScrollableHeight());
        if (offset != view.VerticalOffset())
            view.ChangeView(nullptr, box_value(offset).as<Windows::Foundation::IReference<double>>(), nullptr,
                            true);
    }
    auto hit =
        inNew ? DropTarget{DropKind::NewGroup, state.groupCount()} : plan.hitTest(state, columns, x, y);
    if (hit.kind == DropKind::Ignore) {
        reorder.stopMotion();
        g.hover = -1;
        return;
    }
    bool insert = hit.kind == DropKind::Insert;
    int group = insert ? int(hit.group) : -1;
    int hover = edge ? -1 : group;
    if (hover != g.hover) {
        g.since = GetTickCount64();
        g.hover = hover;
    }
    if (!edge && insert && state.groups[group].collapsed && GetTickCount64() - g.since >= 600) {
        const bool firstExpansion = g.expanded < 0;
        if (!firstExpansion)
            state.groups[g.expanded].collapsed = true;
        g.expanded = group;
        state.groups[group].collapsed = false;
        layout(firstExpansion && !dirty);
    }
    if (insert && !state.groups[group].collapsed) {
        previewMove(hit.group, hit.gap);
        return;
    }
    reorder.stopMotion();
    if (inNew)
        return;
    if (insert) {
        indicate(plan.starts[group], Layout::headingHeight);
    } else if (y >= plan.bottom) {
        indicate(plan.bottom, 28);
    } else {
        auto [start, end] = state.creationBand(hit.group, plan.starts.at(hit.group));
        indicate(start, std::min(28, end - start));
    }
}
void Session::finishPointer(bool commit) {
    if (!gesture.owner)
        return;
    auto g = std::exchange(gesture, PointerMove{});
    g.owner.Opacity(1.);
    g.owner.ReleasePointerCaptures();
    if (!g.ghost) {
        if (commit && !g.key.empty() && within(g.owner, main, g.last))
            launchShortcut(g.key);
        return;
    }
    removeChild(main, g.ghost);
    reorder.stopMotion();
    indicate(-1, 0);
    if (shelf)
        shelf->newHint.Visibility(Visibility::Collapsed);
    auto at = origin(overlay, main);
    int x = int(g.last.X - at.X), y = int(g.last.Y - at.Y);
    DropTarget dest;
    if (commit && !state.locked) {
        if (shelf && shelf->open && within(shelf->create, main, g.last))
            dest = {DropKind::NewGroup, state.groupCount()};
        else if (within(scrollParent(panel), main, g.last) && x >= 0 && x <= menuWidth() + 16)
            dest = plan.hitTest(state, columns, x, y);
    }
    // 在临时展开的组内松手时直接沿用当前布局，避免先折叠再展开。
    if (g.expanded >= 0 && (dest.kind != DropKind::Insert || dest.group != size_t(g.expanded))) {
        state.groups[g.expanded].collapsed = true;
        dirty = true;
    }
    if (dest.kind != DropKind::Ignore)
        placeApp(g.key, g.app, g.source, dest);
}
} // namespace plusmenu::ui
