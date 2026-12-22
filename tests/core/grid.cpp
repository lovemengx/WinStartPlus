#include "../../src/core/grid.h"
#include "../../src/core/pin-sync.h"
#include <cassert>

using namespace plusmenu;
void testDropTargets() {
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
    for (int tile = 56; tile <= 160; ++tile) {
        Layout layout;
        layout.tileSize = tile;
        assert(layout.pitch() == tile + 2 && layout.row() == tile + 4);
        for (int cols = 2; cols <= 32; ++cols) {
            const int exact = cols * tile + (cols - 1) * 2;
            assert(layout.columnsForList(exact - 1) == cols - 1);
            assert(layout.columnsForList(exact) == cols);
            assert(layout.tileSlot(0, cols - 1, cols).left + tile == exact);
            assert(layout.tileSlot(0, cols, cols).top == Layout::headingHeight + tile + 4);
        }
        layout.reconcile({L"A", L"B", L"C", L"D"});
        const GridPlan first(layout, 1);
        assert(first.hitTest(layout, 1, 1, 12).kind == DropKind::NewGroup);
        assert(first.hitTest(layout, 1, tile / 2, 20).kind == DropKind::NativeFolder);
        layout.split(L"A", 0);
        layout.move(L"B", 0, 1);
        layout.split(L"C", 1);
        const GridPlan full(layout, 2);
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
