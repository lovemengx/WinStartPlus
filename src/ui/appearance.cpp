#include "session.h"

namespace plusmenu::ui {

void Session::footerVersion() {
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

// 底栏只读取托盘进程发布的状态，重新打开开始菜单时直接显示当前进度。
void Session::refreshVersion() {
    using namespace footerUpdate;
    auto packed = UINT_PTR(GetPropW(controller, updateProp));
    int space = int(footer.ActualWidth()) - (narrow ? 112 : 176);
    if (packed == footerState && space == footerSpace)
        return;
    footerState = packed;
    footerSpace = space;
    int value = int(packed & 255);
    bool link = value == available;
    bool busy = value >= downloading;
    bool condensed = narrow || space < 270;
    bool show = value ? space >= 56 : !narrow;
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
        if (link) {
            updateLink.Margin({condensed ? 0. : 8., 0, 0, 0});
            updateLink.Text(condensed ? tr(L"有更新", L"Update")
                                      : tr(L"有新版本可升级", L"Update available"));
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
    if (!e.TryGetPosition(panel, pos))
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
    at.Position(pos);
    options.ShowAt(panel, at);
}

void Session::buildOptions() {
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
}

void Session::blankMenu(const Border& zone) {
    zone.ContextRequested(handler([](Session& s, auto, ContextRequestedEventArgs e) { s.showOptions(e); }));
    zone.Name(L"WinStartPlusBlank");
    zone.IsHitTestVisible(true);
}

} // namespace plusmenu::ui
