#include "session.h"
#include "../platform/start-menu.h"
#include <shellapi.h>

namespace plusmenu::ui {

// 仅接受本次实际点击的 Windows 固定项，不从布局文件读取命令行。
static fire_and_forget launchAdmin(Key key, bool inFolder) {
    try {
        // 先收起菜单再请求授权，避免 UAC 抢走焦点。文件夹会先消费一次 Esc。
        auto foreground = GetForegroundWindow();
        if (dismissStart(foreground)) {
            co_await resume_after(std::chrono::milliseconds(startDismissMs));
            if (inFolder && dismissStart(foreground))
                co_await resume_after(std::chrono::milliseconds(startDismissMs));
        } else {
            co_await resume_background();
        }
        auto id = key.substr(7);
        auto path = id.size() > 2 && id[1] == L':' ? id : L"shell:AppsFolder\\" + id;
        PIDLIST_ABSOLUTE raw{};
        check_hresult(SHParseDisplayName(path.c_str(), nullptr, &raw, 0, nullptr));
        std::unique_ptr<std::remove_pointer_t<PIDLIST_ABSOLUTE>, decltype(&ILFree)> item(raw, ILFree);
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_NOASYNC;
        info.lpIDList = item.get();
        info.lpVerb = L"runas";
        info.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&info) || GetLastError() == ERROR_CANCELLED)
            co_return;
    } catch (...) {
    }
    MessageBoxW(
        nullptr,
        tr(L"无法以管理员身份运行此应用。请在右键菜单中关闭默认管理员选项后重试。",
           L"Unable to run this app as administrator. Uncheck Always run as administrator and retry."),
        L"WinStartPlus", MB_OK | MB_ICONWARNING);
}

// 复用同一枚矢量盾牌，原生磁贴和拖动预览按相同的尺寸绘制。
FE Session::adminBadge() const {
    auto badge = Markup::XamlReader::Load(LR"(
        <Viewbox xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">
          <Canvas Width="16" Height="16">
            <Path Stroke="{ThemeResource SystemControlForegroundBaseHighBrush}" Opacity="0.42"
                  StrokeThickness="1.75" StrokeLineJoin="Round"
                  Data="M8,1 Q11,2.6 14,3 V7 Q14,12 8,15 Q2,12 2,7 V3 Q5,2.6 8,1 Z"/>
          </Canvas>
        </Viewbox>)")
                     .as<FE>();
    badge.IsHitTestVisible(false);
    badge.Width(state.adminBadgeSize());
    badge.Height(state.adminBadgeSize());
    return badge;
}

void Session::restoreClick() {
    adminPress.clear();
    if (auto grid = std::exchange(mutedGrid, nullptr))
        grid.IsItemClickEnabled(true);
}

// GridViewItem 会先消费左键事件。在其内容层拦截单击，不拦截原生拖动或右键。
void Session::watchAppClicks(const GridView& grid, const FE& cell) {
    Key key(AutomationProperties::GetAutomationId(cell));
    bool inFolder = grid != list;
    if (key.size() <= 7 || !key.starts_with(L"tile-") || key[6] != L'~')
        return;
    auto content = find(cell, L"DroppedFlickerWorkaroundWrapper");
    if (!content)
        content = find(cell, L"Root");
    if (!content)
        return;
    auto host = content.try_as<Grid>();
    if (!host)
        host = find(cell, L"Root").try_as<Grid>();
    if (host) {
        auto& changes = inFolder ? folder : cells;
        Border mark;
        span(mark);
        mark.IsHitTestVisible(false);
        mark.HorizontalAlignment(HorizontalAlignment::Center);
        mark.VerticalAlignment(VerticalAlignment::Bottom);
        mark.Width(std::clamp(state.tile() / 4, 8, 16));
        mark.Height(2);
        mark.CornerRadius({1, 1, 1, 1});
        mark.Background(SolidColorBrush(main.ActualTheme() == ElementTheme::Dark
                                            ? Windows::UI::Colors::White()
                                            : Windows::UI::Colors::Black()));
        mark.Opacity(.52);
        mark.Visibility(running.contains(key) ? Visibility::Visible : Visibility::Collapsed);
        changes.append(host, mark);
        (inFolder ? folderMarks : marks).insert_or_assign(key, mark);
        if (state.runAsAdmin.contains(key)) {
            auto badge = adminBadge();
            span(badge);
            badge.HorizontalAlignment(HorizontalAlignment::Right);
            badge.VerticalAlignment(VerticalAlignment::Bottom);
            badge.Margin({0, 0, 1, 1});
            changes.append(host, badge);
            if (state.showLabels || inFolder) {
                auto caption = find(cell, L"DisplayNameAndDownloadIconContainer");
                changes.w(caption, state.labelWidth(true));
                if (auto label = find(cell, L"DisplayName"))
                    changes.put(label, FE::MaxWidthProperty(), box_value(double(state.labelWidth(true))));
            }
        }
    }
    if (!inFolder && !state.runAsAdmin.contains(key))
        return;
    auto press = content.PointerPressed(
        auto_revoke, handler([key, grid, cell, inFolder](Session& s, auto, PointerRoutedEventArgs e) {
            auto buttons = e.GetCurrentPoint(grid).Properties();
            if (AutomationProperties::GetAutomationId(cell) != key)
                return;
            if (inFolder && buttons.IsRightButtonPressed()) {
                s.context = key;
                s.lastPopup = {};
                return;
            }
            if (!buttons.IsLeftButtonPressed() || !s.state.runAsAdmin.contains(key))
                return;
            s.restoreClick();
            if (!grid.IsItemClickEnabled())
                return;
            grid.IsItemClickEnabled(false);
            s.mutedGrid = grid;
            s.adminPress = key;
            s.releasePending = false;
        }));
    auto tap =
        content.Tapped(auto_revoke, handler([key, grid](Session& s, auto, TappedRoutedEventArgs e) {
                           if (s.mutedGrid != grid || key != s.adminPress)
                               return;
                           e.Handled(true);
                           s.restoreClick();
                           if (s.drag.empty() && !s.transition.fromFolder && s.state.runAsAdmin.contains(key))
                               launchAdmin(key, grid != s.list);
                       }));
    (inFolder ? folderClicks : appClicks).push_back({std::move(press), std::move(tap)});
}
} // namespace plusmenu::ui
