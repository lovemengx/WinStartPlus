#include <windows.h>
#include "../src/platform/cleanup.h"
#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>
#include "../src/storage/settings.h"
#include "../src/platform/window-targets.h"
#include "../src/platform/shortcuts.h"
#include <cassert>
#include <cstdio>
using namespace plusmenu;
static void testSharedTargets() {
    assert(processArgs(GetCurrentProcessId()) == launchArgs(GetCommandLineW()));
    assert(!processArgs(0));
    auto plain = launchArgs(L"shell.exe");
    auto first = launchArgs(LR"("C:\Test Tools\shell.exe" -File "A B.ps1")");
    auto second = launchArgs(LR"(shell.exe -File "C D.ps1")");
    assert(plain && plain->empty() && first && second && *first != *second);
    assert(first == launchArgs(LR"(app.exe   -File   "A B.ps1")"));
    assert(first != launchArgs(LR"(app.exe -File "a b.ps1")"));
    assert(first != launchArgs(LR"(app.exe -File "A B.ps1" "")"));

    WindowTargets pins;
    pins[L"plain"].path = L"shell.exe";
    pins[L"one"].path = L"SHELL.EXE";
    pins[L"two"].path = L"shell.exe";
    pins[L"single"].path = L"single.exe";
    int reads{};
    auto read = [&](const std::wstring& id) {
        ++reads;
        return std::make_shared<const LaunchArgs>(id == L"plain" ? *plain : id == L"one" ? *first : *second);
    };
    groupTargets(pins, read);
    groupTargets(pins, read);
    assert(reads == 3 && !pins.at(L"single").shared);
    OpenApps apps;
    WindowMatcher matcher(apps);
    for (DWORD pid = 1; pid <= 5; ++pid)
        apps.record(L"shell.exe", {reinterpret_cast<HWND>(UINT_PTR(pid)), pid});
    matcher.arguments = {
        {1, plain}, {2, first}, {3, second}, {4, std::nullopt}, {5, launchArgs(L"shell.exe -Other")}};
    auto find = [&](const Key& id) { return matcher.matches(id, pins.at(id)); };
    assert(find(L"plain").size() == 1 && find(L"plain")[0].pid == 1);
    auto direct = matcher.matches(L"SHELL.EXE", pins.at(L"plain"));
    assert(direct.size() == 1 && direct.front().pid == 1);
    auto unavailable = pins.at(L"one");
    unavailable.args.reset();
    assert(matcher.matches(L"one", unavailable).empty());
    assert(find(L"one").size() == 1 && find(L"one")[0].pid == 2);
    assert(find(L"two").size() == 1 && find(L"two")[0].pid == 3);
    apps.record(L"single.exe", {nullptr, 6});
    assert(find(L"single").size() == 1 && !matcher.arguments.contains(6));
    pins[L"duplicate"] = pins.at(L"two");
    groupTargets(pins, read);
    assert(find(L"two").empty() && find(L"duplicate").empty());
    apps.recordApp({nullptr, 7}, L"two", {L"", L"shell.exe"});
    assert(find(L"two").size() == 1 && find(L"two")[0].pid == 7);
    pins.erase(L"duplicate");
    pins.erase(L"plain");
    pins.erase(L"one");
    groupTargets(pins, read);
    assert(!pins.at(L"two").shared && find(L"two").size() == 6);

    pins.clear();
    const std::wstring explorer = LR"(C:\Windows\EXPLORER.EXE)";
    pins[L"one"].path = explorer;
    apps.record(explorer, {nullptr, 8});
    groupTargets(pins, read);
    assert(find(L"one").empty());
    pins[L"plain"].path = explorer;
    groupTargets(pins, read);
    assert(find(L"plain").size() == 1 && find(L"one").empty());
    apps.record(L"one", {nullptr, 9});
    assert(find(L"one").size() == 1 && find(L"one")[0].pid == 9);
}
void testResize(const wchar_t* file) {
    const Bounds screen{0, 0, 1920, 1032}, original{137, 70, 800, 880};
    for (int tile = Layout::minTile; tile <= Layout::maxTile; ++tile)
        for (int mask : {1, 2, 4, 8, 5, 6, 9, 10})
            for (int dx : {-3000, -381, -1, 0, 1, 381, 3000})
                for (int dy : {-3000, -551, -1, 0, 1, 551, 3000}) {
                    auto b = resizePanel(original, screen, mask, dx, dy, tile);
                    assert(b.width >= tile + 64 && b.height >= tile + 175 && b.left >= 0 && b.top >= 0);
                    assert(b.left + b.width <= screen.width && b.top + b.height <= screen.height);
                    if (!(mask & 1))
                        assert(b.left == original.left);
                    if (!(mask & 2))
                        assert(b.left + b.width == original.left + original.width);
                    if (!(mask & 4))
                        assert(b.top == original.top);
                    if (!(mask & 8))
                        assert(b.top + b.height == original.top + original.height);
                }
    auto fitted = fitPanel(original, {0, 0, 95, 130}, 56);
    assert(!fitted.left && !fitted.top && fitted.width == 95 && fitted.height == 130);
    Layout model;
    model.groups = {{L"first", false, {}},
                    {L"empty", false, {}},
                    {L"collapsed", true, {L"hidden"}},
                    {L"office", false, {L"a", L"b"}},
                    {L"", false, {L"moved", L"other"}, true}};
    for (int i = 0; i < 11; ++i)
        model.groups[0].items.push_back(std::to_wstring(i));
    model.move(L"moved", 3, 2);
    const auto office = model.groups[3].items;
    assert(office == std::vector<Key>({L"a", L"b", L"moved"}));
    model.tileSize = 56;
    assert(model.columnsForList(463 - Layout::panelInset) == 6);
    assert(model.columnsForList(464 - Layout::panelInset) == 7);
    assert(model.columnsForList(465 - Layout::panelInset) == 7);
    assert(model.measureWidth(1920) >= 1920 && model.measureWidth(800) >= 980);
    Layout many;
    many.groups[0].items.resize(55);
    assert(many.measureWidth(1024) >= 14 * 96 + Layout::panelInset);
    ResizeGuard guard;
    assert(guard.defer(true, 2000));
    guard.finish(2000);
    assert(guard.defer(false, 2599) && !guard.defer(false, 2600));
    for (int tile : {32, 56, 72, 96, 160}) {
        model.tileSize = tile;
        auto min = minimumPanel(tile);
        assert(model.columnsForList(min.width - Layout::panelInset) == 1);
        assert(model.tileSlot(4, 0, 1).top + tile + 139 <= min.height);
        const int distance = 1920 - min.width;
        for (int n = 0; n <= 2 * distance; ++n) {
            int width = min.width + std::abs(distance - n);
            auto cols = model.columnsForList(width - Layout::panelInset);
            int top = 4;
            for (auto& group : model.groups) {
                int bottom = top + model.groupHeight(group, cols);
                if (!group.collapsed)
                    for (int j = 0; j < int(group.items.size()); ++j) {
                        auto cell = model.tileSlot(top, j, cols, Layout::headerHeight(group));
                        assert(cell.left + cell.width <= width - Layout::panelInset &&
                               cell.top + cell.height <= bottom);
                        assert(cell.left == (j % cols) * (tile + 2));
                        assert(cell.top == top + Layout::headingHeight + j / cols * (tile + 2));
                    }
                top = bottom;
            }
            assert(model.groups[3].items == office);
        }
    }
    for (int width : {1180, 420, 480, 1180}) {
        model.screens[L"screen"] = {12, 30, width, 990};
        save(model, file);
        model = load(file);
        assert(model.groups[3].items == office && model.groups.back().items == std::vector<Key>{L"other"});
    }
}
// 只在 build 目录中模拟反复缩放、拖入已有文件夹、移出和重新读取配置。
void testRepeatedChanges(const wchar_t* file) {
    Layout state;
    state.groups = {{L"系统", false, {L"A", L"folder@1", L"B"}},
                    {L"空组", false, {}},
                    {L"办公", false, {L"C", L"D"}},
                    {L"", false, {}, true}};
    const std::vector<Key> pins{L"A", L"folder@1", L"B", L"C", L"D"};
    state.folderOrder = {L"folder@1"};
    for (int cycle = 0; cycle < 100; ++cycle) {
        state.tileSize = cycle % 2 ? Layout::minTile : Layout::maxTile;
        state.locked = cycle % 2 == 0;
        state.showLabels = cycle % 3 != 0;
        auto width = cycle % 2 ? minimumPanel(state.tile()).width : 1440;
        state.screens[L"screen"] = {0, 0, width, minimumPanel(state.tile()).height};
        assert(state.reconcile({L"A", L"folder@1", L"B", L"C"}));
        assert(state.groups[0].items == std::vector<Key>({L"A", L"folder@1", L"B"}));
        assert(state.groups[2].items == std::vector<Key>{L"C"});
        assert(state.reconcile(pins));
        assert(state.groups.back().items == std::vector<Key>{L"D"});
        state.move(L"D", 2, 1);
        state.moveGroup(2, 0);
        save(state, file);
        state = load(file);
        assert(!state.reconcile(pins));
        assert(state.groups[0].title == L"办公");
        assert(state.groups[0].items == std::vector<Key>({L"C", L"D"}));
        assert(state.groups[2].items.empty() && state.groups.back().items.empty());
        assert(state.locked == (cycle % 2 == 0));
        assert(state.screens.at(L"screen").width == width && state.showLabels == (cycle % 3 != 0));
        state.moveGroup(0, 2);
    }
}
void testDropTargets();
void testPinSync();
void testAppMenu();
void testUpdates();
void testDllCache();
void testStartup();
int main() {
    testAppMenu();
    testStartup();
    testDllCache();
    testDropTargets();
    testPinSync();
    FolderTransition transition;
    assert(!transition.waiting(1000));
    transition.fromFolder = true;
    transition.finish(1010);
    assert(!transition.fromFolder && transition.waiting(1300));
    transition.finish(1300);
    assert(transition.released == 1010);
    transition.lastChange = 1350;
    assert(transition.waiting(1410) && !transition.waiting(1450));
    transition.lastChange = 2090;
    assert(!transition.waiting(2110));
    Layout l;
    l.reconcile({L"1", L"2", L"3", L"4"});
    l.add(L"收藏");
    l.add(L"办公");
    l.move(L"1", 0, 0);
    l.move(L"3", 0, 1);
    l.move(L"2", 1, 0);
    l.move(L"1", 0, 2);
    assert(l.groups[0].items[0] == L"3");
    l.moveGroup(1, 0);
    assert(l.groups[0].title == L"办公");
    l.remove(0);
    assert(l.groups.back().items.size() == 2);
    l.reconcile({L"1", L"2", L"4"});
    l.reconcile({L"1", L"2", L"3", L"4", L"5", L"5"});
    assert(l.groups.front().items.size() == 1 && l.groups.back().items.size() == 4);
    assert(l.groups.back().items[2] == L"3" && l.groups.back().items[3] == L"5");
    assert(l.columns(836) == 7);
    for (int side : {96, 72, 120}) {
        l.tileSize = side;
        l.scale = side == 96 ? 32 : side == 72 ? 24 : 48;
        assert(l.tile() == side && l.pitch() == side + 2 && l.row() == side + 2);
        assert(l.columnsForList(3 * side + 4) == 3);
        assert(l.columnsForList(3 * side + 3) == 2);
        Group g{L"test", false, {L"1", L"2", L"3"}};
        assert(l.groupHeight(g, 3) == 32 + side + 2);
        assert(l.groupHeight(g, 2) == 32 + 2 * (side + 2));
        g.collapsed = true;
        assert(l.groupHeight(g, 2) == 34 && l.groupHeight(Group{}, 2) == 34);
    }
    l.scale = 24;
    l.tileSize = 72;
    assert(l.scale == 24 && l.columns(836) == 10);
    l.scale = 48;
    l.tileSize = 120;
    assert(l.scale == 48 && l.columns(836) == 6);
    l.scale = 32;
    l.tileSize = 96;
    assert(l.scale == 32 && l.columns(30) == 1);
    winrt::init_apartment();
    plusmenu::ScopeExit apartment([] { winrt::uninit_apartment(); });
    ShortcutQueue shortcuts;
    assert(!shortcuts.request(99, 0));
    assert(shortcuts.request(LPARAM(Shortcut::devices), 0));
    assert(!shortcuts.request(LPARAM(Shortcut::devices), 20));
    assert(!shortcuts.request(LPARAM(Shortcut::settings), 30));
    assert(shortcuts.take() == Shortcut::devices);
    assert(shortcuts.take() == Shortcut::none);
    assert(!shortcuts.request(LPARAM(Shortcut::devices), 240));
    assert(shortcuts.request(LPARAM(Shortcut::settings), 1500));
    assert(shortcuts.take() == Shortcut::settings);
    MONITORINFO primary{}, left{};
    primary.rcMonitor = {0, 0, 1920, 1080};
    primary.rcWork = {0, 0, 1920, 1032};
    left.rcMonitor = {-1280, 0, 0, 800};
    left.rcWork = {-1280, 40, 0, 800};
    auto rect = AppWindow::relocated({100, 80, 600, 480}, primary, left, false);
    assert(rect.left == -1180 && rect.top == 80 && rect.right == -680 && rect.bottom == 480);
    rect = AppWindow::relocated({0, 0, 1800, 1000}, primary, left, true);
    assert(EqualRect(&rect, &left.rcWork));
    testSharedTargets();
    OpenApps open;
    open.record(L"Vendor.App_123!Main", {});
    open.record(LR"(C:\Tools\App.exe)", {});
    assert(open.matches(L"vendor.app_123!main", L"").size() == 1);
    assert(open.matches(L"Tools.App", LR"(c:\tools\APP.exe)").size() == 1);
    assert(open.matches(L"Vendor.App_123!Other", LR"(D:\Tools\App.exe)").empty());
    assert(open.matches(L"", L"App.exe").empty());
    testUpdates();
    l.screens[L"screen"] = {11, 12, 614, 532};
    l.groups.front().collapsed = true;
    const auto file = L"build/layout-test.json";
    {
        Layout mixed;
        mixed.add(L"Office");
        mixed.groups.front().items = {L"tile-W~A", L"tile-W~C"};
        auto b = newLocalKey();
        assert(mixed.addLocal(b, {L"Vendor!Notes", L"Notes"}, 0, 1));
        assert(!mixed.addLocal(newLocalKey(), {L"vendor!NOTES", L"Other"}, 0, 2));
        mixed.runAsAdmin.insert(b);
        assert(!mixed.reconcile({L"tile-W~C", L"tile-W~A"}));
        save(mixed, file);
        auto reloaded = load(file);
        assert(reloaded.localApps.at(b).id == L"Vendor!Notes");
        assert(reloaded.groups.front().items == mixed.groups.front().items);
        assert(reloaded.reconcile({L"tile-W~C", L"tile-W~A", L"tile-P~vendor!Notes"}));
        assert(reloaded.localApps.empty() && reloaded.groups.front().items[1] == L"tile-P~vendor!Notes");
        assert(reloaded.runAsAdmin.contains(L"tile-P~vendor!Notes"));
        assert(reloaded.reconcile({L"tile-W~A", L"tile-W~C"}));
        assert(!reloaded.hasApp(L"Vendor!Notes"));
        assert(mixed.eraseLocal(b) && !mixed.runAsAdmin.contains(b));
        fs::remove(file);
    }
    {
        Layout initial;
        initial.initializeFirstUse(L"display", {});
        assert(initial.screens.empty());
        initial.initializeFirstUse(L"display", {0, 0, 1920, 1032});
        save(initial, file);
        auto restored = load(file);
        assert(restored.iconSize() == 32 && restored.tile() == 56 && !restored.showLabels);
        auto panel = restored.screens.at(L"display");
        assert(panel.left == 12 && panel.top == 30 && panel.width == 702 && panel.height == 990);
        restored.tileSize = 80;
        restored.showLabels = true;
        restored.initializeFirstUse(L"display", {0, 0, 600, 720});
        assert(restored.tile() == 80 && restored.showLabels && restored.screens.at(L"display").width == 702);
        Layout smallScreen;
        smallScreen.initializeFirstUse(L"display", {0, 0, 600, 720});
        panel = smallScreen.screens.at(L"display");
        assert(panel.left == 0 && panel.top == 0 && panel.width == 600 && panel.height == 720);
    }
    testResize(file);
    testRepeatedChanges(file);
    Layout full;
    full.scale = 24;
    full.tileSize = 72;
    full.add(L"系统软件");
    for (int i = 0; i < 10; ++i)
        full.groups[0].items.push_back(std::to_wstring(i));
    full.groups[1].items = {L"new"};
    assert(full.rowGap(790, 0, 10, 10) == 10);
    assert(full.rowGap(9 * 74 + 36, 0, 10, 10) == 9);
    assert(full.rowGap(9 * 74 + 60, 0, 10, 10) == 10);
    assert(full.rowGap(9 * 74 + 5, 0, 10, 10) == 9);
    auto projected = full;
    projected.move(L"new", 0, full.rowGap(790, 0, 10, 10));
    assert(full.groups[0].items.size() == 10 && projected.groups[0].items.at(10) == L"new");
    assert(projected.groupHeight(projected.groups[0], 10) == 32 + 2 * 74);
    assert(full.rowGap(790, 0, 10, 11) == 10 && full.rowGap(790, 1, 10, 11) == 11);
    projected.move(L"0", 0, 10);
    assert(projected.groups[0].items[9] == L"0" && projected.groups[0].items[10] == L"new");
    full.previewScale = 48;
    full.previewTile = 120;
    full.showLabels = false;
    assert(full.tile() == 120);
    save(full, file);
    auto committed = load(file);
    assert(committed.tile() == 72 && !committed.showLabels && !committed.previewScale);
    Layout compact;
    compact.tileSize = 1;
    compact.runAsAdmin.insert(L"tile-W~Example");
    save(compact, file);
    compact = load(file);
    assert(compact.tile() == 32 && compact.iconSize() == 12);
    assert(compact.runAsAdmin.contains(L"tile-W~Example") && !compact.runAsAdmin.contains(L"tile-W~Other"));
    compact.runAsAdmin.clear();
    save(compact, file);
    assert(load(file).runAsAdmin.empty());
    Layout sizing;
    for (bool text : {true, false})
        for (int tile = Layout::minTile; tile <= Layout::maxTile; ++tile)
            for (int icon = Layout::minIcon; icon <= Layout::maxIcon; ++icon) {
                sizing.scale = icon;
                sizing.tileSize = tile;
                sizing.showLabels = text;
                assert(sizing.tile() == tile && sizing.iconSize() <= icon);
                assert(sizing.iconTop() >= 4);
                assert(sizing.labelWidth(false) == tile - 2 * sizing.labelInset());
                assert(sizing.adminBadgeSize() >= 7 && sizing.adminBadgeSize() <= 11);
                assert(sizing.labelWidth(true) >= 20);
                assert(sizing.labelInset() + sizing.labelWidth(true) < tile - sizing.adminBadgeSize() - 1);
                auto larger = sizing;
                larger.tileSize++;
                assert(larger.iconSize() >= sizing.iconSize());
                for (int i = 0; i < 9; ++i) {
                    auto b = sizing.folderSlot(i);
                    assert(b.left >= 3 && b.top >= 3 && b.width == b.height && b.width > 0);
                    assert(b.left + b.width <= tile - 3 &&
                           b.top + b.height <= tile - (text ? sizing.labelHeight() + 3 : 3));
                    assert(b.left == sizing.folderSlot(i % 3).left);
                    assert(b.top == sizing.folderSlot(i / 3 * 3).top);
                    if (i % 3)
                        assert(b.left > sizing.folderSlot(i - 1).left + b.width);
                    if (i >= 3)
                        assert(b.top > sizing.folderSlot(i - 3).top + b.height);
                }
                assert(sizing.iconTop() + sizing.iconSize() <= tile - (text ? sizing.labelHeight() + 2 : 4));
            }
    sizing.scale = 61;
    sizing.tileSize = 57;
    sizing.showLabels = true;
    save(sizing, file);
    auto constrained = load(file);
    assert(constrained.iconSize() == 29 && constrained.tile() == 57);
    constrained.tileSize = 130;
    assert(constrained.iconSize() == 61);
    Layout merge;
    merge.groups = {
        {L"src", false, {L"1", L"2"}}, {L"dst", false, {L"3", L"4", L"5"}}, {L"", false, {L"6"}, true}};
    const std::vector<Key> merged{L"1", L"3", L"folder@1", L"5", L"6"};
    assert(merge.reconcile(merged));
    assert(merge.groups[0].items == std::vector<Key>({L"1"}));
    assert(merge.groups[1].items == std::vector<Key>({L"3", L"folder@1", L"5"}));
    assert(merge.groups[2].items == std::vector<Key>({L"6"}));
    auto existing = merge;
    assert(existing.reconcile({L"3", L"folder@1", L"5", L"6"}));
    assert(existing.groups[0].items.empty());
    assert(existing.groups[1].items == merge.groups[1].items && existing.folderOrder == merge.folderOrder);
    save(merge, file);
    auto reload = load(file);
    assert(!reload.reconcile(merged) && reload.folderOrder == merge.folderOrder);
    assert(reload.reconcile({L"1", L"folder@1", L"5", L"6"}));
    assert(reload.groups[1].items == std::vector<Key>({L"folder@1", L"5"}));
    save(l, file);
    const auto copy = load(file);
    assert(copy.groups.front().title == L"收藏" && copy.groups.front().collapsed &&
           copy.groups.back().items == l.groups.back().items);
    assert(copy.screens.at(L"screen").height == 532);
    Layout seeded;
    assert(!seeded.createDefaultGroup(L"默认分组"));
    seeded.reconcile({L"folder@1", L"A", L"B"});
    assert(seeded.createDefaultGroup(L"默认分组"));
    assert(!seeded.createDefaultGroup(L"默认分组"));
    assert(seeded.groupCount() == 1 && seeded.groups[0].title == L"默认分组");
    assert(seeded.groups[0].items == std::vector<Key>{L"A"});
    assert(seeded.groups.back().items == std::vector<Key>({L"folder@1", L"B"}));
    save(seeded, file);
    auto restored = load(file);
    assert(!restored.reconcile({L"folder@1", L"A", L"B"}));
    assert(restored.groups[0].items == seeded.groups[0].items);
    Layout single;
    single.reconcile({L"A"});
    assert(single.createDefaultGroup(L"Default group"));
    assert(single.groups.back().items.empty() && Layout::headerHeight(single.groups.back()) == 0);
    Layout firstRun;
    assert(firstRun.creationBand(0, 4) == std::make_pair(0, 0));
    firstRun.reconcile({L"A", L"B"});
    auto [begin, end] = firstRun.creationBand(0, 4);
    assert(begin == 0 && end == 36);
    assert(firstRun.split(L"A", 0));
    save(firstRun, file);
    firstRun = load(file);
    assert(firstRun.groupCount() == 1 && firstRun.groups.front().items == std::vector<Key>{L"A"});
    assert(firstRun.groups.back().items == std::vector<Key>{L"B"});
    assert(firstRun.creationBand(0, 4) == std::make_pair(0, 0));
    assert(firstRun.creationBand(1, 136) == std::make_pair(128, 168));
    firstRun.remove(0);
    assert(firstRun.creationBand(0, 4) == std::make_pair(0, 36));
    Layout cleanup;
    cleanup.reconcile({L"A", L"B"});
    cleanup.add(L"Named");
    assert(cleanup.split(L"A", 0));
    assert(!cleanup.pruneEmptyGroups()); // An unnamed group with a tile and a named empty group.
    cleanup.move(L"A", 1, 0);
    assert(cleanup.pruneEmptyGroups());
    assert(cleanup.groupCount() == 1 && cleanup.groups[0].title == L"Named" &&
           cleanup.groups[0].items == std::vector<Key>{L"A"});
    cleanup.move(L"A", cleanup.groupCount(), 0);
    assert(!cleanup.pruneEmptyGroups());
    cleanup.groups[0].title.clear();
    assert(cleanup.pruneEmptyGroups() && !cleanup.groupCount());
    assert(cleanup.groups.back().items == std::vector<Key>({L"A", L"B"}));
    assert(cleanup.split(L"A", 0) && cleanup.split(L"A", 1));
    assert(cleanup.pruneEmptyGroups() && cleanup.groupCount() == 1);
    assert(cleanup.reconcile({}));
    cleanup.add(L"  \t");
    cleanup.groups[0].collapsed = true;
    save(cleanup, file);
    auto legacyEmpty = load(file);
    assert(legacyEmpty.pruneEmptyGroups() && !legacyEmpty.groupCount());
    assert(legacyEmpty.groups.back().unassigned && !legacyEmpty.pruneEmptyGroups());
    save(legacyEmpty, file);
    assert(load(file).groupCount() == 0);
    Layout custom;
    custom.reconcile({L"A", L"B", L"C", L"D"});
    assert(custom.split(L"A", 0) && custom.split(L"B", 0));
    assert(!custom.split(L"missing", 0) && custom.groups.size() == 3);
    custom.reorderAtGap(0, 3);
    assert(custom.groups[1].items[0] == L"B");
    save(custom, file);
    auto result = load(file);
    assert(result.groupCount() == 2 && result.groups[0].title.empty());
    assert(result.groups[0].items[0] == L"A" && result.groups[1].items[0] == L"B");
    assert(result.groups.back().items == std::vector<Key>({L"C", L"D"}));
    result.reorderAtGap(1, 0);
    assert(result.groups.front().items[0] == L"B");
    result.remove(0);
    assert(result.groups.back().items.back() == L"B");

    std::ofstream(file)
        << R"({"monitors":[],"groups":[{"name":"first","items":["A"]},{"name":"middle","collapsed":true,"items":["B"]},{"name":"renamed","ungrouped":true,"items":["C"]}]})";
    auto reorder = load(file);
    assert(reorder.groupCount() == 3 && reorder.groups[2].title == L"renamed");
    assert(reorder.groupHeight(reorder.groups.back(), 2) == 0);
    for (size_t from = 0; from < 3; ++from)
        for (size_t gap = 0; gap <= 3; ++gap) {
            auto moved = reorder;
            moved.reorderAtGap(from, gap);
            auto dest = gap > from ? gap - 1 : gap;
            assert(moved.groups[dest].title == reorder.groups[from].title);
            save(moved, file);
            auto reopened = load(file);
            assert(reopened.groupCount() == 3);
            for (size_t i = 0; i < 3; i++) {
                assert(reopened.groups[i].items == moved.groups[i].items);
                assert(reopened.groups[i].collapsed == moved.groups[i].collapsed);
                assert(!reopened.groups[i].unassigned);
            }
            assert(reopened.reconcile({L"A", L"B", L"C", L"new"}));
            assert(reopened.groups.back().items == std::vector<Key>{L"new"});
            assert(reopened.groupHeight(reopened.groups.back(), 3) == Layout::headingHeight + reopened.row());
            reopened.move(L"new", 1, 0);
            assert(reopened.groupHeight(reopened.groups.back(), 3) == 0);
        }
    reorder.reorderAtGap(2, 0);
    reorder.remove(0);
    reorder.remove(1);
    reorder.remove(0);
    assert(reorder.groupCount() == 0);
    assert(reorder.groups.back().items == std::vector<Key>({L"C", L"B", L"A"}));
    assert(!reorder.groups.back().collapsed);
    assert(!reorder.reconcile({L"A", L"B", L"C"}));
    save(reorder, file);
    assert(load(file).groups.back().items == reorder.groups.back().items);
    std::ofstream(file)
        << R"({"iconSize":48,"groups":[{"name":"Legacy","items":["1"]},{"name":"","items":["2"]}],"monitors":[]})";
    auto old = load(file);
    assert(old.runAsAdmin.empty());
    assert(!old.locked && old.showLabels && old.tile() == 120 && old.iconSize() == 48);
    assert(old.groups.size() == 2 && old.groups.front().title == L"Legacy" &&
           old.groups.back().items[0] == L"2");
    puts("App menu, updates, startup, DLL cache, grid, drop, resize, pin sync, migration, persistence and "
         "100 model "
         "round trips passed");
}
