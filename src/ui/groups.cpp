#include "session.h"

namespace plusmenu::ui {

void Session::closeEditor(bool commit) {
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

void Session::editor(size_t index) {
    if (index >= editors.size())
        return;
    auto box = editors[index];
    box.StartBringIntoView();
    box.Focus(FocusState::Programmatic);
    box.SelectAll();
}

void Session::inlineTitle(const Grid& row, size_t index, const std::wstring& title, const TextBlock& text) {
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

Grid Session::insertionHint() {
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

void Session::indicate(int y, int h) {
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

void Session::previewGroup(int y) {
    if (dragGroup < 0)
        return;
    auto from = size_t(dragGroup);
    size_t gap = Layout::groupGapAt(plan.starts, y);
    groupGap = gap;
    int h = plan.starts[from + 1] - plan.starts[from];
    int target = plan.starts[gap] - (gap > from ? h : 0);
    for (size_t i = 0; i + 1 < plan.starts.size(); ++i) {
        int delta = i == from              ? target - plan.starts[i]
                    : i >= gap && i < from ? h
                    : i > from && i < gap  ? -h
                                           : 0;
        Canvas::SetTop(rows[i], plan.starts[i] + delta);
        for (auto& key : state.groups[i].items) {
            auto off = offsets.find(key);
            if (off != offsets.end())
                off->second.Y(offsetBase.at(key) + delta);
        }
    }
    indicate(target, 32);
}

void Session::finishGroup(bool accept) {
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

void Session::heading(size_t index, int y) {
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
        grip.PointerPressed(handler([index](Session& s, const Inspectable& sender, PointerRoutedEventArgs e) {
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
            s.finishGroup(windowPoint.X >= 0 && windowPoint.X < s.main.ActualWidth() && windowPoint.Y >= 0 &&
                          windowPoint.Y < s.main.ActualHeight());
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

} // namespace plusmenu::ui
