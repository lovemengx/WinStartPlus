#include "identity.h"
#include "mark.h"
#undef GetCurrentTime
#include <ocidl.h>
#include <xamlom.h>
#include <shlobj.h>
#undef GetObject
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/Windows.UI.Xaml.Markup.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <functional>
#include <memory>
#include <thread>
#include <cmath>
#include "settings.h"

namespace {
using namespace winrt;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Xaml::Controls;
using namespace Windows::UI::Xaml::Controls::Primitives;
using namespace Windows::UI::Xaml::Media;
using namespace Windows::UI::Xaml::Input;
using namespace Windows::UI::Xaml::Automation;
using namespace Windows::UI::Core;
using Windows::ApplicationModel::DataTransfer::DataPackageOperation;
using Inspectable = Windows::Foundation::IInspectable;
using FE = FrameworkElement;
using Point = Windows::Foundation::Point;
using namespace plusmenu;
HMODULE module;
const wchar_t* tr(const wchar_t* zh, const wchar_t* en) {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE ? zh : en;
}
FE find(const DependencyObject& obj, std::wstring_view name, int depth = 32) {
    if (!obj || !depth)
        return nullptr;
    if (auto e = obj.try_as<FE>(); e && e.Name() == name)
        return e;
    for (int i = 0; i < VisualTreeHelper::GetChildrenCount(obj); i++)
        if (auto e = find(VisualTreeHelper::GetChild(obj, i), name, depth - 1))
            return e;
    return nullptr;
}
FE parent(const DependencyObject& child) {
    return VisualTreeHelper::GetParent(child).try_as<FE>();
}
Point origin(const FE& e, const FE& relative) {
    return e.TransformToVisual(relative).TransformPoint({0, 0});
}
void removeChild(const Panel& p, const UIElement& e) {
    unsigned i = 0;
    if (p && e && p.Children().IndexOf(e, i))
        p.Children().RemoveAt(i);
}
auto clearBrush() {
    return SolidColorBrush(Windows::UI::Colors::Transparent());
}
void span(const FE& e) {
    Grid::SetColumnSpan(e, 100);
    Grid::SetRowSpan(e, 100);
}
struct Changes {
    struct Change {
        DependencyObject obj;
        DependencyProperty prop;
        Inspectable before, value;
    };
    std::vector<Change> changes;
    void put(const DependencyObject& e, const DependencyProperty& p, const Inspectable& v) {
        if (!e)
            return;
        if (std::none_of(changes.begin(), changes.end(), [&](auto& a) { return a.obj == e && a.prop == p; }))
            changes.push_back({e, p, e.ReadLocalValue(p), e.GetValue(p)});
        e.SetValue(p, v);
    }
    void w(const FE& e, double n) {
        if (e && e.Width() != n)
            put(e, FE::WidthProperty(), box_value(n));
    }
    void h(const FE& e, double n) {
        if (e && e.Height() != n)
            put(e, FE::HeightProperty(), box_value(n));
    }
    void hide(const FE& e) {
        if (e && e.Visibility() != Visibility::Collapsed)
            put(e, UIElement::VisibilityProperty(), box_value(Visibility::Collapsed));
    }
    void restore() noexcept {
        for (auto i = changes.rbegin(); i != changes.rend(); ++i)
            try {
                if (i->before == DependencyProperty::UnsetValue())
                    i->obj.ClearValue(i->prop);
                else
                    i->obj.SetValue(i->prop, i->before);
            } catch (...) {
                try {
                    i->obj.SetValue(i->prop, i->value);
                } catch (...) {
                }
            }
        changes.clear();
    }
};
struct Session : std::enable_shared_from_this<Session> {
    HWND controller = FindWindowW(controllerClass, nullptr);
    GridView list{nullptr};
    Grid frame{nullptr}, main{nullptr}, headers{nullptr}, panel{nullptr};
    FE pinned{nullptr}, enforcer{nullptr}, morePins{nullptr};
    Flyout options{nullptr};
    TextBlock iconReadout{nullptr}, tileReadout{nullptr};
    Key mergeTarget, mergeSource;
    ULONGLONG mergeTime = 0;
    std::map<Key, Inspectable> folderModels;
    std::vector<FE> containers;
    std::vector<Key> pendingPins;
    std::vector<TextBox> editors;
    Grid footer{nullptr}, animation{nullptr};
    StackPanel branding{nullptr};
    TextBox editBox{nullptr};
    int editIndex = -1, pendingEdit = -1, contentEnd = 0;
    size_t groupGap = 0;
    std::map<Key, double> offsetBase;
    std::vector<Grid> rows;
    Grid indicator{nullptr};
    Canvas overlay{nullptr};
    DispatcherTimer timer;
    event_token tick{};
    Layout state;
    fs::path path;
    Changes dimensions, cells, general, folder, compact;
    bool narrow = false;
    ElementTheme tileTheme = ElementTheme::Default;
    SolidColorBrush tileBrush{nullptr};
    std::vector<std::function<void()>> clean;
    std::vector<Key> ids;
    std::vector<int> starts;
    std::map<Key, Point> slots;
    std::map<Key, TranslateTransform> offsets;
    Canvas dragSurface{nullptr};
    FolderTransition transition;
    ULONGLONG revealAt = 0;
    struct FolderGrid {
        GridView grid;
        event_token start, stop;
    };
    std::vector<FolderGrid> folderGrids;
    void unwatchFolders() {
        for (auto& f : folderGrids) {
            f.grid.DragItemsStarting(f.start);
            f.grid.DragItemsCompleted(f.stop);
        }
        folderGrids.clear();
    }
    Changes dragVisibility;
    std::vector<std::pair<Grid, event_token>> folderDragHandlers;
    std::map<Key, TranslateTransform> dragOffsets;
    std::map<Key, Canvas> dragTiles;
    Key highlighted;
    ScaleTransform folderZoom{nullptr};
    ULONGLONG zoomStart = 0;
    Changes hintChanges;
    Border placeholder{nullptr};
    DispatcherTimer motion;
    struct Slide {
        TranslateTransform transform;
        double x, y, dx, dy;
    };
    std::vector<Slide> slides;
    ULONGLONG motionStart = 0;
    int motionGroup = -1, motionGap = -1;
    std::vector<Border> edges;
    Key drag, device, context;
    int revision = 1, phase = 0, columns = 1, dragGroup = -1, side = 0;
    bool active = false, preview = false, dirty = true, resizeChanged = false;
    double dpi = 1;
    Bounds initial{}, screen{};
    ResizeGuard resizeGuard;
    int listInset = 0;
    bool resizingSurface = false;
    POINT cursor{};
    double originalWidth = 0, originalHeight = 0;
    Key pressed;
    POINT firstPoint{};
    bool dragging = false;
    unsigned generation = 0;
    weak_ref<MenuFlyoutPresenter> lastPopup;
    FE activeFolder{nullptr};
    void report(HRESULT hr) {
        PostMessageW(controller, notifyStatus, GetCurrentProcessId(), hr);
    }
    void saveState() {
        dirty = true;
        if (!preview)
            save(state, path);
    }
    template <class F> auto handler(F action) {
        return [weak = weak_from_this(), action](auto const& sender, auto const& args) noexcept {
            if (auto self = weak.lock(); self && self->active)
                try {
                    action(*self, sender, args);
                } catch (...) {
                    self->fail(to_hresult());
                }
        };
    }
    void begin(GridView grid) {
        list = grid;
        if (!controller || !GetPropW(controller, stateProp))
            return;
        preview = GetPropW(controller, probeProp) != nullptr;
        wchar_t file[32768]{};
        GetModuleFileNameW(module, file, 32768);
        path = fs::path(file).parent_path() / (preview ? L"preview.json" : L"layout.json");
        if (!preview)
            state = load(path);
        auto root = FE(list);
        while (root && root.Name() != L"FrameRoot")
            root = parent(root);
        if (!root)
            throw hresult_error(E_NOTIMPL);
        frame = root.as<Grid>();
        main = find(frame, L"MainMenu").as<Grid>();
        animation = find(frame, L"AnimationRoot").as<Grid>();
        footer = find(main, L"NavPanePlaceholder").as<Grid>();
        enforcer = find(frame, L"MaxHeightEnforcer");
        headers = find(main, L"PinnedListHeaderGrid").as<Grid>();
        pinned = find(main, L"StartMenuPinnedList");
        panel = parent(list).as<Grid>();
        if (!pinned || !enforcer)
            throw hresult_error(E_NOTIMPL);
        timer.Interval(std::chrono::milliseconds(150));
        motion.Interval(std::chrono::milliseconds(16));
        motion.Tick(handler([](Session& s, auto, auto) { s.animate(); }));
        tick = timer.Tick([self = shared_from_this()](auto&&, auto&&) noexcept {
            try {
                self->update();
            } catch (...) {
                self->fail(to_hresult());
            }
        });
        timer.Start();
    }
    void teardown() noexcept {
        active = false;
        side = 0;
        resizeGuard = {};
        resizingSurface = false;
        try {
            stopMotion();
            clearDragSurface();
            unwatchFolders();
            if (options)
                options.Hide();
            options = nullptr;
            iconReadout = tileReadout = nullptr;
            state.previewScale = state.previewTile = 0;
            containers.clear();
            pendingPins.clear();
            folderModels.clear();
            closeEditor();
            rows.clear();
            indicator = nullptr;
            pendingEdit = -1;
            offsetBase.clear();
        } catch (...) {
        }
        for (auto& f : clean)
            try {
                f();
            } catch (...) {
            }
        clean.clear();
        try {
            removeChild(footer, branding);
            branding = nullptr;
            removeChild(panel, overlay);
            editors.clear();
            for (auto& edge : edges)
                removeChild(main, edge);
        } catch (...) {
        }
        edges.clear();
        offsets.clear();
        slots.clear();
        folder.restore();
        clearPreviews();
        cells.restore();
        compact.restore();
        narrow = false;
        dimensions.restore();
        general.restore();
        try {
            if (originalWidth > 0) {
                main.Width(originalWidth);
                frame.MaxHeight(originalHeight);
                main.UpdateLayout();
            }
        } catch (...) {
        }
        ++generation;
        dragging = false;
        pressed.clear();
        drag.clear();
        dragGroup = -1;
        activeFolder = nullptr;
        overlay = nullptr;

        ids.clear();
    }
    void end() noexcept {
        try {
            timer.Stop();
            timer.Tick(tick);
        } catch (...) {
        }
        teardown();
    }
    void fail(HRESULT hr) noexcept {
        end();
        report(hr);
    }

    void closeEditor(bool commit = false) {
        if (!editBox)
            return;
        auto entry = std::exchange(editBox, TextBox{nullptr});
        auto idx = std::exchange(editIndex, -1);
        if (commit && idx >= 0 && size_t(idx) < state.groups.size()) {
            std::wstring value(entry.Text());
            auto start = value.find_first_not_of(L" \t\r\n");
            value = start == std::wstring::npos
                        ? L""
                        : value.substr(start, value.find_last_not_of(L" \t\r\n") - start + 1);
            if (state.groups[idx].title != value) {
                state.groups[idx].title = value;
                saveState();
            }
        }
        entry.Opacity(0);
        entry.IsHitTestVisible(false);
        dirty = true;
    }
    void editor(size_t index) {
        if (index >= editors.size())
            return;
        auto box = editors[index];
        box.StartBringIntoView();
        box.Focus(FocusState::Programmatic);
        box.SelectAll();
    }
    void inlineTitle(const Grid& row, size_t index, const std::wstring& title, const TextBlock& text) {
        TextBox box;
        box.Text(title);
        box.MaxLength(48);
        box.Height(32);
        box.Opacity(0);
        box.PlaceholderText(tr(L"命名组", L"Name group"));
        AutomationProperties::SetName(box, title.empty() ? tr(L"命名组", L"Name group") : title.c_str());
        // Offset the native editor's text inset so entering edit mode keeps the same baseline.
        box.Margin({-10, 0, menuWidth() < 164 ? 0. : 72., 0});
        box.IsHitTestVisible(false);
        box.GotFocus(handler([index, text](Session& s, const Inspectable& sender, auto) {
            auto current = sender.as<TextBox>();
            if (s.editBox == current)
                return;
            if (s.editBox)
                s.closeEditor(true);
            s.editIndex = int(index);
            s.editBox = current;
            text.Opacity(0);
            current.IsHitTestVisible(true);
            current.Opacity(1);
        }));
        box.KeyDown(handler([](Session& s, auto, KeyRoutedEventArgs e) {
            auto key = e.Key();
            if (key == Windows::System::VirtualKey::Enter || key == Windows::System::VirtualKey::Escape) {
                e.Handled(true);
                s.closeEditor(key == Windows::System::VirtualKey::Enter);
            }
        }));
        box.LostFocus(handler([](Session& s, const Inspectable& sender, auto) {
            if (s.editBox && sender == s.editBox)
                s.closeEditor(true);
        }));
        row.Children().Append(box);
        editors.push_back(box);
    }
    // Resolve the same theme resources as the native XAML selection surfaces.
    Grid insertionHint() {
        using Windows::UI::Xaml::Markup::XamlReader;
        try {
            auto hint =
                XamlReader::Load(
                    LR"(<Grid xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" IsHitTestVisible="False">
                <Border Background="{ThemeResource SystemControlHighlightListAccentLowBrush}" Opacity="0.42" CornerRadius="5"/>
                <Border Background="{ThemeResource SystemControlHighlightAccentBrush}" Height="2" Margin="8,0" CornerRadius="1"/>
            </Grid>)")
                    .as<Grid>();
            if (hint.Children().GetAt(1).as<Border>().Background())
                return hint;
        } catch (...) {
        }
        using namespace Windows::UI::ViewManagement;
        UISettings colors;
        auto high = AccessibilitySettings().HighContrast();
        auto accent =
            high ? colors.UIElementColor(UIElementType::Highlight)
                 : colors.GetColorValue(main.ActualTheme() == ElementTheme::Dark ? UIColorType::AccentLight1
                                                                                 : UIColorType::AccentDark1);
        Grid hint;
        hint.IsHitTestVisible(false);
        Border line;
        line.CornerRadius({1.5, 1.5, 1.5, 1.5});
        line.Height(3);
        line.Margin({8, 0, 8, 0});
        line.Background(SolidColorBrush(accent));
        if (!high) {
            Border fill;
            fill.CornerRadius({5, 5, 5, 5});
            accent.A = 42;
            fill.Background(SolidColorBrush(accent));
            hint.Children().Append(fill);
        }
        hint.Children().Append(line);
        return hint;
    }
    void indicate(int y, int h) {
        if (!indicator)
            return;
        if (y < 0) {
            indicator.Visibility(Visibility::Collapsed);
            return;
        }
        const bool group = dragGroup >= 0;
        auto line = indicator.Children().GetAt(indicator.Children().Size() - 1).as<Border>();
        line.HorizontalAlignment(group ? HorizontalAlignment::Left : HorizontalAlignment::Stretch);
        line.Width(group ? 3. : std::numeric_limits<double>::quiet_NaN());
        line.Height(group ? 16. : 2.);
        indicator.Width(std::max(1., menuWidth() - 4));
        indicator.Height(h);
        Canvas::SetLeft(indicator, 0);
        Canvas::SetTop(indicator, y);
        indicator.Visibility(Visibility::Visible);
    }
    void previewGroup(int y) {
        if (dragGroup < 0)
            return;
        auto from = size_t(dragGroup);
        size_t gap = Layout::groupGapAt(starts, y);
        groupGap = gap;
        int h = starts[from + 1] - starts[from];
        int target = starts[gap] - (gap > from ? h : 0);
        for (size_t i = 0; i + 1 < starts.size(); ++i) {
            int delta = i == from              ? target - starts[i]
                        : i >= gap && i < from ? h
                        : i > from && i < gap  ? -h
                                               : 0;
            Canvas::SetTop(rows[i], starts[i] + delta);
            for (auto& key : state.groups[i].items) {
                auto off = offsets.find(key);
                if (off != offsets.end())
                    off->second.Y(offsetBase.at(key) + delta);
            }
        }
        indicate(target, 32);
    }
    void finishGroup(bool accept) {
        if (dragGroup < 0)
            return;
        int source = std::exchange(dragGroup, -1);
        indicate(-1, 0);
        offsetBase.clear();
        dirty = true;
        if (accept) {
            state.reorderAtGap(source, groupGap);
            saveState();
        }
    }
    void footerVersion() {
        branding = StackPanel();
        branding.Orientation(Orientation::Horizontal);
        branding.HorizontalAlignment(HorizontalAlignment::Center);
        branding.VerticalAlignment(VerticalAlignment::Center);
        branding.IsHitTestVisible(false);
        span(branding);
        auto mark = Windows::UI::Xaml::Markup::XamlReader::Load(winStartPlusMark).as<FE>();
        mark.Width(18);
        mark.Height(18);
        mark.Margin({0, 0, 6, 0});
        mark.VerticalAlignment(VerticalAlignment::Center);
        branding.Children().Append(mark);
        TextBlock label;
        label.Text(brand);
        label.FontSize(12);
        label.Opacity(0.68);
        label.Name(L"WinStartPlusVersion");
        label.IsHitTestVisible(false);
        label.HorizontalAlignment(HorizontalAlignment::Center);
        label.VerticalAlignment(VerticalAlignment::Center);
        branding.Children().Append(label);
        footer.Children().Append(branding);
        // Start can restore header visibility when reopening or changing the panel width.
        // Keep its native title and hit area suppressed until teardown restores the template.
        general.put(headers, UIElement::OpacityProperty(), box_value(0.));
        general.put(headers, UIElement::IsHitTestVisibleProperty(), box_value(false));
        general.hide(headers);
        general.hide(find(headers, L"PinnedListHeaderText"));
    }

    void heading(size_t index, int y) {
        const auto& group = state.groups.at(index);
        auto title = group.title;
        bool empty = title.empty();
        if (empty)
            title = tr(L"命名组", L"Name group");
        Grid row;
        row.Height(Layout::headingHeight);
        // The selection rectangle begins at the cell origin, independently of icon size.
        row.Width(menuWidth() < 164 ? menuWidth() : menuWidth() - 24);
        row.Background(clearBrush());
        Canvas::SetLeft(row, 0);
        Canvas::SetTop(row, y);
        TextBlock b;
        b.Text(title);
        b.FontSize(13);
        b.TextTrimming(TextTrimming::CharacterEllipsis);
        b.Margin({0, 0, menuWidth() < 164 ? 0. : 72., 0});
        b.HorizontalAlignment(HorizontalAlignment::Left);
        b.VerticalAlignment(VerticalAlignment::Center);
        b.IsHitTestVisible(false);
        if (empty)
            b.Opacity(0);
        row.Children().Append(b);
        MenuFlyout contextMenu;
        auto addCommand = [&](const wchar_t* name, auto fn) {
            MenuFlyoutItem cmd;
            cmd.Text(name);
            cmd.Click(handler(fn));
            contextMenu.Items().Append(cmd);
        };
        addCommand(tr(L"重命名", L"Rename"), [index](Session& s, auto, auto) { s.pendingEdit = int(index); });
        auto collapse = [index](Session& s, auto, auto) {
            auto& g = s.state.groups.at(index);
            g.collapsed = !g.collapsed;
            s.saveState();
        };

        addCommand(group.collapsed ? tr(L"展开", L"Expand") : tr(L"折叠", L"Collapse"), collapse);
        {
            auto deleteGroup = [index](Session& s, auto, auto) {
                if (s.dragGroup >= 0 || index >= s.state.groupCount())
                    return;
                s.closeEditor(true);
                s.pendingEdit = -1;
                s.state.remove(index);
                s.saveState();
            };
            auto deleteLabel = tr(L"删除分组", L"Delete group");
            addCommand(deleteLabel, deleteGroup);
            Button erase;
            erase.Width(menuWidth() < 72 ? 26 : 32);
            erase.Height(32);
            erase.Margin({0, 0, menuWidth() < 72 ? 32. : 36., 0});
            erase.HorizontalAlignment(HorizontalAlignment::Right);
            erase.Padding({0, 0, 0, 0});
            erase.BorderThickness({0, 0, 0, 0});
            erase.Background(clearBrush());
            FontIcon trash;
            trash.Glyph(L"\uE74D");
            trash.FontSize(15);
            erase.Content(trash);
            AutomationProperties::SetName(erase, deleteLabel);
            AutomationProperties::SetAutomationId(erase, L"WinStartPlus.DeleteGroup");
            ToolTipService::SetToolTip(erase, box_value(hstring(deleteLabel)));
            erase.Click(handler(deleteGroup));
            erase.Opacity(0);
            erase.IsHitTestVisible(false);
            row.Children().Append(erase);
            Border grip;
            grip.Width(34);
            grip.Height(32);
            grip.HorizontalAlignment(HorizontalAlignment::Right);
            grip.Background(clearBrush());
            TextBlock icon;
            icon.Text(L"＝");
            icon.FontSize(20);
            icon.VerticalAlignment(VerticalAlignment::Center);
            icon.HorizontalAlignment(HorizontalAlignment::Center);
            grip.Child(icon);
            grip.Opacity(0);
            AutomationProperties::SetAutomationId(grip, L"WinStartPlus.MoveGroup");
            AutomationProperties::SetName(grip, tr(L"拖动整组", L"Move group"));
            row.Children().Append(grip);
            auto show = [erase, grip, b, empty, index](Session& s, auto, auto) {
                if (s.dragGroup < 0 && s.editIndex < 0) {
                    erase.Opacity(1);
                    erase.IsHitTestVisible(true);
                }
                grip.Opacity(1);
                if (s.menuWidth() < 164)
                    b.Opacity(0);
                else if (empty && s.editIndex != int(index))
                    b.Opacity(.74);
            };
            auto hide = [erase, grip, b, empty](Session& s, auto, auto) {
                erase.Opacity(0);
                erase.IsHitTestVisible(false);
                if (s.dragGroup < 0)
                    grip.Opacity(0);
                b.Opacity(empty ? 0. : 1.);
            };
            row.PointerEntered(handler(show));
            row.PointerExited(handler(hide));
            row.GotFocus(handler(show));
            row.LostFocus(handler(hide));
            grip.PointerPressed(
                handler([index](Session& s, const Inspectable& sender, PointerRoutedEventArgs e) {
                    if (!e.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed())
                        return;
                    if (!sender.as<Border>().CapturePointer(e.Pointer()))
                        return;
                    s.dragGroup = int(index);
                    s.groupGap = index;
                    s.offsetBase.clear();
                    for (auto& [key, delta] : s.offsets)
                        s.offsetBase[key] = delta.Y();
                    e.Handled(true);
                }));
            grip.PointerMoved(handler([](Session& s, auto, PointerRoutedEventArgs e) {
                if (s.dragGroup < 0)
                    return;
                s.previewGroup(int(e.GetCurrentPoint(s.overlay).Position().Y));
                e.Handled(true);
            }));
            grip.PointerReleased(handler([](Session& s, const Inspectable& sender, PointerRoutedEventArgs e) {
                if (s.dragGroup < 0)
                    return;
                auto p = e.GetCurrentPoint(s.overlay).Position();
                auto windowPoint = e.GetCurrentPoint(s.main).Position();
                s.previewGroup(int(p.Y));
                s.finishGroup(windowPoint.X >= 0 && windowPoint.X < s.main.ActualWidth() &&
                              windowPoint.Y >= 0 && windowPoint.Y < s.main.ActualHeight());
                sender.as<Border>().ReleasePointerCaptures();
                e.Handled(true);
            }));
            grip.PointerCaptureLost(handler([](Session& s, auto, auto) { s.finishGroup(false); }));
        }
        inlineTitle(row, index, empty ? L"" : title, b);
        row.Tapped(handler([index](Session& s, auto, TappedRoutedEventArgs e) {
            if (s.editIndex != int(index) && e.OriginalSource() == s.editors.at(index).Parent()) {
                e.Handled(true);
                s.editor(index);
            }
        }));
        row.ContextRequested(
            handler([contextMenu, b](Session& s, const Inspectable& sender, ContextRequestedEventArgs e) {
                auto anchor = sender.as<Grid>();
                e.Handled(true);
                s.context.clear();
                Windows::Foundation::Point pos{};
                if (e.TryGetPosition(anchor, pos)) {
                    if (!s.editBox && pos.X > std::max(80., b.ActualWidth() + 12.) &&
                        pos.X < anchor.ActualWidth() - 72) {
                        s.showOptions(e);
                        return;
                    }
                    contextMenu.ShowAt(anchor, pos);
                } else
                    contextMenu.ShowAt(anchor);
            }));
        rows.push_back(row);
        overlay.Children().Append(row);
    }
    void stopMotion(bool restore = true) {
        if (motionGroup < 0)
            return;
        motion.Stop();
        if (restore) {
            for (auto& a : slides) {
                a.transform.X(a.x);
                a.transform.Y(a.y);
            }
        }
        slides.clear();
        placeholder.Visibility(Visibility::Collapsed);
        motionGroup = motionGap = -1;
    }
    void animate() {
        if (motionGroup < 0)
            return;
        double t = std::min(1., double(GetTickCount64() - motionStart) / 160.);
        double f = 1. - (1. - t) * (1. - t) * (1. - t);
        for (auto& a : slides) {
            a.transform.X(a.x + f * a.dx);
            a.transform.Y(a.y + f * a.dy);
        }
        placeholder.Opacity(.25 + .75 * f);
        if (t >= 1.)
            motion.Stop();
    }
    void previewMove(size_t group, size_t gap) {
        if (drag.empty() || group >= state.groups.size() ||
            (motionGroup == int(group) && motionGap == int(gap)))
            return;
        highlightTarget({});
        stopMotion();
        auto projected = state;
        projected.move(drag, group, gap);
        const auto& dst = projected.groups[group];
        auto target = std::find(dst.items.begin(), dst.items.end(), drag);
        if (target == dst.items.end())
            return;
        motionGroup = int(group);
        motionGap = int(gap);
        // Keep other groups and all hit targets anchored until drop.
        placeholder.Width(state.tile());
        placeholder.Height(state.tile());
        {
            size_t i = group;
            auto& g = projected.groups[i];
            int top = starts[i] + Layout::headerHeight(g);
            int bottom = i + 1 < starts.size() ? starts[i + 1] : contentEnd;
            bool overflow = state.groupHeight(g, columns) > bottom - starts[i];
            for (size_t j = 0; j < g.items.size(); ++j) {
                const auto& key = g.items[j];
                double x = int(j % columns) * state.pitch(), y = top + int(j / columns) * state.row();
                if (key == drag) {
                    if (y + state.tile() > bottom) {
                        // Show an insertion line instead of painting over the next heading.
                        placeholder.Height(4);
                        y = bottom - 4;
                    } else if (overflow)
                        placeholder.Width(4);
                    Canvas::SetLeft(placeholder, x);
                    Canvas::SetTop(placeholder, y);
                } else if (!overflow && dragOffsets.contains(key) && slots.contains(key)) {
                    auto delta = dragOffsets.at(key);
                    auto old = slots.at(key);
                    if (x != old.X || y != old.Y)
                        slides.push_back({delta, delta.X(), delta.Y(), x - old.X, y - old.Y});
                }
            }
        }
        placeholder.Visibility(Visibility::Visible);
        motionStart = GetTickCount64();
        if (Windows::UI::ViewManagement::UISettings().AnimationsEnabled())
            motion.Start();
        else
            motionStart -= 160;
        animate();
    }
    void sizeReadouts() {
        if (!iconReadout || !tileReadout)
            return;
        auto wanted = state.previewScale ? state.previewScale : state.scale;
        auto value = std::to_wstring(state.iconSize()) + L" px";
        if (wanted > state.iconSize())
            value += tr(L"（已限制）", L" (limited)");
        iconReadout.Text(value);
        tileReadout.Text(std::to_wstring(state.tile()) + L" px");
    }
    void commitSizes() {
        if (!state.previewScale && !state.previewTile)
            return;
        if (state.previewScale)
            state.scale = std::exchange(state.previewScale, 0);
        if (state.previewTile)
            state.tileSize = std::exchange(state.previewTile, 0);
        timer.Interval(std::chrono::milliseconds(150));
        saveState();
    }
    void showOptions(ContextRequestedEventArgs e) {
        Point pos{};
        if (!e.TryGetPosition(panel, pos))
            return;
        e.Handled(true);
        context.clear();
        if (options)
            options.Hide();
        options = Flyout();
        StackPanel body;
        body.Width(244);
        for (bool icon : {true, false}) {
            auto name = icon ? tr(L"图标大小", L"Icon size") : tr(L"磁贴大小", L"Tile size");
            Grid heading;
            TextBlock title, value;
            title.Text(name);
            value.HorizontalAlignment(HorizontalAlignment::Right);
            if (icon)
                iconReadout = value;
            else
                tileReadout = value;
            heading.Children().Append(title);
            heading.Children().Append(value);
            body.Children().Append(heading);
            Slider bar;
            bar.Minimum(icon ? Layout::minIcon : Layout::minTile);
            bar.Maximum(icon ? Layout::maxIcon : Layout::maxTile);
            bar.StepFrequency(1);
            bar.SmallChange(1);
            bar.LargeChange(8);
            bar.Value(icon ? state.scale : state.tileSize);
            bar.Margin({0, 0, 0, 6});
            AutomationProperties::SetName(bar, name);
            bar.ValueChanged(handler([icon](Session& s, auto, RangeBaseValueChangedEventArgs args) {
                (icon ? s.state.previewScale : s.state.previewTile) = int(std::round(args.NewValue()));
                s.sizeReadouts();
                s.dirty = true;
                s.timer.Interval(std::chrono::milliseconds(48));
            }));
            body.Children().Append(bar);
        }
        sizeReadouts();
        CheckBox labels;
        labels.Content(box_value(hstring(tr(L"显示图标文字", L"Show icon labels"))));
        labels.IsChecked(state.showLabels);
        labels.Click(handler([](Session& s, auto, auto) {
            s.state.showLabels = !s.state.showLabels;
            s.sizeReadouts();
            s.saveState();
        }));
        body.Children().Append(labels);
        Button settings;
        settings.HorizontalAlignment(HorizontalAlignment::Stretch);
        settings.Margin({0, 6, 0, 0});
        settings.Content(box_value(hstring(tr(L"“开始”菜单设置", L"Start settings"))));
        settings.Click(handler([](Session& s, auto, auto) {
            s.options.Hide();
            Windows::System::Launcher::LaunchUriAsync(
                Windows::Foundation::Uri(L"ms-settings:personalization-start"));
        }));
        body.Children().Append(settings);
        options.Content(body);
        options.Closed(handler([](Session& s, auto, auto) { s.commitSizes(); }));
        FlyoutShowOptions at;
        at.Position(pos);
        options.ShowAt(panel, at);
    }
    void blankMenu(const Border& zone) {
        zone.ContextRequested(
            handler([](Session& s, auto, ContextRequestedEventArgs e) { s.showOptions(e); }));
        zone.Name(L"WinStartPlusBlank");
        zone.IsHitTestVisible(true);
    }
    void newGroupZone(int x, int y, int width, int height, size_t gap, bool blank = false) {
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
    void newGroup(Key key, size_t gap) {
        pressed.clear();
        drag.clear();
        dragging = false;
        toggleZones(false);
        if (state.split(key, gap))
            saveState();
    }
    void dropZone(int x, int y, int w, int h, size_t g, size_t gap, bool blank = false) {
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
            if (!s.drag.empty() || s.dragGroup >= 0) {
                s.previewMove(g, gap);
                e.AcceptedOperation(DataPackageOperation::Move);
                e.Handled(true);
            }
        }));
        zone.DragLeave(handler([](Session& s, auto, auto) { s.stopMotion(); }));
        zone.Drop(handler([g, gap](Session& s, auto, DragEventArgs e) {
            s.stopMotion(false);
            if (s.dragGroup >= 0)
                s.state.moveGroup(s.dragGroup, g);
            else if (!s.drag.empty())
                s.state.move(s.drag, g, gap);
            else
                return;
            e.AcceptedOperation(DataPackageOperation::Move);
            e.Handled(true);
            s.dragGroup = -1;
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
    void settleFolder() {
        if (!dragSurface || transition.released)
            return;
        transition.finish(GetTickCount64());
        timer.Interval(std::chrono::milliseconds(16));
        stopMotion();
        highlightTarget({});
        indicate(-1, 0);
        // Newly realized GridViewItems do not inherit the old cells' opacity.
        // Hide their common parent, leaving the sibling Canvas and modal intact.
        dragVisibility.put(list, UIElement::OpacityProperty(), box_value(0.));
    }
    void clearDragSurface() {
        if (transition.released || transition.fromFolder || revealAt) {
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
    void beginDragSurface(bool snapshot = false) {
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
            if (key == drag || !slots.contains(key))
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
                auto grid = makePreview();
                syncPreview(logos, grid);
                tile.Children().Append(grid);
            } else if (auto img = find(cell, L"Logo").try_as<Image>())
                copyImage(img, x, y, n);
            if (state.showLabels)
                if (auto labelText = find(cell, L"DisplayName").try_as<TextBlock>()) {
                    TextBlock caption;
                    caption.Text(labelText.Text());
                    caption.FontSize(labelText.FontSize());
                    caption.Foreground(labelText.Foreground());
                    caption.TextAlignment(TextAlignment::Center);
                    caption.Width(extent - 12);
                    caption.TextTrimming(TextTrimming::CharacterEllipsis);
                    Canvas::SetLeft(caption, 6);
                    Canvas::SetTop(caption, extent - 20);
                    tile.Children().Append(caption);
                }
            Canvas::SetLeft(tile, slots.at(key).X);
            Canvas::SetTop(tile, slots.at(key).Y);
            TranslateTransform offset;
            tile.RenderTransform(offset);
            dragOffsets.emplace(key, offset);
            dragTiles.emplace(key, tile);
            dragSurface.Children().Append(tile);
            if (snapshot)
                continue;
            if (Layout::isFolder(key)) {
                if (auto wrapper = find(cell, L"DroppedFlickerWorkaroundWrapper"))
                    dragVisibility.put(wrapper, Panel::BackgroundProperty(), clearBrush());
                // Keep the native folder visible to Windows. Only replace its artwork.
                auto host = find(cell, L"LogosContainer");
                for (auto& view : previews) {
                    if (view.host != host)
                        continue;
                    dragVisibility.hide(view.grid);
                    if (auto caption = find(cell, L"DisplayName"))
                        dragVisibility.put(caption, UIElement::OpacityProperty(), box_value(0.));
                    dragVisibility.put(view.host, UIElement::AllowDropProperty(), box_value(true));
                    auto token = view.host.DragOver(handler([](Session& s, auto, DragEventArgs e) {
                        // Leave Drop unhandled so the system commits the folder membership.
                        if (!s.drag.empty() && !Layout::isFolder(s.drag))
                            e.AcceptedOperation(DataPackageOperation::Move);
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
    void toggleZones(bool on) {
        if (!on) {
            stopMotion();
            if (!transition.released)
                clearDragSurface();
            indicate(-1, 0);
        } else
            beginDragSurface();
        if (overlay)
            for (auto e : overlay.Children())
                if (auto z = e.try_as<Border>(); z && z.Name() != L"WinStartPlusBlank" && z != placeholder)
                    z.IsHitTestVisible(on);
    }
    void installDrag() {
        DragEventHandler observe = handler([](Session& s, auto, DragEventArgs e) {
            if (s.drag.empty())
                return;
            auto p = e.GetPosition(s.list);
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
            auto point = e.GetCurrentPoint(s.list);
            auto pos = point.Position();
            for (auto& [key, p] : s.slots) {
                if (pos.X < p.X || pos.Y < p.Y || pos.X >= p.X + s.state.pitch() ||
                    pos.Y >= p.Y + s.state.row())
                    continue;
                s.context = key;
                if (point.Properties().IsLeftButtonPressed()) {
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
            if (e.Items().Size()) {
                if (s.transition.released || s.revealAt)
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
            if (!s.transition.released)
                s.timer.Interval(std::chrono::milliseconds(150));
            s.drag.clear();
            s.toggleZones(false);
        }));
        clean.push_back([=, grid = list] {
            grid.DragItemsStarting(start);
            grid.DragItemsCompleted(stop);
        });
    }
    void followDrag() {
        // The native drag manager can lay out the flat grid again while hovering.
        // Compensate using the original UI containers, not shifting native indices.
        if (motionGroup < 0 && list.Items().Size() == ids.size() && containers.size() == ids.size())
            position();
        rememberMerge(drag);
        if (motionGroup >= 0 || GetTickCount64() - mergeTime > 120)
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
    void highlightTarget(const Key& key) {
        if (highlighted == key)
            return;
        folderZoom = nullptr;
        hintChanges.restore();
        highlighted.clear();
        if (!dragTiles.contains(key) || Layout::isFolder(drag))
            return;
        highlighted = key;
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
    void rememberMerge(const Key& key) {
        POINT mouse{};
        if (!GetCursorPos(&mouse))
            return;
        auto o = origin(list, nullptr);
        double x = (mouse.x - screen.left) / dpi - o.X, y = (mouse.y - screen.top) / dpi - o.Y;
        observeCenter(key, x, y);
    }
    void observeCenter(const Key& key, double x, double y) {
        for (auto& [other, slot] : slots) {
            if (key != other && x >= slot.X + state.pitch() / 4 && x < slot.X + state.pitch() * 3 / 4 &&
                y >= slot.Y && y < slot.Y + state.tile()) {
                if (Layout::isFolder(other) && !Layout::isFolder(key))
                    stopMotion();
                mergeTarget = other;
                mergeSource = key;
                mergeTime = GetTickCount64();
                if (dragSurface && motionGroup < 0)
                    highlightTarget(other);
                return;
            }
        }
    }
    void trackDrop() {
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
        auto o = origin(list, nullptr);
        int x = int((mouse.x - screen.left) / dpi - o.X), y = int((mouse.y - screen.top) / dpi - o.Y);
        if (x < 0 || x >= menuWidth() + 24 || y < 0 || starts.empty() ||
            y >= std::max(list.ActualHeight(), main.ActualHeight() - 152.))
            return;
        if (y >= contentEnd) {
            newGroup(key, state.groupCount());
            return;
        }
        for (size_t i = 0; i < starts.size(); ++i) {
            auto [begin, end] = state.creationBand(i, starts[i]);
            if (y >= begin && y < end) {
                newGroup(key, i);
                return;
            }
        }
        if (y < starts.front())
            return;
        size_t idx = std::upper_bound(starts.begin(), starts.end(), y) - starts.begin() - 1;
        int top = y - starts.at(idx);
        auto& g = state.groups.at(idx);
        top -= Layout::headerHeight(g);
        if (top < 0)
            state.move(key, idx, g.items.size());
        else {
            int gap = state.rowGap(x, top / state.row(), columns, int(g.items.size()));
            if (gap < 0) {
                rememberMerge(key);
                return;
            }
            state.move(key, idx, gap);
        }
        saveState();
    }
    void locate() {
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
        dpi = std::max(0.5, frame.XamlRoot().RasterizationScale());
        screen = {work.left, work.top, int((work.right - work.left) / dpi),
                  int((work.bottom - work.top) / dpi)};
        if (device != info.szDevice) {
            device = info.szDevice;
            dirty = true;
        }
    }
    Bounds visible() {
        auto p = origin(main, nullptr);
        return {int(std::round(p.X)), int(std::round(p.Y)), int(main.ActualWidth()),
                int(main.ActualHeight())};
    }
    void compactChrome(int width) {
        if (narrow == (width < 380))
            return;
        narrow = width < 380;
        compact.restore();
        if (!narrow)
            return;
        compact.hide(branding);
        compact.hide(find(footer, L"UserTileNameText"));
        compact.put(footer, FE::MarginProperty(), box_value(Thickness{5, 0, 5, 0}));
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
    void resize(Bounds b) {
        b = fitPanel(b, screen, state.tile());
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
        dimensions.put(frame, FE::MarginProperty(),
                       box_value(Thickness{b.left - 12., -12., -12., bottom - 12.}));
        state.screens[device] = b;
        dirty = true;
    }
    // Reflow only the presentation layer while Windows recycles the grid.
    // Keep the original containers, group membership and drop zones untouched.
    void resizeTiles(int width) {
        if (!resizingSurface || rows.size() != state.groups.size())
            return;
        const int available = std::max(1, width - listInset);
        const int cols = state.columnsForList(available);
        int y = 4;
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
            y += state.groupHeight(group, cols);
        }
        if (cols != columns) {
            columns = cols;
            for (auto e : {FE(list), pinned, list.ItemsPanelRoot().try_as<FE>()}) {
                cells.put(e, FE::MinHeightProperty(), box_value(double(y)));
                cells.put(e, FE::MaxHeightProperty(), box_value(double(y)));
            }
        }
    }
    void dragEdge() {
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
        resizeTiles(b.width);
        resizeChanged = true;
    }
    void addEdge(int mask) {
        Border edge;
        span(edge);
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
            s.pendingPins.clear();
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
        edge.PointerReleased(release);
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

    void menuCommands() {
        if (context.empty())
            return;
        for (auto const& popup : VisualTreeHelper::GetOpenPopupsForXamlRoot(list.XamlRoot())) {
            auto presenter = popup.Child().try_as<MenuFlyoutPresenter>();
            if (!presenter || presenter == lastPopup.get())
                continue;
            auto source = presenter.ItemsSource()
                              .try_as<Windows::Foundation::Collections::IVector<MenuFlyoutItemBase>>();
            if (!source)
                continue;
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
    static fire_and_forget sharpen(std::weak_ptr<Session> weak, weak_ref<Image> dest, Key key, unsigned token,
                                   int pixels) {
        try {
            if (key.size() < 8 || !key.starts_with(L"tile-") || key[6] != L'~')
                co_return;
            auto id = key.substr(7);
            auto path = (id.size() > 2 && id[1] == L':') ? id : L"shell:AppsFolder\\" + id;
            apartment_context ui;
            co_await resume_background();
            com_ptr<IShellItemImageFactory> factory;
            check_hresult(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.put())));
            HBITMAP raw = nullptr;
            if (FAILED(factory->GetImage({pixels, pixels}, SIIGBF_ICONONLY, &raw)) || !raw)
                co_return;
            std::unique_ptr<std::remove_pointer_t<HBITMAP>, decltype(&DeleteObject)> bitmap(raw,
                                                                                            DeleteObject);
            BITMAP bm{};
            if (!GetObjectW(raw, sizeof(bm), &bm) || bm.bmWidth < pixels || bm.bmHeight != bm.bmWidth ||
                bm.bmWidth > 512)
                co_return;
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = bm.bmWidth;
            info.bmiHeader.biHeight = -bm.bmHeight;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            std::vector<DWORD> data(size_t(bm.bmWidth) * bm.bmHeight);
            HDC dc = CreateCompatibleDC(nullptr);
            auto lines = GetDIBits(dc, raw, 0, bm.bmHeight, data.data(), &info, DIB_RGB_COLORS);
            DeleteDC(dc);
            if (lines != bm.bmHeight ||
                !std::any_of(data.begin(), data.end(), [](DWORD v) { return v >> 24; }))
                co_return;
            co_await ui;
            auto s = weak.lock();
            auto image = dest.get();
            if (!s || !s->active || s->generation != token || !image)
                co_return;
            Imaging::WriteableBitmap result(bm.bmWidth, bm.bmHeight);
            auto buf = result.PixelBuffer();
            if (buf.Capacity() < data.size() * 4)
                co_return;
            memcpy(buf.data(), data.data(), data.size() * 4);
            result.Invalidate();
            s->cells.put(image, Image::SourceProperty(), result);
        } catch (...) {
        }
    }
    void sizeItem(const FE& item, Changes& c) {
        if (auto text = find(item, L"DisplayName").try_as<TextBlock>()) {
            c.put(text, FE::MaxWidthProperty(), box_value(double(state.pitch() - 6)));
            c.put(text, TextBlock::TextTrimmingProperty(), box_value(TextTrimming::CharacterEllipsis));
        }
        auto icon = find(item, L"LogoContainer");
        auto img = find(item, L"Logo");
        if (icon) {
            c.w(icon, state.iconSize());
            c.h(icon, state.iconSize());
        }
        if (img) {
            c.w(img, state.iconSize());
            c.h(img, state.iconSize());
        }
        if (auto wrapper = find(item, L"DroppedFlickerWorkaroundWrapper")) {
            c.w(wrapper, state.pitch());
            c.h(wrapper, state.row());
        }
    }
    struct FolderPreview {
        Grid host;
        FE items;
        Canvas grid;
    };
    std::vector<FolderPreview> previews;
    void clearPreviews() noexcept {
        for (auto& view : previews)
            try {
                removeChild(view.host, view.grid);
            } catch (...) {
            }
        previews.clear();
    }
    Canvas makePreview() {
        Canvas grid;
        grid.IsHitTestVisible(false);
        grid.Width(state.tile());
        grid.Height(state.tile());
        span(grid);
        for (int i = 0; i < Layout::folderCapacity; ++i) {
            auto b = state.folderSlot(i);
            Image image;
            image.Width(b.width);
            image.Height(b.height);
            Canvas::SetLeft(image, b.left);
            Canvas::SetTop(image, b.top);
            grid.Children().Append(image);
        }
        return grid;
    }
    void syncPreview(const FE& items, const Canvas& grid) {
        auto control = items.try_as<ItemsControl>();
        if (!control)
            return;
        // The visual tree can include recycled presenters after a drag-out.
        // Only use realized containers belonging to the current item collection.
        auto sourceOf = [](auto&& self, const DependencyObject& node) -> ImageSource {
            if (auto image = node.try_as<Image>())
                return image.Source();
            int count = VisualTreeHelper::GetChildrenCount(node);
            for (int j = 0; j < count; ++j)
                if (auto source = self(self, VisualTreeHelper::GetChild(node, j)))
                    return source;
            return nullptr;
        };
        auto members = control.Items();
        for (unsigned i = 0; i < Layout::folderCapacity; ++i) {
            ImageSource source{nullptr};
            if (i < members.Size()) {
                auto container = control.ContainerFromIndex(i);
                if (container && control.ItemFromContainer(container) == members.GetAt(i))
                    source = sourceOf(sourceOf, container);
            }
            auto image = grid.Children().GetAt(i).as<Image>();
            if (image.Source() != source)
                image.Source(source);
        }
    }
    void styleTile(const FE& item) {
        const double extent = state.tile();
        sizeItem(item, cells);
        auto square = [&](const FE& node) {
            if (!node)
                return;
            cells.w(node, extent);
            cells.h(node, extent);
            cells.put(node, FE::MinWidthProperty(), box_value(0.));
            cells.put(node, FE::MinHeightProperty(), box_value(0.));
        };
        square(item);
        auto wrapper = find(item, L"DroppedFlickerWorkaroundWrapper");
        if (wrapper) {
            square(wrapper);
            cells.put(wrapper, Panel::BackgroundProperty(), tileBrush);
        }
        for (auto name : {L"ContentBorder", L"BackgroundBorder", L"HighContrastBorder"})
            if (auto border = find(item, name).try_as<Border>())
                cells.put(border, Border::CornerRadiusProperty(), box_value(CornerRadius{}));
        auto root = find(item, L"Root");
        if (!root)
            return;
        // Remove the original two-line launcher template's padding at every content level.
        for (auto node = root; node && node != wrapper && node != item; node = parent(node)) {
            square(node);
            cells.put(node, FE::MarginProperty(), box_value(Thickness{}));
            if (auto grid = node.try_as<Grid>())
                cells.put(grid, Grid::PaddingProperty(), box_value(Thickness{}));
            if (auto control = node.try_as<Control>())
                cells.put(control, Control::PaddingProperty(), box_value(Thickness{}));
        }
        auto place = [&](const FE& node, VerticalAlignment vertical, Thickness inset) {
            if (!node)
                return;
            cells.put(node, Grid::RowProperty(), box_value(0));
            cells.put(node, Grid::RowSpanProperty(), box_value(100));
            cells.put(node, FE::MarginProperty(), box_value(inset));
            cells.put(node, FE::VerticalAlignmentProperty(), box_value(vertical));
        };
        place(find(root, L"LogoContainer"), VerticalAlignment::Center, {});
        if (auto hint = find(root, L"FolderHintPlate")) {
            double n = state.iconSize();
            place(hint, VerticalAlignment::Top, {0, double(state.iconTop()), 0, 0});
            cells.put(hint, FE::MaxWidthProperty(), box_value(n));
            cells.put(hint, FE::MaxHeightProperty(), box_value(n));
            cells.w(hint, n);
            cells.h(hint, n);
        }
        auto logos = find(root, L"LogosContainer").try_as<Grid>();
        if (logos) {
            place(logos, VerticalAlignment::Center, {});
            square(logos);
            cells.put(logos, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Center));
            if (auto items = find(logos, L"LogosItemsControl")) {
                // Keep the native folder drop surface arranged and hit-testable.
                cells.put(logos, Panel::BackgroundProperty(), clearBrush());
                if (auto plate = find(logos, L"FolderPlate")) {
                    cells.put(plate, UIElement::OpacityProperty(), box_value(0.));
                    cells.put(plate, UIElement::IsHitTestVisibleProperty(), box_value(true));
                }
                // Realize the third row without letting miniatures catch the drag.
                cells.put(items, UIElement::OpacityProperty(), box_value(0.));
                cells.put(items, UIElement::IsHitTestVisibleProperty(), box_value(false));
                cells.w(items, 60);
                cells.h(items, 60);
                auto grid = makePreview();
                previews.push_back({logos, items, grid});
                logos.Children().Append(grid);
            }
        }
        auto caption = find(root, L"DisplayNameAndDownloadIconContainer");
        if (caption) {
            place(caption, VerticalAlignment::Bottom, {6, 0, 6, 4});
            if (!state.showLabels)
                cells.hide(caption);
            cells.put(caption, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Left));
            cells.w(caption, extent - 12);
        }
        if (auto text = find(root, L"DisplayName").try_as<TextBlock>()) {
            cells.put(text, FE::MarginProperty(), box_value(Thickness{}));
            if (logos) {
                place(text, VerticalAlignment::Bottom, {6, 0, 6, 4});
                if (!state.showLabels)
                    cells.hide(text);
            }
            cells.put(text, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Stretch));
            cells.put(text, FE::MaxWidthProperty(), box_value(extent - 12));
            cells.put(text, TextBlock::TextAlignmentProperty(), box_value(TextAlignment::Center));
            cells.put(text, TextBlock::TextWrappingProperty(), box_value(TextWrapping::NoWrap));
            cells.put(text, TextBlock::MaxLinesProperty(), box_value(1));
            cells.put(text, TextBlock::FontSizeProperty(), box_value(11.5));
        }
    }
    void layout() {
        const bool afterResize = resizingSurface;
        resizingSurface = false;
        const bool afterDrop = transition.released != 0;
        stopMotion();
        clearDragSurface();
        ++generation;
        clearPreviews();
        cells.restore();
        offsets.clear();
        slots.clear();
        starts.clear();
        closeEditor(true);
        rows.clear();
        editors.clear();
        overlay.Children().Clear();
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
        int y = 4;
        constexpr int x = 0; // Overlay and native list share the same grid column.
        for (size_t idx = 0; idx < state.groups.size(); ++idx) {
            auto& g = state.groups[idx];
            int header = Layout::headerHeight(g);
            starts.push_back(y);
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
                line.VerticalAlignment(VerticalAlignment::Center);
                line.Background(SolidColorBrush(tileTheme == ElementTheme::Dark
                                                    ? Windows::UI::Colors::White()
                                                    : Windows::UI::Colors::Black()));
                line.Opacity(.24);
                divider.Children().Append(line);
                Canvas::SetTop(divider, y);
                overlay.Children().Append(divider);
            } else {
                heading(idx, y);
            }
            auto [bandTop, bandEnd] = state.creationBand(idx, y);
            if (bandEnd < y + header)
                dropZone(x, y, width, header, idx, g.items.size());
            newGroupZone(x, bandTop, width, bandEnd - bandTop, idx);
            y += state.groupHeight(g, columns);
            if (g.collapsed)
                continue;
            for (size_t j = 0; j < g.items.size(); ++j) {
                auto rect = state.tileSlot(starts.back(), int(j), columns, header);
                int a = rect.left, b = rect.top;
                slots[g.items[j]] = {float(a), float(b)};
                dropZone(x + a, b, pitch / 4, row, idx, j);
                dropZone(x + a + pitch * 3 / 4, b, pitch / 4, row, idx, j + 1);
            }
            int count = int(g.items.size());
            for (int first = 0; first < count; first += columns) {
                int end = std::min(first + columns, count);
                int left = (end - first) * pitch;
                dropZone(left, starts.back() + header + first / columns * row, width + 24 - left, row, idx,
                         end, true);
            }
        }
        contentEnd = y;
        int tail = std::max(40, int(main.ActualHeight()) - 152 - y);
        newGroupZone(x, y, width + 24, tail, state.groupCount(), true);
        placeholder = Border();
        placeholder.Width(state.tile());
        placeholder.Height(state.tile());
        placeholder.IsHitTestVisible(false);
        auto accent = Windows::UI::ViewManagement::UISettings().GetColorValue(
            Windows::UI::ViewManagement::UIColorType::Accent);
        placeholder.BorderBrush(SolidColorBrush(accent));
        placeholder.BorderThickness({2, 2, 2, 2});
        accent.A = 42;
        placeholder.Background(SolidColorBrush(accent));
        placeholder.Visibility(Visibility::Collapsed);
        overlay.Children().Append(placeholder);
        indicator = insertionHint();
        indicator.Visibility(Visibility::Collapsed);
        overlay.Children().Append(indicator);
        // The Canvas drop zone may extend into empty space without increasing scroll extent.
        int height = std::max(1, contentEnd);
        for (auto e : {FE(list), pinned, FE(wrap)}) {
            cells.put(e, FE::MinHeightProperty(), box_value(double(height)));
            cells.put(e, FE::MaxHeightProperty(), box_value(double(height)));
        }
        for (unsigned i = 0; i < ids.size(); ++i) {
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
                if (state.iconSize() > 32 && !state.previewScale && !state.previewTile)
                    if (auto image = find(c, L"Logo").try_as<Image>())
                        sharpen(weak_from_this(), make_weak(image), ids[i], generation,
                                int(std::ceil(state.iconSize() * dpi)));
            }
            TranslateTransform delta;
            cells.put(c, UIElement::RenderTransformProperty(), delta);
            offsets.emplace(ids[i], delta);
        }
        list.UpdateLayout();
        // Use the arranged bounds so theme-specific grid row heights do not offset the icon.
        for (unsigned i = 0; i < ids.size(); ++i) {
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
                double dx = (logo ? (state.tile() - part.ActualWidth()) / 2 : 6.) - p.X;
                double dy = (logo ? state.iconTop() + (state.iconSize() - part.ActualHeight()) / 2
                                  : state.tile() - part.ActualHeight() - 4) -
                            p.Y;
                if (std::abs(dx) > .5 || std::abs(dy) > .5) {
                    auto m = part.Margin();
                    cells.put(part, FE::MarginProperty(),
                              box_value(Thickness{m.Left + dx, m.Top + dy, m.Right - dx, m.Bottom - dy}));
                }
            }
        }
        position();
        dirty = false;
        if (afterDrop || afterResize) {
            // New items can still play their native entrance at the flat list position.
            // Present the reconciled slots while the underlying controls finish arranging.
            beginDragSurface(true);
            revealAt = GetTickCount64() + (afterResize ? 260 : 420);
            timer.Interval(std::chrono::milliseconds(16));
        }
    }
    void position() {
        for (auto& view : previews)
            syncPreview(view.items, view.grid);
        for (unsigned i = 0; i < ids.size(); ++i) {
            if (ids[i] == drag)
                continue;
            auto off = offsets.find(ids[i]);
            if (off == offsets.end())
                continue;
            auto c = containers.at(i);
            if (!c || !c.IsLoaded())
                continue;
            auto p = origin(c, list), goal = slots.at(ids[i]);
            if (std::abs(p.X - goal.X) > 0.5)
                off->second.X(off->second.X() + goal.X - p.X);
            if (std::abs(p.Y - goal.Y) > 0.5)
                off->second.Y(off->second.Y() + goal.Y - p.Y);
        }
    }
    void checkFolder() {
        auto modal = find(main, L"StartFolderModal");
        // These lists are separate drag sources, not children of PinnedList.
        if (!folderGrids.empty() && (!modal || !folderGrids.front().grid.IsLoaded()))
            unwatchFolders();
        if (modal && modal.IsLoaded()) {
            for (auto name : {L"LevelOneGridView", L"LevelTwoGridView"}) {
                auto grid = find(modal, name).try_as<GridView>();
                if (!grid || std::any_of(folderGrids.begin(), folderGrids.end(),
                                         [&](auto& f) { return f.grid == grid; }))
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
    double menuWidth() {
        // Only the pinned host is wider. The visible grid keeps the native side insets.
        return std::min(list.ActualWidth(), main.ActualWidth() - Layout::panelInset);
    }
    void setup() {
        // The shell truncates its pin collection when the pinned host is narrow.
        // Give it independent measuring space. Never infer unpins from a resize.
        locate();
        general.put(pinned, FE::MinWidthProperty(), box_value(double(state.measureWidth(screen.width))));
        general.put(pinned, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Left));
        active = true;
        dirty = true;
        originalWidth = main.ActualWidth();
        originalHeight = frame.MaxHeight();
        overlay = Canvas();
        span(overlay);
        panel.Children().Append(overlay);
        footerVersion();
        installDrag();
        for (int mask : {1, 2, 4, 8, 5, 6, 9, 10})
            addEdge(mask);
        general.hide(find(main, L"TopLevelSuggestionsRoot"));
        general.hide(find(main, L"AllListHeading"));
        morePins = find(main, L"ShowMorePinnedGrid");
        if (morePins) {
            general.hide(morePins);
            general.put(morePins, FE::MaxWidthProperty(), box_value(0.));
        }
        if (auto all = find(main, L"AllAppsGrid"))
            if (auto grid = all.try_as<GridView>())
                if (auto items = grid.ItemsPanelRoot())
                    general.hide(items);
        report(S_OK);
    }
    void update() {
        auto mode = INT_PTR(GetPropW(controller, stateProp));
        if (!mode) {
            end();
            return;
        }
        auto rev = int(INT_PTR(GetPropW(controller, revisionProp)));
        if (rev != revision) {
            revision = rev;
            teardown();
            state = Layout();
            saveState();
        }
        if (mode == 2) {
            if (active)
                teardown();
            return;
        }
        if (!active)
            setup();
        if (!list.IsLoaded() || !list.XamlRoot())
            return;
        general.hide(headers);
        general.hide(morePins);
        if (side)
            return;
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000))
            commitSizes();
        if (dirty || screen.width == 0)
            locate();
        const double measure = state.measureWidth(screen.width);
        if (pinned.MinWidth() < measure) {
            general.put(pinned, FE::MinWidthProperty(), box_value(measure));
            pendingPins.clear();
            return;
        }
        if (revealAt) {
            if (list.Items().Size() == ids.size() && !dirty) {
                position();
                if (GetTickCount64() < revealAt && pressed.empty())
                    return;
            }
            clearDragSurface();
        }
        if (transition.fromFolder) {
            if (GetAsyncKeyState(VK_LBUTTON) & 0x8000)
                return;
            settleFolder();
        }
        if (transition.released && GetTickCount64() - transition.released > 1500) {
            clearDragSurface();
            dirty = true;
        }
        trackDrop();
        auto b = visible();
        auto anchor = origin(frame, nullptr);
        bool showing = anchor.Y < screen.height - 160 && anchor.Y >= -30;
        phase = showing ? std::min(3, phase + 1) : 0;
        if (!showing && !dirty && !transition.released) {
            context.clear();
            closeEditor(true);
            pendingEdit = -1;
            finishGroup(false);
            return;
        }
        if (phase == 1)
            locate();
        if (dragGroup >= 0) {
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
                finishGroup(false);
            return;
        }
        if (!drag.empty()) {
            toggleZones(true);
            followDrag();
            return;
        } else if (!resizingSurface)
            toggleZones(false);
        if (phase >= 2 && !side) {
            if (preview && !state.screens.contains(device)) {
                resize({b.left, b.top, 861, 820});
            } else if (auto it = state.screens.find(device); it != state.screens.end()) {
                auto goal = fitPanel(it->second, screen, state.tile());
                compactChrome(goal.width);
                if (std::abs(b.left - goal.left) > 1 || std::abs(b.top - goal.top) > 1 ||
                    b.width != goal.width || b.height != goal.height)
                    resize(goal);
            }
        }
        std::vector<Key> keys;
        std::vector<FE> realized;
        std::map<Key, Inspectable> liveFolders;
        size_t ordinal = 0;
        for (unsigned i = 0; i < list.Items().Size(); ++i) {
            auto item = list.ContainerFromIndex(i).try_as<FE>();
            if (!item)
                return;
            realized.push_back(item);
            Key key(AutomationProperties::GetAutomationId(item));
            if (key.empty()) {
                auto model = list.Items().GetAt(i);
                if (get_class_name(model) != L"StartMenu.PinnedListFolderViewModel")
                    return;
                for (auto& [id, previous] : folderModels)
                    if (previous == model)
                        key = id;
                if (key.empty() && ordinal < state.folderOrder.size()) {
                    auto& prior = state.folderOrder[ordinal];
                    bool stillPresent = false;
                    unsigned index{};
                    if (folderModels.contains(prior))
                        stillPresent = list.Items().IndexOf(folderModels.at(prior), index);
                    if (!stillPresent && !liveFolders.contains(prior))
                        key = prior;
                }
                for (int n = 1; key.empty(); ++n) {
                    auto id = L"folder@" + std::to_wstring(n);
                    if (!liveFolders.contains(id) &&
                        std::find(state.folderOrder.begin(), state.folderOrder.end(), id) ==
                            state.folderOrder.end())
                        key = id;
                }
                ++ordinal;
                liveFolders[key] = model;
            }
            if (key.empty())
                return;
            if (std::find(keys.begin(), keys.end(), key) != keys.end())
                key += L"#" + std::to_wstring(i);
            keys.push_back(key);
        }
        if (resizeGuard.defer(side != 0, GetTickCount64()) && keys != ids)
            return;
        if (resizeGuard.until && !resizeGuard.defer(side != 0, GetTickCount64())) {
            resizeGuard = {};
            timer.Interval(std::chrono::milliseconds(150));
        }
        if (transition.released) {
            auto now = GetTickCount64();
            if (pendingPins != keys) {
                transition.lastChange = now;
                pendingPins = keys;
            }
            if (transition.waiting(now))
                return;
            dirty = true;
        }
        if (keys != ids && pendingPins != keys) {
            pendingPins = keys;
            return;
        }
        // A merge can remove both members before Windows realizes the folder container.
        if (!mergeTarget.empty() && GetTickCount64() - mergeTime < 750 &&
            std::find(keys.begin(), keys.end(), mergeTarget) == keys.end() &&
            liveFolders.size() <= folderModels.size())
            return;
        pendingPins.clear();
        folderModels = std::move(liveFolders);
        if (containers != realized) {
            containers = std::move(realized);
            dirty = true;
        }
        if (keys != ids) {
            ids = keys;
            bool recent = GetTickCount64() - mergeTime < 4000;
            bool changed = recent ? state.reconcile(ids, mergeTarget, mergeSource) : state.reconcile(ids);
            if (preview && state.groups.size() == 1 && ids.size() >= 5) {
                state.add(L"办公软件");
                state.add(L"常用工具");
                size_t full = std::min<size_t>(10, ids.size() - 3);
                for (size_t i = 0; i < full; ++i)
                    state.move(ids[i], 0, i);
                state.move(ids[full], 1, 0);
                state.scale = 24;
                state.tileSize = 72;
            }
            if (changed)
                saveState();
            dirty = true;
        }
        if (showing)
            try {
                menuCommands();
            } catch (...) {
            }
        checkFolder();
        if (dirty || columns != state.columnsForList(int(menuWidth())) || tileTheme != main.ActualTheme())
            layout();
        else if (showing)
            position();
        if (pendingEdit >= 0 && showing && !dirty)
            editor(size_t(std::exchange(pendingEdit, -1)));
    }
};
struct Observer : implements<Observer, IVisualTreeServiceCallback> {
    com_ptr<IXamlDiagnostics> diag;
    bool started = false;
    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation, VisualElement v,
                                                 VisualMutationType type) noexcept override {
        if (started || type != VisualMutationType::Add || !v.Name || wcscmp(v.Name, L"PinnedList"))
            return S_OK;
        try {
            Inspectable obj;
            check_hresult(
                diag->GetIInspectableFromHandle(v.Handle, reinterpret_cast<::IInspectable**>(put_abi(obj))));
            if (auto list = obj.try_as<GridView>()) {
                started = true;
                list.Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [list]() noexcept {
                    try {
                        auto s = std::make_shared<Session>();
                        s->begin(list);
                    } catch (...) {
                        PostMessageW(FindWindowW(controllerClass, nullptr), notifyStatus,
                                     GetCurrentProcessId(), to_hresult());
                    }
                });
            }
        } catch (...) {
        }
        return S_OK;
    }
};
struct Tap : implements<Tap, IObjectWithSite> {
    HRESULT STDMETHODCALLTYPE GetSite(REFIID, void**) noexcept override {
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* site) noexcept override try {
        if (!site)
            return S_OK;
        com_ptr<IUnknown> service;
        service.copy_from(site);
        auto tree = service.as<IVisualTreeService>();
        auto obs = make_self<Observer>();
        obs->diag = service.as<IXamlDiagnostics>();
        std::thread([tree, obs] {
            try {
                init_apartment();
                auto hr = tree->AdviseVisualTreeChange(obs.get());
                if (SUCCEEDED(hr))
                    tree->UnadviseVisualTreeChange(obs.get());
                uninit_apartment();
            } catch (...) {
            }
        }).detach();
        return S_OK;
    } catch (...) {
        return to_hresult();
    }
};
struct Factory : implements<Factory, IClassFactory> {
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) noexcept override try {
        if (outer)
            return CLASS_E_NOAGGREGATION;
        return make_self<Tap>()->QueryInterface(iid, out);
    } catch (...) {
        return to_hresult();
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override {
        return S_OK;
    }
};
} // namespace
BOOL WINAPI DllMain(HMODULE m, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH)
        module = m;
    return TRUE;
}
#pragma comment(linker, "/export:DllGetClassObject=CreateWinStartPlus,PRIVATE")
extern "C" HRESULT __stdcall CreateWinStartPlus(REFCLSID c, REFIID iid, void** out) try {
    if (c != winStartPlusTap || !isStartHost(GetCurrentProcessId()))
        return CLASS_E_CLASSNOTAVAILABLE;
    return winrt::make_self<Factory>()->QueryInterface(iid, out);
} catch (...) {
    return winrt::to_hresult();
}
