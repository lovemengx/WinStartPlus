#include "session.h"

namespace plusmenu::ui {

void Session::footerVersion() {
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
