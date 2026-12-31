#include "session.h"
#include "footer-order.h"
#include "../core/footer.h"
#include "../platform/shortcuts.h"

namespace plusmenu::ui {

static Button footerButton() {
    // 保留 Button 的键盘、焦点和高对比度行为，使用导航按钮的悬停与按下底色。
    auto button = Markup::XamlReader::Load(LR"(
        <Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
                xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
                Background="Transparent" Padding="0" BorderThickness="0" CornerRadius="4">
          <Button.Resources>
            <ResourceDictionary>
              <ResourceDictionary.ThemeDictionaries>
                <ResourceDictionary x:Key="Light">
                  <SolidColorBrush x:Key="ButtonBackgroundPointerOver" Color="#B3FFFFFF"/>
                  <SolidColorBrush x:Key="ButtonBackgroundPressed" Color="#80FFFFFF"/>
                </ResourceDictionary>
                <ResourceDictionary x:Key="Dark">
                  <SolidColorBrush x:Key="ButtonBackgroundPointerOver" Color="#0FFFFFFF"/>
                  <SolidColorBrush x:Key="ButtonBackgroundPressed" Color="#0AFFFFFF"/>
                </ResourceDictionary>
              </ResourceDictionary.ThemeDictionaries>
            </ResourceDictionary>
          </Button.Resources>
        </Button>)")
                      .as<Button>();
    button.Width(FooterLayout::buttonWidth);
    button.Height(FooterLayout::buttonWidth);
    return button;
}

void Session::footerVersion() {
    auto inset = footer.Margin();
    inset.Left = inset.Right = std::round(inset.Left / 2);
    general.put(footer, FE::MarginProperty(), box_value(inset));
    powerOnLeft = powerFirst(footer, general);
    shortcuts = StackPanel();
    shortcuts.Orientation(Orientation::Horizontal);
    shortcuts.HorizontalAlignment(HorizontalAlignment::Right);
    shortcuts.VerticalAlignment(VerticalAlignment::Center);
    shortcuts.Visibility(Visibility::Collapsed);
    span(shortcuts);
    for (bool devices : {false, true}) {
        auto label = devices ? tr(L"设备管理器", L"Device Manager") : tr(L"系统设置", L"Settings");
        auto button = footerButton();
        FontIcon icon;
        icon.FontFamily(FontFamily(L"Segoe MDL2 Assets"));
        icon.FontSize(16);
        icon.Glyph(devices ? L"\uE772" : L"\uE713");
        button.Content(icon);
        AutomationProperties::SetName(button, label);
        AutomationProperties::SetAutomationId(button,
                                              devices ? L"WinStartPlus.Devices" : L"WinStartPlus.Settings");
        ToolTipService::SetToolTip(button, box_value(hstring(label)));
        button.Click(handler([devices](Session& s, auto, auto) {
            auto command = devices ? Shortcut::devices : Shortcut::settings;
            DWORD pid{};
            GetWindowThreadProcessId(s.controller, &pid);
            AllowSetForegroundWindow(pid);
            // 管理员托盘可能拒收普通权限宿主的消息。仅在投递失败时由当前 UI 线程处理。
            if (!PostMessageW(s.controller, notifyShortcut, GetCurrentProcessId(), LPARAM(command)) &&
                !openShortcut(nullptr, command))
                MessageBoxW(nullptr, tr(L"无法打开系统工具。", L"Could not open the system tool."),
                            L"WinStartPlus", MB_ICONWARNING);
        }));
        shortcuts.Children().Append(button);
    }
    footer.Children().Append(shortcuts);
    branding = StackPanel();
    branding.Orientation(Orientation::Horizontal);
    branding.HorizontalAlignment(HorizontalAlignment::Center);
    branding.VerticalAlignment(VerticalAlignment::Center);
    branding.IsHitTestVisible(false);
    span(branding);
    auto& mark = versionMark;
    mark = Windows::UI::Xaml::Markup::XamlReader::Load(winStartPlusMark).as<FE>();
    mark.Width(18);
    mark.Height(18);
    mark.Margin({0, 0, 6, 0});
    mark.VerticalAlignment(VerticalAlignment::Center);
    branding.Children().Append(mark);
    auto& label = versionLabel;
    label = TextBlock();
    label.Text(brand);
    label.FontSize(12);
    label.Opacity(0.68);
    label.Name(L"WinStartPlusVersion");
    label.IsHitTestVisible(false);
    label.HorizontalAlignment(HorizontalAlignment::Center);
    label.VerticalAlignment(VerticalAlignment::Center);
    branding.Children().Append(label);
    updateBar = ProgressBar();
    updateBar.Height(5);
    updateBar.VerticalAlignment(VerticalAlignment::Center);
    updateBar.Visibility(Visibility::Collapsed);
    updateLink = TextBlock();
    updateLink.FontSize(12);
    updateLink.VerticalAlignment(VerticalAlignment::Center);
    updateLink.TextDecorations(Windows::UI::Text::TextDecorations::Underline);
    updateLink.Opacity(0.88);
    updateLink.Visibility(Visibility::Collapsed);
    updatePercent = TextBlock();
    updatePercent.FontSize(12);
    updatePercent.VerticalAlignment(VerticalAlignment::Center);
    updatePercent.Visibility(Visibility::Collapsed);
    branding.Children().Append(updateLink);
    branding.Children().Append(updateBar);
    branding.Children().Append(updatePercent);
    updateLink.PointerEntered(handler([](Session& s, auto, auto) {
        s.updateLink.Opacity(1);
        if (auto w = CoreWindow::GetForCurrentThread())
            w.PointerCursor(CoreCursor(CoreCursorType::Hand, 0));
    }));
    updateLink.PointerExited(handler([](Session& s, auto, auto) {
        s.updateLink.Opacity(0.88);
        if (auto w = CoreWindow::GetForCurrentThread())
            w.PointerCursor(CoreCursor(CoreCursorType::Arrow, 0));
    }));
    updateLink.Tapped(handler([](Session& s, auto, auto args) {
        if ((s.footerState & 255) == footerUpdate::available) {
            args.Handled(true);
            DWORD pid{};
            GetWindowThreadProcessId(s.controller, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(s.controller, notifyUpdate, GetCurrentProcessId(), 0);
        }
    }));
    footer.Children().Append(branding);
    // Start can restore header visibility when reopening or changing the panel width.
    // Keep its native title and hit area suppressed until teardown restores the template.
    general.put(headers, UIElement::OpacityProperty(), box_value(0.));
    general.put(headers, UIElement::IsHitTestVisibleProperty(), box_value(false));
    // 系统在文件夹成员变化时会重新显示标题。即使只显示一帧，也不能占用行高。
    general.put(headers, FE::MinHeightProperty(), box_value(0.));
    general.put(headers, FE::MaxHeightProperty(), box_value(0.));
    general.hide(headers);
    auto visibility = UIElement::VisibilityProperty();
    auto keepHidden = handler([](Session& s, auto, auto) {
        if (s.headers.Visibility() != Visibility::Collapsed)
            s.headers.Visibility(Visibility::Collapsed);
    });
    auto token = headers.RegisterPropertyChangedCallback(visibility, keepHidden);
    clean.push_back([header = headers, visibility, token] {
        header.UnregisterPropertyChangedCallback(visibility, token);
    });
    general.hide(find(headers, L"PinnedListHeaderText"));
}

// 保留系统配置的文件夹快捷入口以及账户、电源的实际点击区域。
void Session::measureFooter() {
    if (!powerOnLeft)
        powerOnLeft = powerFirst(footer, general);
    footerWidth = int(footer.ActualWidth());
    int power = powerOnLeft ? FooterLayout::buttonWidth : 0;
    auto user = find(footer, L"UserTileButton");
    auto places = find(footer, L"NavigationPanePlacesListView");
    int account = user && user.ActualWidth() > 0 ? int(std::ceil(user.ActualWidth())) : (narrow ? 48 : 96);
    footerLeft = power + account + 4;
    footerRight = powerOnLeft ? 0 : 56;
    if (places && places.ActualWidth() > 0)
        footerRight += int(std::ceil(places.ActualWidth())) + 4;
}

// 底栏只读取托盘进程发布的状态，重新打开开始菜单时直接显示当前进度。
void Session::refreshVersion() {
    using namespace footerUpdate;
    auto packed = UINT_PTR(GetPropW(controller, updateProp));
    bool measure = footerWidth != int(footer.ActualWidth()) || phase == 1;
    if (measure)
        measureFooter();
    if (!measure && packed == footerState && footerSpace >= 0)
        return;
    FooterLayout layout(footerWidth, footerLeft, footerRight, narrow, (packed & 255) != 0);
    int space = layout.space;
    shortcuts.Visibility(layout.buttons ? Visibility::Visible : Visibility::Collapsed);
    if (auto places = find(footer, L"NavigationPanePlacesListView")) {
        auto margin = places.Margin();
        double reserve = layout.buttons ? FooterLayout::pairWidth : 0;
        if (margin.Right != reserve) {
            margin.Right = reserve;
            general.put(places, FE::MarginProperty(), box_value(margin));
        }
    }
    footerState = packed;
    footerSpace = space;
    int value = int(packed & 255);
    bool link = value == available;
    bool busy = value >= downloading;
    bool condensed = layout.centered < 144;
    double balance = 0;
    if (link && !condensed) {
        updateLink.Visibility(Visibility::Visible);
        updateLink.Margin({8, 0, 0, 0});
        updateLink.Text(tr(L"有新版本可升级", L"Update available"));
        updateLink.Measure({1000, 40});
        balance = std::ceil(updateLink.DesiredSize().Width);
        condensed = layout.rightRoom < 72 + balance;
    }
    // 标识固定在中点。仅显示简短提示或进度时才使用左右按钮之间的全部空间。
    branding.Margin(busy || (link && condensed)
                        ? Thickness{double(footerLeft), 0,
                                    double(footerRight + (layout.buttons ? FooterLayout::pairWidth : 0)), 0}
                        : Thickness{balance, 0, 0, 0});
    bool show = value ? space >= 56 : space >= 144;
    branding.Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    branding.IsHitTestVisible(link);
    versionMark.Visibility(busy || (link && condensed) ? Visibility::Collapsed : Visibility::Visible);
    versionLabel.Visibility(link && condensed ? Visibility::Collapsed : Visibility::Visible);
    versionLabel.Opacity(busy ? 0.88 : 0.68);
    updateLink.Visibility(link ? Visibility::Visible : Visibility::Collapsed);
    updateBar.Visibility(busy ? Visibility::Visible : Visibility::Collapsed);
    updatePercent.Visibility(busy ? Visibility::Visible : Visibility::Collapsed);
    if (busy) {
        int percent = std::clamp(value - downloading, 0, 100);
        auto caption = std::wstring(tr(L"正在升级 ", L"Updating ")) + target(packed);
        versionLabel.FontSize(space < 175 ? 10 : 12);
        versionLabel.Text(caption);
        versionLabel.Measure({1000, 40});
        int remaining = space - int(std::ceil(versionLabel.DesiredSize().Width)) - 12;
        bool percentFits = remaining >= 64;
        if (remaining < 14)
            branding.Visibility(Visibility::Collapsed);
        updatePercent.Visibility(percentFits ? Visibility::Visible : Visibility::Collapsed);
        updateBar.Width(std::clamp(remaining - (percentFits ? 36 : 0), 14, 132));
        updateBar.Margin({6, 0, 6, 0});
        updateBar.Value(percent);
        updatePercent.Text(value == restarting ? tr(L"重启", L"100%")
                           : value == checking ? tr(L"校验", L"100%")
                                               : std::to_wstring(percent) + L"%");
    } else {
        versionLabel.FontSize(12);
        versionLabel.Text(brand);
        if (link && condensed) {
            updateLink.Margin({});
            updateLink.Text(tr(L"有更新", L"Update"));
        }
    }
}

void Session::sizeReadouts() {
    if (!iconReadout || !tileReadout)
        return;
    auto wanted = state.previewScale ? state.previewScale : state.scale;
    auto value = std::to_wstring(state.iconSize()) + L" px";
    if (wanted > state.iconSize())
        value += tr(L"（已限制）", L" (limited)");
    iconReadout.Text(value);
    tileReadout.Text(std::to_wstring(state.tile()) + L" px");
}

// 滑块拖动时只预览，松开后一次提交两个尺寸。
void Session::commitSizes() {
    if (!state.previewScale && !state.previewTile)
        return;
    if (state.previewScale)
        state.scale = std::exchange(state.previewScale, 0);
    if (state.previewTile)
        state.tileSize = std::exchange(state.previewTile, 0);
    timer.Interval(std::chrono::milliseconds(150));
    saveState();
}

void Session::showOptions(ContextRequestedEventArgs e) {
    Point pos{};
    if (!e.TryGetPosition(main, pos))
        return;
    e.Handled(true);
    context.clear();
    // 同一会话复用右键菜单和事件订阅，仍通过 ShowAt 播放系统动画。
    if (!options)
        buildOptions();
    else
        options.Hide();
    sizeReadouts();
    FlyoutShowOptions at;
    auto body = options.Content().as<FE>();
    float w = float(main.ActualWidth()), h = float(main.ActualHeight());
    body.MaxWidth(std::max(1.f, w - 48));
    body.MaxHeight(std::max(1.f, h - 56));
    body.Measure({float(body.MaxWidth()), h});
    auto size = body.DesiredSize();
    float pad = std::min(w * .5f, 24 + std::ceil(size.Width * .5f)), limit = std::min(h, size.Height + 56);
    pos.X = std::clamp(pos.X, pad, w - pad);
    bool down = pos.Y < limit && pos.Y < h / 2;
    at.Placement(down ? FlyoutPlacementMode::Bottom : FlyoutPlacementMode::Top);
    pos.Y = down ? std::min(pos.Y, h - limit) : std::max(pos.Y, limit);
    at.Position(pos);
    options.ShowAt(main, at);
}

void Session::buildOptions() {
    options = Flyout();
    StackPanel body;
    body.MinWidth(252);
    // 两端与滑块对齐，中间留出弹性间隔，英文和放大文字可以撑宽菜单。
    auto appendRow = [&](const FE& left, const FE& right) {
        Grid row;
        ColumnDefinition first, gap, last;
        first.Width({1, GridUnitType::Auto});
        gap.MinWidth(20);
        last.Width({1, GridUnitType::Auto});
        row.ColumnDefinitions().Append(first);
        row.ColumnDefinitions().Append(gap);
        row.ColumnDefinitions().Append(last);
        left.VerticalAlignment(VerticalAlignment::Center);
        right.VerticalAlignment(VerticalAlignment::Center);
        Grid::SetColumn(right, 2);
        row.Children().Append(left);
        row.Children().Append(right);
        body.Children().Append(row);
    };
    Button scan;
    scan.Background(clearBrush());
    scan.HorizontalAlignment(HorizontalAlignment::Stretch);
    scan.HorizontalContentAlignment(HorizontalAlignment::Left);
    StackPanel line;
    line.Orientation(Orientation::Horizontal);
    FontIcon symbol;
    symbol.Glyph(L"\uE294");
    symbol.FontSize(16);
    TextBlock caption;
    caption.Text(tr(L"扫描未固定应用", L"Scan for unpinned apps"));
    caption.Margin({10, 0, 0, 0});
    line.Children().Append(symbol);
    line.Children().Append(caption);
    scan.Content(line);
    AutomationProperties::SetName(scan, caption.Text());
    AutomationProperties::SetAutomationId(scan, L"WinStartPlus.Scan");
    scan.IsEnabled(!state.locked);
    scan.Click(handler([](Session& owner, auto, auto) {
        owner.options.Hide();
        owner.showShelf();
    }));
    body.Children().Append(scan);
    Border divider;
    divider.Height(1);
    divider.Margin({0, 6, 0, 8});
    divider.Background(caption.Foreground());
    divider.Opacity(.2);
    body.Children().Append(divider);
    std::vector<Control> sizing{scan};
    for (bool icon : {true, false}) {
        auto name = icon ? tr(L"图标大小", L"Icon size") : tr(L"磁贴大小", L"Tile size");
        TextBlock title, value;
        title.Text(name);
        value.Opacity(.72);
        if (icon)
            iconReadout = value;
        else
            tileReadout = value;
        appendRow(title, value);
        Slider bar;
        bar.Minimum(icon ? Layout::minIcon : Layout::minTile);
        bar.Maximum(icon ? Layout::maxIcon : Layout::maxTile);
        bar.StepFrequency(1);
        bar.SmallChange(1);
        bar.LargeChange(8);
        bar.Value(icon ? state.scale : state.tileSize);
        bar.Margin({0, 0, 0, 8});
        AutomationProperties::SetName(bar, name);
        AutomationProperties::SetAutomationId(bar,
                                              icon ? L"WinStartPlus.IconSize" : L"WinStartPlus.TileSize");
        bar.ValueChanged(handler([icon](Session& s, auto, RangeBaseValueChangedEventArgs args) {
            (icon ? s.state.previewScale : s.state.previewTile) = int(std::round(args.NewValue()));
            s.sizeReadouts();
            s.dirty = true;
            s.timer.Interval(std::chrono::milliseconds(48));
        }));
        bar.IsEnabled(!state.locked);
        sizing.push_back(bar);
        body.Children().Append(bar);
    }
    sizeReadouts();
    auto separator =
        Markup::XamlReader::Load(LR"(<Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
                    Height="1" Margin="0,0,0,8" Background="{ThemeResource SystemControlForegroundBaseLowBrush}"/>)")
            .as<Border>();
    body.Children().Append(separator);
    CheckBox labels;
    labels.MinWidth(0);
    labels.Content(box_value(hstring(tr(L"显示图标文字", L"Show icon labels"))));
    AutomationProperties::SetAutomationId(labels, L"WinStartPlus.Labels");
    labels.IsChecked(state.showLabels);
    labels.Click(handler([](Session& s, auto, auto) {
        s.state.showLabels = !s.state.showLabels;
        s.sizeReadouts();
        s.saveState();
    }));
    labels.IsEnabled(!state.locked);
    sizing.push_back(labels);
    CheckBox lock;
    lock.MinWidth(0);
    lock.Content(box_value(hstring(tr(L"锁定布局", L"Lock layout"))));
    AutomationProperties::SetAutomationId(lock, L"WinStartPlus.Lock");
    lock.IsChecked(state.locked);
    lock.Click(handler([sizing](Session& s, auto, auto) {
        s.commitSizes();
        s.closeEditor(true);
        s.pendingEdit = -1;
        s.state.locked = !s.state.locked;
        if (s.state.locked)
            s.dismissShelf(true);
        for (auto& control : sizing)
            control.IsEnabled(!s.state.locked);
        for (auto& edge : s.edges)
            edge.IsHitTestVisible(!s.state.locked);
        s.saveState();
    }));
    appendRow(labels, lock);
    ScrollViewer viewport;
    viewport.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    viewport.HorizontalScrollBarVisibility(ScrollBarVisibility::Auto);
    viewport.HorizontalScrollMode(ScrollMode::Auto);
    viewport.Content(body);
    options.Content(viewport);
    options.Closed(handler([](Session& s, auto, auto) { s.commitSizes(); }));
}

void Session::blankMenu(const Border& zone) {
    zone.ContextRequested(handler([](Session& s, auto, ContextRequestedEventArgs e) { s.showOptions(e); }));
    zone.Name(L"WinStartPlusBlank");
    zone.IsHitTestVisible(true);
}

} // namespace plusmenu::ui
