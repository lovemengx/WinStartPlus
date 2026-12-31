#include "session.h"
#include "../platform/cleanup.h"
#include "../platform/host-status.h"
#include "../storage/settings.h"

namespace plusmenu::ui {

// 由 UI 线程持有会话，定时器只观察它，启动或撤销失败都不会形成引用环。
static thread_local std::shared_ptr<Session> currentSession;

void Session::report(HRESULT hr) {
    hostStatus::send(controller, hr);
}

void Session::saveState() {
    dirty = true;
    if (preview)
        return;
    if (!writer && !state.localApps.empty())
        writer = std::make_unique<LayoutWriter>();
    if (writer)
        writer->submit(state, path);
    else
        save(state, path);
}

void Session::begin(GridView grid) {
    list = grid;
    if (!controller || !GetPropW(controller, stateProp))
        return;
    if (auto previous = currentSession) {
        if (previous->controller == controller)
            return;
        previous->end();
    }
    preview = GetPropW(controller, probeProp) != nullptr;
    wchar_t file[32768]{};
    GetModuleFileNameW(module, file, 32768);
    path = fs::path(file).parent_path() / (preview ? L"preview.json" : L"layout.json");
    // 已有布局即使没有普通分组，也可能是用户主动删除了最后一组。
    firstRun = !preview && !fs::exists(path);
    if (!preview && !firstRun)
        state = load(path);
    if (!preview && !firstRun)
        importLegacy(state, path);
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
    // 首次连接时尽快等到两次稳定的固定列表，随后恢复低频检查。
    warmupTicks = 8;
    timer.Interval(std::chrono::milliseconds(16));
    hoverTimer.Interval(std::chrono::milliseconds(500));
    hoverTimer.Tick(handler([](Session& s, auto, auto) { s.showTileName(); }));
    reorder.onTick(handler([](Session& s, auto, auto) { s.reorder.animate(); }));
    tick = timer.Tick([weak = weak_from_this()](auto&&, auto&&) noexcept {
        auto self = weak.lock();
        if (!self || self != currentSession)
            return;
        try {
            self->update();
        } catch (...) {
            self->fail(to_hresult());
        }
    });
    timer.Start();
    currentSession = shared_from_this();
}

// 先停止交互，再逆序恢复属性，防止回调继续修改已拆除的控件。
void Session::teardown() noexcept {
    active = false;
    side = 0;
    resizeGuard = {};
    resizingSurface = false;
    tryCleanup([&] { hideTileName(); });
    tileHovers.clear();
    tryCleanup([&] { reorder.stopMotion(); });
    tryCleanup([&] { clearDragSurface(); });
    tryCleanup([&] {
        finishPointer(false);
        dismissShelf(true);
        removeChild(panel, localHost);
    });
    localHost = nullptr;
    for (auto& [_, view] : shortcutsByKey)
        view.nativeVisibility.restore();
    shortcutsByKey.clear();
    tryCleanup([&] { restoreClick(); });
    tryCleanup([&] { unwatchFolders(); });
    tryCleanup([&] {
        if (options)
            options.Hide();
    });
    options = nullptr;
    iconReadout = tileReadout = nullptr;
    state.previewScale = state.previewTile = 0;
    containers.clear();
    pinSync.clear();
    folderModels.clear();
    tryCleanup([&] { finishGroup(false); });
    tryCleanup([&] { closeEditor(); });
    rows.clear();
    indicator = nullptr;
    pendingEdit = -1;
    offsetBase.clear();
    for (auto& f : clean)
        tryCleanup(f);
    clean.clear();
    tryCleanup([&] { removeChild(footer, shortcuts); });
    shortcuts = nullptr;
    footerWidth = -1;
    marks.clear();
    folderMarks.clear();
    tryCleanup([&] { removeChild(footer, branding); });
    branding = nullptr;
    versionLabel = updateLink = updatePercent = nullptr;
    versionMark = nullptr;
    updateBar = nullptr;
    footerState = 0;
    footerSpace = -1;
    tryCleanup([&] { removeChild(panel, overlay); });
    editors.clear();
    for (auto& edge : edges)
        tryCleanup([&] { removeChild(main, edge); });
    edges.clear();
    offsets.clear();
    slots.clear();
    folder.restore();
    folders.clearPreviews();
    appClicks.clear();
    cells.restore();
    compact.restore();
    narrow = false;
    dimensions.restore();
    general.restore();
    if (originalWidth > 0) {
        tryCleanup([&] { main.Width(originalWidth); });
        tryCleanup([&] { frame.MaxHeight(originalHeight); });
        tryCleanup([&] { main.UpdateLayout(); });
    }
    ++generation;
    dragging = false;
    pressed.clear();
    drag.clear();
    dragGroup = -1;
    activeFolder = nullptr;
    overlay = nullptr;

    ids.clear();
    writer.reset();
}

void Session::end() noexcept {
    if (currentSession.get() == this)
        currentSession.reset();
    tryCleanup([&] { timer.Stop(); });
    tryCleanup([&] { timer.Tick(tick); });
    teardown();
    // 确认已撤销界面改动。DLL 的加载引用由 Windows 持有。
    try {
        if (auto event = OpenEventW(EVENT_MODIFY_STATE, FALSE, teardownEventName(controller).c_str())) {
            SetEvent(event);
            CloseHandle(event);
        }
    } catch (...) {
    }
}

void Session::fail(HRESULT hr) noexcept {
    end();
    report(hr);
}

double Session::menuWidth() {
    // Only the pinned host is wider. The visible grid keeps the native side insets.
    return std::min(list.ActualWidth(), main.ActualWidth() - Layout::panelInset);
}

void Session::setup() {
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
    // 用激活通知唤醒布局，不拦截 Win 键，也不修改系统的弹出动画。
    if (auto window = CoreWindow::GetForCurrentThread()) {
        auto token = window.Activated(handler([](Session& s, auto, WindowActivatedEventArgs e) {
            if (e.WindowActivationState() == CoreWindowActivationState::Deactivated) {
                s.hideTileName();
                return;
            }
            if (s.side || !s.drag.empty() || s.transition.released || s.revealAt)
                return;
            s.phase = 0;
            s.warmupTicks = 4;
            s.timer.Interval(std::chrono::milliseconds(16));
        }));
        clean.push_back([window, token] { window.Activated(token); });
    }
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
    // 等到菜单可见再改尺寸会让系统先按默认宽高播放整段弹出动画。
    // 在首次测量磁贴前，用当前显示器的保存值完成一次隐藏布局。
    if (auto saved = state.screens.find(device);
        saved != state.screens.end() && screen.width > 0 && screen.height > 0) {
        resize(saved->second);
        frame.UpdateLayout();
    }
    report(S_OK);
}

} // namespace plusmenu::ui
