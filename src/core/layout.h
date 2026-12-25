#pragma once
#include "panel.h"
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
struct Layout {
    std::vector<Group> groups{{L"", false, {}, true}};
    // 最后一项始终是未分组容器。它不参与分组排序，空时也不占用屏幕。
    size_t groupCount() const {
        return groups.size() - 1;
    }
    bool pruneEmptyGroups() {
        return std::erase_if(groups, [](const Group& group) {
                   return !group.unassigned && group.items.empty() &&
                          group.title.find_first_not_of(L" \t\r\n") == Key::npos;
               }) != 0;
    }
    int scale = 32, tileSize = 96;
    int previewScale = 0, previewTile = 0;
    std::vector<Key> folderOrder;
    std::set<Key> runAsAdmin;
    bool showLabels = true;
    bool locked = false;
    std::map<Key, Bounds> screens;

    void initializeFirstUse(const Key& device, const Bounds& screen) {
        if (!screens.empty() || device.empty() || screen.width <= 0 || screen.height <= 0)
            return;
        scale = 32;
        tileSize = 56;
        showLabels = false;
        constexpr int inset = 12, width = 702, height = 990;
        screens[device] = fitPanel({inset, screen.height - height - inset, width, height}, screen, tile());
    }

    static constexpr int minIcon = 12, maxIcon = 64, minTile = 32, maxTile = 160;
    // 磁贴、拖动预览和命中区域共用相同的横纵间距。
    static constexpr int columnGap = 2, rowGapSize = columnGap, headingHeight = 32, panelInset = 60;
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
    bool compactLabel() const {
        return tile() < 40;
    }
    int labelHeight() const {
        return compactLabel() ? 14 : 20;
    }
    int labelInset() const {
        return compactLabel() ? 2 : 6;
    }
    int labelBottom() const {
        return compactLabel() ? 1 : 4;
    }
    double adminBadgeSize() const {
        return std::clamp((tile() + 3) / 6, 7, 11);
    }
    double labelWidth(bool admin) const {
        return tile() - labelInset() - (admin ? adminBadgeSize() + 3 : labelInset());
    }
    int iconLimit() const {
        return std::clamp(tile() - (showLabels ? 28 : 8), minIcon, maxIcon);
    }
    int iconSize() const {
        return std::clamp(previewScale ? previewScale : scale, minIcon, iconLimit());
    }
    int iconTop() const {
        return std::min((tile() - iconSize()) / 2,
                        tile() - iconSize() - (showLabels ? (compactLabel() ? 16 : 23) : 4));
    }
    static constexpr int folderSide = 3, folderCapacity = folderSide * folderSide;
    Bounds folderSlot(int index) const {
        const int available = tile() - (showLabels ? labelHeight() : 0);
        const int step = (available - 6) / folderSide;
        const int size = std::min(iconSize(), step - std::max(2, step / 6));
        const int span = step * (folderSide - 1) + size;
        return {(tile() - span) / 2 + index % folderSide * step,
                (available - span) / 2 + index / folderSide * step, size, size};
    }
    int pitch() const {
        return tile() + columnGap;
    }
    int row() const {
        return tile() + rowGapSize;
    }
    int columnsForList(int width) const {
        return std::max(1, (width + columnGap) / pitch());
    }
    int columns(int width) const {
        return columnsForList(width - 64);
    }
    static int headerHeight(const Group& g) {
        return g.unassigned && g.items.empty() ? 0 : headingHeight;
    }
    // XAML 热区和松手兜底使用相同的分组边界。
    std::pair<int, int> creationBand(size_t index, int top) const {
        // 分隔线及下方提示共用新建分组热区，第一排图标从热区下沿开始。
        if (index == groupCount() && !groups.back().items.empty())
            return {index ? top - 8 : 0, top + headerHeight(groups.back())};
        if (index > 0)
            return {top - 8, top + 8};
        return {0, 0};
    }
    int groupHeight(const Group& g, int cols) const {
        if (g.unassigned && g.items.empty())
            return 0;
        if (g.collapsed || g.items.empty())
            return headingHeight + rowGapSize;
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
    // Windows 决定哪些应用仍被固定，本地只维护分组和相对次序。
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
    bool createDefaultGroup(std::wstring title) {
        const auto& loose = groups.back().items;
        if (groupCount() || loose.empty())
            return false;
        auto first = std::find_if_not(loose.begin(), loose.end(), isFolder);
        Key key = first == loose.end() ? loose.front() : *first;
        add(std::move(title));
        move(std::move(key), 0, 0);
        return true;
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
