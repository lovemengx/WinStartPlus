#include "session.h"
#include <shellapi.h>

namespace plusmenu::ui {

// 仅接受本次实际点击的 Windows 固定项，不从布局文件读取命令行。
static fire_and_forget launchAdmin(Key key) {
    try {
        co_await resume_background();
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

void Session::restoreClick() {
    adminPress.clear();
    if (auto grid = std::exchange(mutedGrid, nullptr))
        grid.IsItemClickEnabled(true);
}

// GridViewItem 会先消费左键事件。在其内容层拦截单击，不拦截原生拖动或右键。
void Session::watchAppClicks(const GridView& grid, const FE& cell) {
    Key key(AutomationProperties::GetAutomationId(cell));
    bool inFolder = grid != list;
    if (key.size() <= 7 || !key.starts_with(L"tile-") || key[6] != L'~' ||
        (!inFolder && !state.runAsAdmin.contains(key)))
        return;
    auto content = find(cell, L"DroppedFlickerWorkaroundWrapper");
    if (!content)
        content = find(cell, L"Root");
    if (!content)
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
                               launchAdmin(key);
                       }));
    (inFolder ? folderClicks : appClicks).push_back({std::move(press), std::move(tap)});
}
} // namespace plusmenu::ui
