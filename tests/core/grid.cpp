#include "../../src/core/grid.h"
#include "../../src/core/footer.h"
#include "../../src/core/app-menu.h"
#include "../../src/core/pin-sync.h"
#include "../../src/core/window-dots.h"
#include <cassert>

using namespace plusmenu;
static void testWindowDots() {
    Layout layout;
    for (int tile = Layout::minTile; tile <= Layout::maxTile; ++tile) {
        layout.tileSize = tile;
        assert(WindowDots(0, tile).width() == 0);
        for (int count = 1; count <= 8; ++count) {
            WindowDots dots(count, tile);
            assert(dots.count == std::min(count, 3));
            assert(dots.pitch > dots.diameter && dots.diameter >= 2);
            assert(dots.width() == (tile < 36 ? 14 : 19));
            assert(dots.lineWidth() == (count == 1 ? dots.width() : count == 2 ? (tile < 36 ? 8 : 11) : 0));
            assert(dots.circles() == (count == 1 ? 0 : count == 2 ? 1 : 3));
            assert(dots.pitch - dots.diameter == (tile < 36 ? 4 : 5));
            assert(dots.width() + 2 * (layout.adminBadgeSize() + 1) <= tile);
        }
    }
    assert(WindowDots(0, 56).circles() == 0 && WindowDots(0, 56).lineWidth() == 0);
}
void testAppMenu() {
    testWindowDots();
    using namespace appmenu;
    assert(menuOrigin(801, 228, 861) == 621);
    assert(menuOrigin(42, 228, 861) == 42);
    assert(menuOrigin(-12, 228, 861) == 12);
    assert(menuOrigin(144, 300, 180) == 0);
    assert(menuOrigin(330.5, 220.5, 550.75) == 318.25);
    assert(menuOrigin(30, 228, 238) == 5);
    Selection selected;
    int index = 0;
    for (auto text : {L"移到前面", L"从“开始”屏幕取消固定", L"卸载", L"固定到任务栏", L"打开文件位置",
                      L"应用设置", L"以管理员身份运行", L"卸载", L"新建窗口"})
        selected.add(identify(text).action, index++);
    assert((selected.rows() == std::vector<int>{6, -1, 4, -1, 3, 1, -1, 2}));
    selected.add(Target, 9);
    assert((selected.rows() == std::vector<int>{6, -1, 9, 4, -1, 3, 1, -1, 2}));
    assert(hasTarget(L"tile-W~Example.App", true));
    assert(hasTarget(L"tile-W~C:\\Program Files\\Example.exe", false));
    assert(!hasTarget(L"tile-W~", true) && !hasTarget(L"tile-P~Store", false));
    assert(!hasTarget(L"folder@1", true));
    assert(identify(L"Open file location").label == L"Open shortcut location");
    assert(identify(L"打开文件位置").label == L"打开图标所在位置");
    assert(identify(L"固定到任务栏").label == L"将其固定到任务栏");
    assert(identify(L"卸载").label == L"卸载软件");
    assert(identify(L"从任务栏取消固定").action == Taskbar);
    assert(identify(L"Unpin from taskbar").label == L"Unpin from taskbar");
    assert(identify(L"Unpin from Start").action == Start);
    for (unsigned mask = 0; mask < (1u << Count); ++mask) {
        Selection available;
        for (int i = Count - 1; i >= 0; --i)
            if (mask & (1u << i))
                available.add(Action(i), i);
        auto rows = available.rows();
        int previous = -1;
        bool separator = false;
        unsigned seen = 0;
        for (auto row : rows) {
            if (row < 0) {
                assert(previous >= 0 && !separator);
                separator = true;
                continue;
            }
            assert(row > previous);
            bool sameGroup = (previous == Target && row == Shortcut) || (previous == Taskbar && row == Start);
            assert(separator == (previous >= 0 && !sameGroup));
            seen |= 1u << row;
            previous = row;
            separator = false;
        }
        assert(!separator && seen == mask);
    }
}
// 以默认尺寸铺满四组，每组三行。遍历所有不同的起点和目标，覆盖跨组换行。
static void testDrawerPreview() {
    auto equal = [](Bounds a, Bounds b) {
        return a.left == b.left && a.top == b.top && a.width == b.width && a.height == b.height;
    };
    Layout state;
    state.add(L"Target");
    state.add(L"Source");
    state.groups[1].items = {L"drag"};
    for (int cols : {1, 2, 5, 11}) {
        for (int n = 1; n <= 2 * cols; ++n) {
            auto& items = state.groups[0].items;
            items.clear();
            for (int i = 0; i < n; ++i)
                items.push_back(std::to_wstring(i));
            GridPlan plan(state, cols);
            for (int gap = 0; gap <= n; ++gap) {
                auto cross = plan.preview(state, L"drag", 0, gap, cols);
                auto drawer = plan.preview(state, {}, 0, gap, cols);
                assert(equal(cross.marker, drawer.marker));
                assert(drawer.marker.width > 0 && drawer.marker.height > 0);
                assert(drawer.neighbors.size() == cross.neighbors.size());
                assert(drawer.neighbors.size() == (n % cols ? size_t(n) : 0));
                for (size_t i = 0; i < drawer.neighbors.size(); ++i) {
                    auto& [key, slot] = drawer.neighbors[i];
                    assert(key == items[i] && equal(slot, cross.neighbors[i].second));
                    assert(equal(slot, state.tileSlot(plan.starts[0], int(i) + (int(i) >= gap), cols)));
                }
                assert(items.size() == size_t(n) && state.localApps.empty());
            }
        }
    }
}
static void testVisibleReorders() {
    Layout layout;
    layout.initializeFirstUse(L"display", {0, 0, 1920, 1032});
    const int columns = layout.columns(layout.screens.at(L"display").width);
    assert(columns == 11);
    const int count = columns * 3;
    for (int g = 0; g < 4; ++g) {
        layout.add(std::to_wstring(g));
        for (int i = 0; i < count; ++i)
            layout.groups[g].items.push_back(std::to_wstring(g * count + i));
    }
    const GridPlan plan(layout, columns);
    for (int from = 0; from < 4 * count; ++from) {
        const auto& key = layout.groups[from / count].items[from % count];
        for (int to = 0; to < 4 * count; ++to) {
            if (from == to)
                continue;
            const size_t src = from / count, dst = to / count;
            const auto slot = layout.tileSlot(plan.starts[dst], to % count, columns);
            const bool right = from < to;
            auto drop = plan.hitTest(layout, columns, slot.left + (right ? slot.width - 4 : 4),
                                     slot.top + slot.height / 2);
            assert(drop.kind == DropKind::Insert && drop.group == dst &&
                   drop.gap == size_t(to % count + right));
            auto preview = plan.preview(layout, key, dst, drop.gap, columns);
            auto result = layout;
            result.move(key, dst, drop.gap);
            const auto& moved = result.groups[dst].items;
            assert(moved[to % count + (src != dst && right)] == key);
            if (src == dst) {
                assert(preview.marker.left == slot.left && preview.marker.top == slot.top);
                assert(preview.neighbors.size() == size_t(count - 1));
            } else {
                assert(preview.neighbors.empty());
                assert(result.groups[src].items.size() == size_t(count - 1));
                assert(moved.size() == size_t(count + 1));
            }
            const GridPlan updated(result, columns);
            for (size_t g = 0; g < layout.groupCount(); ++g) {
                if (g != src && g != dst)
                    assert(result.groups[g].items == layout.groups[g].items);
                assert(updated.starts[g] == plan.starts[g] + (src != dst && g > dst ? layout.row() : 0));
            }
        }
    }
}

void testDropTargets() {
    testDrawerPreview();
    testVisibleReorders();
    for (int width = 96; width <= 1024; ++width) {
        for (bool update : {false, true}) {
            FooterLayout footer(width, 96, 60, width < 380, update);
            int occupied = footer.space + (footer.buttons ? 2 * FooterLayout::buttonWidth : 0);
            assert(occupied <= std::max(0, width - 156));
            if (update && width >= 284)
                assert(footer.space >= 128);
            if (width >= 380) {
                assert(footer.buttons && footer.centered == width - 280);
                assert((width - footer.centered) / 2 >= 96);
                assert((width - footer.centered) / 2 >= 60 + FooterLayout::pairWidth);
            }
            if (!update)
                assert(footer.space == footer.centered);
        }
    }
    FooterLayout regular(648, 146, 0, false, false);
    assert(regular.buttons && regular.centered == 356 && regular.rightRoom == 244);
    FooterLayout compact(110, 92, 0, true, false);
    assert(!compact.buttons && !compact.space);
    GridPlan dragPlan;
    dragPlan.starts = {4, 96, 132, 224}; // A full group, a collapsed group and another full group.
    assert(dragPlan.groupDropGap(2, 99, 4, 100) == 0);
    assert(dragPlan.groupDropGap(2, 0, 95, 100) == 1);
    assert(dragPlan.groupDropGap(0, 50, 132, 100) == 2);
    assert(dragPlan.groupDropGap(0, 50, 223, 100) == 3);
    for (int y : {-1, 4, 96, 170, 256, 500})
        assert(dragPlan.groupDropGap(0, 50, y, 100) == -1);
    for (int x : {-1, 100, 150})
        assert(dragPlan.groupDropGap(2, x, 4, 100) == -1);
    assert(dragPlan.groupShift(2, 2, 0) == -128);
    assert(dragPlan.groupShift(1, 2, 0) == 92);
    assert(dragPlan.groupShift(0, 0, 3) == 128);
    assert(dragPlan.groupShift(1, 0, 3) == -92);
    assert(dragPlan.groupShift(0, 0, -1) == 0);
    for (int tile = Layout::minTile; tile <= Layout::maxTile; ++tile) {
        Layout layout;
        layout.tileSize = tile;
        assert(layout.pitch() == tile + 2 && layout.row() == layout.pitch());
        for (int cols = 2; cols <= 32; ++cols) {
            const int exact = cols * tile + (cols - 1) * 2;
            assert(layout.columnsForList(exact - 1) == cols - 1);
            assert(layout.columnsForList(exact) == cols);
            assert(layout.tileSlot(0, cols - 1, cols).left + tile == exact);
            assert(layout.tileSlot(0, cols, cols).top == Layout::headingHeight + tile + 2);
        }
        layout.reconcile({L"A", L"B", L"C", L"D"});
        const GridPlan first(layout, 1);
        assert(first.hitTest(layout, 1, 1, 12).kind == DropKind::NewGroup);
        assert(first.hitTest(layout, 1, tile / 2, 35).kind == DropKind::NewGroup);
        assert(first.hitTest(layout, 1, tile / 2, 36).kind == DropKind::Insert);
        layout.split(L"A", 0);
        layout.move(L"B", 0, 1);
        layout.split(L"C", 1);
        const GridPlan full(layout, 2);
        auto hint = full.hitTest(layout, 2, tile / 2, full.starts.back() + 20);
        assert(hint.kind == DropKind::NewGroup && hint.group == layout.groupCount());
        assert(full.hitTest(layout, 2, tile / 2, full.starts.back() + 32).kind == DropKind::Insert);
        int y = full.starts[0] + Layout::headingHeight + tile / 2;
        assert(full.hitTest(layout, 2, 0, y).gap == 0);
        // 所有尺寸（含奇数）逐像素覆盖两块磁贴及其间距，中央不再留空。
        for (int x = 0; x < 2 * layout.pitch(); ++x) {
            auto target = full.hitTest(layout, 2, x, y);
            assert(target.kind == DropKind::Insert && target.group == 0);
            assert(target.gap == size_t(x / layout.pitch() + (x % layout.pitch() > tile / 2)));
        }
        auto moved = layout;
        auto center = full.hitTest(moved, 2, tile / 2, y);
        moved.move(L"B", center.group, center.gap);
        assert(moved.groups[0].items == std::vector<Key>({L"B", L"A"}));
        moved.move(L"C", center.group, center.gap);
        assert(moved.groups[0].items == std::vector<Key>({L"C", L"B", L"A"}));
        assert(moved.folderOrder.empty());
        auto tail = full.hitTest(layout, 2, layout.pitch() * 2 - 1, y);
        assert(tail.kind == DropKind::Insert && tail.group == 0 && tail.gap == 2);
        auto over = full.preview(layout, L"D", 0, tail.gap, 2);
        assert(over.marker.height == Layout::rowGapSize &&
               over.marker.top + over.marker.height == full.starts[1]);
        assert(over.neighbors.empty() && layout.groups[0].items.size() == 2);
        auto reorder = full.preview(layout, L"A", 0, 2, 2);
        assert(reorder.neighbors.size() == 1 && reorder.neighbors.front().first == L"B");
        assert(reorder.marker.left == layout.pitch() && reorder.neighbors.front().second.left == 0);
        assert(full.hitTest(layout, 2, 0, full.starts[1]).kind == DropKind::NewGroup);
        layout.move(L"D", tail.group, tail.gap);
        const GridPlan wrapped(layout, 2);
        assert(wrapped.starts[1] == full.starts[1] + layout.row());
        assert(wrapped.bottom == wrapped.starts.back());
        assert(wrapped.hitTest(layout, 2, 0, wrapped.bottom).kind == DropKind::NewGroup);
        assert(wrapped.hitTest(layout, 2, 0, -1).kind == DropKind::Ignore);
        layout.remove(1);
        layout.remove(0);
        assert(GridPlan(layout, 1).hitTest(layout, 1, 0, 12).kind == DropKind::NewGroup);
    }
}
void testPinSync() {
    PinSync sync;
    FolderTransition transition;
    const std::vector<Key> pins{L"A", L"B"};
    assert(!sync.ready(pins, {}, transition, 100));
    assert(sync.ready(pins, pins, transition, 120));
    sync.clear();
    assert(!sync.ready(pins, {L"B"}, transition, 140));
    assert(sync.ready(pins, {L"B"}, transition, 160));
    sync.clear();
    const std::vector<Key> page(16, L"page");
    assert(!sync.ready({}, page, transition, 200));
    assert(sync.ready({}, page, transition, 216));
    assert(!sync.confirmCount(27, 16, 216));
    assert(!sync.confirmCount(27, 16, 849));
    assert(sync.confirmCount(27, 16, 850));
    assert(sync.confirmCount(27, 27, 216));
    assert(!sync.ready({}, pins, transition, 900));
    assert(!sync.confirmCount(27, 2, 920));
    sync.clear();
    transition.finish(1000);
    assert(!sync.ready(pins, {}, transition, 1100));
    assert(!sync.ready(pins, {L"folder@1"}, transition, 1360));
    assert(!sync.ready(pins, {L"folder@1"}, transition, 1459));
    assert(sync.ready(pins, {L"folder@1"}, transition, 1460));
}
