#include "session.h"
#include "pin-snapshot.h"

namespace plusmenu::ui {

// 定时器是唯一的同步入口。缩放和文件夹过渡期间不能用临时列表覆盖分组。
void Session::update() {
    if (warmupTicks && --warmupTicks == 0 && !side && drag.empty() && !transition.released &&
        !transition.fromFolder && !revealAt && !resizeGuard.until && !state.previewTile &&
        !state.previewScale)
        timer.Interval(std::chrono::milliseconds(150));
    if (!GetPropW(controller, stateProp)) {
        end();
        return;
    }
    if (!active)
        setup();
    if (!list.IsLoaded() || !list.XamlRoot())
        return;
    refreshVersion();
    general.hide(headers);
    general.hide(morePins);
    if (side)
        return;
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000))
        commitSizes();
    if (dirty || screen.width == 0 || frame.XamlRoot().RasterizationScale() != dpi)
        locate();
    const double measure = state.measureWidth(screen.width);
    if (pinned.MinWidth() < measure) {
        general.put(pinned, FE::MinWidthProperty(), box_value(measure));
        pinSync.clear();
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
    // 按下后拖出或取消时可能没有 Tapped，给已排队的松手事件留一帧。
    if (mutedGrid && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000) && std::exchange(releasePending, true))
        restoreClick();
    if (gesture.owner) {
        if (!gesture.owner.IsLoaded() || (GetAsyncKeyState(VK_ESCAPE) & 0x8000))
            finishPointer(false);
        else {
            if (gesture.ghost && gesture.scroll.direction) {
                if (timer.Interval() != std::chrono::milliseconds(16))
                    timer.Interval(std::chrono::milliseconds(16));
                warmupTicks = 2;
            }
            movePointer(gesture.last, true);
            return;
        }
    }
    trackDrop();
    auto b = visible();
    auto anchor = origin(frame, nullptr);
    bool showing = anchor.Y < screen.height - 160 && anchor.Y >= -30;
    if (shelf)
        shelfTick(showing);
    phase = showing ? std::min(3, phase + 1) : 0;
    if (hoverCell && (!showing || !hoverCell.IsLoaded() || dragGroup >= 0 || !drag.empty()))
        hideTileName();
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
    // 打开后校正显示器或系统布局变化，忽略开场动画的临时平移。
    if (showing && !side) {
        if (preview && !state.screens.contains(device)) {
            auto demo = fitPanel({b.left, b.top, 861, 820}, screen, state.tile());
            state.screens[device] = demo;
            resize(demo);
        } else if (auto it = state.screens.find(device); it != state.screens.end()) {
            auto goal = fitPanel(it->second, screen, state.tile());
            compactChrome(goal.width);
            bool moved = std::abs(b.left - goal.left) > 1 || std::abs(b.top - goal.top) > 1;
            if ((phase >= 2 && !warmupTicks && moved) || b.width != goal.width || b.height != goal.height)
                resize(goal);
        }
    }
    if (showing)
        try {
            menuCommands();
        } catch (...) {
        }
    // 已有稳定画面时，开场动画先复用原控件，稍后再遍历原生列表。
    if (warmupTicks && !dirty && !transition.released && !resizeGuard.until && !ids.empty() &&
        list.Items().Size() == ids.size() && columns == state.columnsForList(int(menuWidth())) &&
        tileTheme == main.ActualTheme())
        return;
    if (!synchronizePins())
        return;
    checkFolder();
    checkLocalApps();
    if (writer && writer->failed.exchange(false)) {
        Flyout alert;
        TextBlock text;
        text.Text(tr(L"无法保存布局，请检查可用空间及文件权限",
                     L"Could not save layout. Check storage and permissions."));
        alert.Content(text);
        alert.ShowAt(footer);
    }
    if (catalogChanged) {
        catalogChanged = false;
        refreshShelf();
    }
    if (dirty || columns != state.columnsForList(int(menuWidth())) || tileTheme != main.ActualTheme())
        layout();
    else if (showing)
        position();
    if (showing && drag.empty() && dragGroup < 0 && !state.previewTile && !state.previewScale)
        refreshRunning();
    if (shortcutsByKey.size() > state.localApps.size())
        updateAliases();
    if (pendingEdit >= 0 && showing && !dirty)
        editor(size_t(std::exchange(pendingEdit, -1)));
}

bool Session::synchronizePins() {
    PinSnapshot snapshot;
    if (!snapshot.collect(list, folderModels, state.folderOrder))
        return false;
    auto& [keys, realized, liveFolders] = snapshot;
    if (keys != ids && !state.localApps.empty()) {
        if (!drag.empty() || dragGroup >= 0 || gesture.owner)
            return false;
        for (auto const& popup : VisualTreeHelper::GetOpenPopupsForXamlRoot(list.XamlRoot()))
            if (popup.IsOpen() && popup.Child().try_as<MenuFlyoutPresenter>())
                return false;
    }
    if (resizeGuard.defer(side != 0, GetTickCount64()) && keys != ids)
        return false;
    if (resizeGuard.until && !resizeGuard.defer(side != 0, GetTickCount64())) {
        resizeGuard = {};
        timer.Interval(std::chrono::milliseconds(150));
    }
    const auto now = GetTickCount64();
    if (!pinSync.ready(ids, keys, transition, now))
        return false;
    if (!transition.released) {
        size_t expected = ids.size();
        if (ids.empty())
            for (const auto& group : state.groups)
                expected += std::count_if(group.items.begin(), group.items.end(),
                                          [&](auto& id) { return !state.localApps.contains(id); });
        if (!pinSync.confirmCount(expected, keys.size(), now))
            return false;
    }
    if (transition.released)
        dirty = true;
    pinSync.clear();
    folderModels = std::move(liveFolders);
    if (containers != realized) {
        containers = std::move(realized);
        dirty = true;
    }
    if (keys != ids) {
        ids = keys;
        bool changed = state.reconcile(ids);
        if (!folderModels.empty() && !state.localApps.empty()) {
            for (auto& id : folderApps()) {
                auto it = std::find_if(state.localApps.begin(), state.localApps.end(),
                                       [&](auto& pair) { return sameApp(pair.second.id, id); });
                if (it != state.localApps.end()) {
                    Key key = it->first;
                    changed |= state.eraseLocal(key);
                }
            }
        }
        catalogChanged = true;
        if (firstRun && !ids.empty()) {
            firstRun = false;
            changed |= state.createDefaultGroup(tr(L"默认分组", L"Default group"));
        }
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
    return true;
}
} // namespace plusmenu::ui
