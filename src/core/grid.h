#pragma once
#include "layout.h"
#include <cmath>

namespace plusmenu {
// Windows 11 的原生合并热区基于 96×84 的列表单元。按逻辑像素计算，
// 让用户看到的磁贴中心与系统负责接收 Drop 的单元中心重合。
struct NativeDropGrid {
    static constexpr int width = 96, height = 84;
    int columns;
    NativeDropGrid(int visibleColumns, int available)
        : columns(std::clamp(available / width, 1, visibleColumns)) {}
    // 只补偿相邻格的位移，包括换行。切换网格尺寸时的中间坐标不能参与补偿。
    bool isNeighborShift(double x, double y) const {
        auto same = [](double a, double b) { return std::abs(a - b) < 0.75; };
        return (same(std::abs(x), width) && same(y, 0)) ||
               (same(std::abs(y), height) && same(x, -std::copysign((columns - 1) * width, y)));
    }
    int centerX(int index) const {
        return index % columns * width + width / 2;
    }
    int centerY(int index) const {
        return index / columns * height + height / 2;
    }
};

enum class DropKind {
    Ignore,
    NewGroup,
    Insert,
    NativeFolder
};
struct DropTarget {
    DropKind kind = DropKind::Ignore;
    size_t group = 0;
    size_t gap = 0;
};

// 正常布局、缩放快照和拖放命中共享同一份行坐标，避免换行时产生空位。
struct GridPlan {
    std::vector<int> starts;
    int bottom = 4;

    GridPlan() = default;
    GridPlan(const Layout& state, int columns) {
        starts.reserve(state.groups.size());
        for (const auto& group : state.groups) {
            starts.push_back(bottom);
            bottom += state.groupHeight(group, columns);
        }
    }

    // 始终按拖动前的标题坐标命中，预览中的行位移不能改变落点。
    // 末尾坐标是未分组区的分隔线，不允许整组落入下方磁贴。
    int groupDropGap(int from, double x, double y, double width) const {
        if (from < 0 || size_t(from) + 1 >= starts.size() || x < 0 || x >= width || y < 0)
            return -1;
        for (int gap = 0; gap < int(starts.size()); ++gap) {
            const int top = starts[gap];
            if (y < top - 8)
                break;
            if (y < top + Layout::headingHeight && (gap + 1 == int(starts.size()) || y < starts[gap + 1] - 4))
                return gap == from || gap == from + 1 ? -1 : gap;
        }
        return -1;
    }

    int groupShift(int index, int from, int gap) const {
        if (gap < 0)
            return 0;
        const int height = starts[from + 1] - starts[from];
        if (index == from)
            return starts[gap] - starts[from] - (gap > from ? height : 0);
        if (index >= gap && index < from)
            return height;
        if (index > from && index < gap)
            return -height;
        return 0;
    }

    struct Preview {
        Bounds marker{};
        std::vector<std::pair<Key, Bounds>> neighbors;
    };
    // 只计算目标组的邻居。满行时将占位框收成插入线，不挤动下一组。
    Preview preview(const Layout& state, const Key& key, size_t group, size_t gap, int columns) const {
        Preview result;
        if (group >= starts.size() || starts.size() != state.groups.size())
            return result;
        auto projected = state;
        projected.move(key, group, gap);
        const auto& dest = projected.groups[group];
        int limit = group + 1 < starts.size() ? starts[group + 1] : bottom;
        bool overflow = state.groupHeight(dest, columns) > limit - starts[group];
        for (size_t j = 0; j < dest.items.size(); ++j) {
            auto slot = state.tileSlot(starts[group], int(j), columns, Layout::headerHeight(dest));
            if (dest.items[j] == key) {
                if (slot.top + slot.height > limit) {
                    slot.height = Layout::rowGapSize;
                    slot.top = limit - slot.height;
                } else if (overflow)
                    slot.width = Layout::columnGap;
                result.marker = slot;
            } else if (!overflow)
                result.neighbors.emplace_back(dest.items[j], slot);
        }
        return result;
    }

    // 调用方先把鼠标位置转换到列表坐标。分组边界优先于标题和行尾。
    DropTarget hitTest(const Layout& state, int columns, int x, int y) const {
        if (x < 0 || y < 0 || starts.empty() || starts.size() != state.groups.size())
            return {};
        if (y >= bottom)
            return {DropKind::NewGroup, state.groupCount()};
        for (size_t i = 0; i < starts.size(); ++i) {
            auto [begin, end] = state.creationBand(i, starts[i]);
            if (y >= begin && y < end)
                return {DropKind::NewGroup, i};
        }
        if (y < starts.front())
            return {};
        auto index = size_t(std::upper_bound(starts.begin(), starts.end(), y) - starts.begin() - 1);
        const auto& group = state.groups[index];
        int localY = y - starts[index] - Layout::headerHeight(group);
        if (localY < 0)
            return {DropKind::Insert, index, group.items.size()};
        int gap = state.rowGap(x, localY / state.row(), columns, int(group.items.size()));
        // 中央区域交给原生文件夹逻辑，不能在此处同时写入本地排序。
        if (gap < 0)
            return {DropKind::NativeFolder, index};
        return {DropKind::Insert, index, size_t(gap)};
    }
};
} // namespace plusmenu
