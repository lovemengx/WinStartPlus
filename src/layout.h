#pragma once
#include <algorithm>
#include <string>
#include <vector>
#include <set>
#include <map>
#include <utility>

namespace plusmenu {
using Key = std::wstring;
struct Group {
    std::wstring title;
    bool collapsed{};
    std::vector<Key> items;
    bool unassigned{};
};
struct Bounds {
    int left{}, top{}, width{}, height{};
};
inline Bounds minimumPanel(int tile) {
    // Native horizontal insets plus clearance for the scroll thumb. Search, title and footer stay visible.
    return {0, 0, tile + 64, tile + 175};
}
inline Bounds fitPanel(Bounds b, const Bounds& screen, int tile) {
    auto minimum = minimumPanel(tile);
    b.width = std::clamp(b.width, std::min(minimum.width, screen.width), screen.width);
    b.height = std::clamp(b.height, std::min(minimum.height, screen.height), screen.height);
    b.left = std::clamp(b.left, 0, screen.width - b.width);
    b.top = std::clamp(b.top, 0, screen.height - b.height);
    return b;
}
inline Bounds resizePanel(Bounds b, const Bounds& screen, int edges, int dx, int dy, int tile) {
    auto minimum = minimumPanel(tile);
    if (edges & 1) {
        dx = std::clamp(dx, -b.left, std::max(0, b.width - minimum.width));
        b.left += dx;
        b.width -= dx;
    }
    if (edges & 2)
        b.width = std::min(b.width + dx, screen.width - b.left);
    if (edges & 4) {
        dy = std::clamp(dy, -b.top, std::max(0, b.height - minimum.height));
        b.top += dy;
        b.height -= dy;
    }
    if (edges & 8)
        b.height = std::min(b.height + dy, screen.height - b.top);
    return fitPanel(b, screen, tile);
}

// Do not reconcile a transient, partially rebuilt Windows list while resizing.
struct ResizeGuard {
    unsigned long long until = 0;
    void finish(unsigned long long now) {
        until = now + 600;
    }
    bool defer(bool dragging, unsigned long long now) const {
        return dragging || now < until;
    }
};

// Keep the grouped tiles on screen while Windows recycles its flat list.
struct FolderTransition {
    bool fromFolder = false;
    unsigned long long released = 0, lastChange = 0;
    void finish(unsigned long long now) {
        fromFolder = false;
        if (!released)
            released = lastChange = now;
    }
    bool waiting(unsigned long long now) const {
        return released && now - released < 1100 && (now - released < 350 || now - lastChange < 100);
    }
};
struct Layout {
    std::vector<Group> groups{{L"", false, {}, true}};
    // The trailing row is only a layout slot for loose pins, never a sortable group.
    size_t groupCount() const {
        return groups.size() - 1;
    }
    static size_t groupGapAt(const std::vector<int>& starts, int y) {
        size_t gap = 0;
        while (gap + 1 < starts.size() && y > (starts[gap] + starts[gap + 1]) / 2)
            ++gap;
        return gap;
    }
    int scale = 32, tileSize = 96;
    int previewScale = 0, previewTile = 0;
    std::vector<Key> folderOrder;
    bool showLabels = true;
    std::map<Key, Bounds> screens;

    static constexpr int minIcon = 16, maxIcon = 64, minTile = 56, maxTile = 160;
    static constexpr int gutter = 4, headingHeight = 32, panelInset = 60;
    int measureWidth(int screenWidth) const {
        // Reserve at least one extra native column for additions on compact desktops.
        int count = 0;
        for (const auto& group : groups)
            count += int(group.items.size());
        return std::max({980, screenWidth, panelInset + 96 * (count / 4 + 1)});
    }
    int tile() const {
        return std::clamp(previewTile ? previewTile : tileSize, minTile, maxTile);
    }
    int iconLimit() const {
        return std::min(maxIcon, tile() - (showLabels ? 28 : 8));
    }
    int iconSize() const {
        return std::clamp(previewScale ? previewScale : scale, minIcon, iconLimit());
    }
    int iconTop() const {
        return std::min((tile() - iconSize()) / 2, tile() - iconSize() - (showLabels ? 23 : 4));
    }
    static constexpr int folderSide = 3, folderCapacity = folderSide * folderSide;
    Bounds folderSlot(int index) const {
        const int available = tile() - (showLabels ? 20 : 0);
        const int step = (available - 6) / folderSide;
        const int size = std::min(iconSize(), step - std::max(2, step / 6));
        const int span = step * (folderSide - 1) + size;
        return {(tile() - span) / 2 + index % folderSide * step,
                (available - span) / 2 + index / folderSide * step, size, size};
    }
    int pitch() const {
        return tile() + gutter;
    }
    int row() const {
        return pitch();
    }
    int columnsForList(int width) const {
        return std::max(1, (width + gutter) / pitch());
    }
    int columns(int width) const {
        return columnsForList(width - 64);
    }
    static int headerHeight(const Group& g) {
        return g.unassigned ? (g.items.empty() ? 0 : 16) : headingHeight;
    }
    // Shared by XAML drop targets and the mouse-release fallback. On first
    // use the divider is the only seam, even when tiles fill the viewport.
    std::pair<int, int> creationBand(size_t index, int top) const {
        if (index > 0)
            return {top - 8, top + 8};
        if (groupCount() == 0 && !groups.back().items.empty())
            return {0, top + headerHeight(groups.back())};
        return {0, 0};
    }
    int groupHeight(const Group& g, int cols) const {
        if (g.unassigned && g.items.empty())
            return 0;
        if (g.collapsed || g.items.empty())
            return headingHeight + gutter;
        return headerHeight(g) + ((int(g.items.size()) + cols - 1) / cols) * row();
    }
    Bounds tileSlot(int top, int index, int cols, int header = headingHeight) const {
        return {index % cols * pitch(), top + header + index / cols * row(), tile(), tile()};
    }
    // Return a gap in the original row. The central region belongs to Windows folders.
    int rowGap(int x, int rowIndex, int cols, int count) const {
        int start = rowIndex * cols;
        int end = std::min(count, start + cols);
        if (x >= (end - start) * pitch())
            return end;
        int within = x % pitch();
        if (within >= pitch() / 4 && within < pitch() * 3 / 4)
            return -1;
        return start + x / pitch() + (within >= pitch() * 3 / 4);
    }
    static bool isFolder(const Key& key) {
        return key.starts_with(L"folder@");
    }
    // Folder containers have no AutomationId. Remember their native order independently
    // of the group order, and use the drop target as the replacement slot.
    bool reconcile(const std::vector<Key>& pins, const Key& target = {}, const Key& source = {}) {
        std::set<Key> remaining(pins.begin(), pins.end());
        bool changed = false;
        std::vector<Key> folders;
        for (size_t i = 0; i < pins.size(); ++i) {
            const auto& pin = pins[i];
            if (!isFolder(pin))
                continue;
            folders.push_back(pin);
            if (std::find(folderOrder.begin(), folderOrder.end(), pin) != folderOrder.end())
                continue;
            // On upgrade there may already be a merged folder. Match missing members
            // by the neighboring pins, without assigning unrelated existing tiles to it.
            Key* best = nullptr;
            int score = 0;
            for (auto& g : groups) {
                for (size_t j = 0; j < g.items.size(); ++j) {
                    auto& old = g.items[j];
                    if (remaining.contains(old) || old == source || isFolder(old))
                        continue;
                    int rank = old == target ? 100 : 0;
                    if (i && j && pins[i - 1] == g.items[j - 1])
                        rank += 4;
                    if (i + 1 < pins.size() && j + 1 < g.items.size() && pins[i + 1] == g.items[j + 1])
                        rank += 4;
                    if (i == j)
                        ++rank;
                    if (rank > score) {
                        best = &old;
                        score = rank;
                    }
                }
            }
            if (best)
                *best = pin;
        }
        if (folderOrder != folders) {
            folderOrder = std::move(folders);
            changed = true;
        }
        for (auto& group : groups) {
            changed |= std::erase_if(group.items, [&](auto& item) { return !remaining.erase(item); }) > 0;
        }
        for (auto& key : pins)
            if (remaining.erase(key)) {
                groups.back().items.push_back(key);
                changed = true;
            }
        return changed;
    }
    void add(std::wstring title) {
        groups.insert(groups.begin() + groupCount(), Group{std::move(title), false, {}});
    }
    bool split(Key key, size_t gap) {
        for (auto& src : groups) {
            auto it = std::find(src.items.begin(), src.items.end(), key);
            if (it == src.items.end())
                continue;
            src.items.erase(it);
            gap = std::min(gap, groupCount());
            groups.insert(groups.begin() + gap, Group{L"", false, {std::move(key)}});
            return true;
        }
        return false;
    }
    void reorderAtGap(size_t from, size_t gap) {
        gap = std::min(gap, groupCount());
        moveGroup(from, gap > from ? gap - 1 : gap);
    }
    void remove(size_t index) {
        if (index >= groupCount())
            return;
        auto& dst = groups.back().items;
        const auto& src = groups[index].items;
        dst.insert(dst.end(), src.begin(), src.end());
        if (!src.empty() || groups.size() == 2)
            groups.back().collapsed = false;
        groups.erase(groups.begin() + index);
    }
    void moveGroup(size_t from, size_t to) {
        if (from >= groupCount() || to >= groupCount() || from == to)
            return;
        auto group = std::move(groups[from]);
        groups.erase(groups.begin() + from);
        groups.insert(groups.begin() + to, std::move(group));
    }
    // Destination is a gap in the grid before the drag.
    void move(Key key, size_t dest, size_t gap) {
        if (dest >= groups.size())
            return;
        for (size_t g = 0; g < groups.size(); ++g) {
            auto& src = groups[g].items;
            auto it = std::find(src.begin(), src.end(), key);
            if (it == src.end())
                continue;
            if (g == dest && size_t(it - src.begin()) < gap)
                --gap;
            src.erase(it);
            auto& dst = groups[dest].items;
            dst.insert(dst.begin() + std::min(dst.size(), gap), key);
            groups[dest].collapsed = false;
            return;
        }
    }
};
} // namespace plusmenu
