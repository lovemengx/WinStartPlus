#include "../../src/core/grid.h"
#include "../../src/core/footer.h"
#include "../../src/core/app-menu.h"
#include "../../src/core/pin-sync.h"
#include <cassert>

using namespace plusmenu;
void testAppMenu() {
    using namespace appmenu;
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
void testDropTargets() {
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
    // 实测回归：第 25 个系统应用被移到了第二组第一列，不能落在第 23 个应用上。
    NativeDropGrid native(11, 1920);
    assert(native.isNeighborShift(-96, 0));
    assert(native.isNeighborShift(960, -84));
    assert(native.isNeighborShift(-960, 84));
    assert(!native.isNeighborShift(95, 60));
    assert(!native.isNeighborShift(0, 0));
    assert(native.centerX(24) == 240 && native.centerY(24) == 210);
    assert(native.centerX(22) == 48 && native.centerY(22) == 210);
    for (int width : {0, 56, 120, 721, 980, 1920, 3840}) {
        NativeDropGrid grid(32, width);
        for (int index = 0; index < 100; index++) {
            int col = grid.centerX(index) / grid.width, row = grid.centerY(index) / grid.height;
            assert(row * grid.columns + col == index);
            assert(grid.centerX(index) < std::max(width, grid.width));
        }
    }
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
        assert(first.hitTest(layout, 1, tile / 2, 36).kind == DropKind::NativeFolder);
        layout.split(L"A", 0);
        layout.move(L"B", 0, 1);
        layout.split(L"C", 1);
        const GridPlan full(layout, 2);
        auto hint = full.hitTest(layout, 2, tile / 2, full.starts.back() + 20);
        assert(hint.kind == DropKind::NewGroup && hint.group == layout.groupCount());
        assert(full.hitTest(layout, 2, tile / 2, full.starts.back() + 32).kind == DropKind::NativeFolder);
        int y = full.starts[0] + Layout::headingHeight + tile / 2;
        assert(full.hitTest(layout, 2, 0, y).gap == 0);
        assert(full.hitTest(layout, 2, tile / 2, y).kind == DropKind::NativeFolder);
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
    assert(PinSync::waitingForFolder({}, L"B", 749, false));
    assert(!PinSync::waitingForFolder({}, L"B", 750, false));
    assert(!PinSync::waitingForFolder({}, L"B", 300, true));
}
