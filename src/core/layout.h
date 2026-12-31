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
struct LocalApp {
    Key id, name;
    // 始终保存应用目录标识，不接受任意启动命令。
    Key target() const {
        return (id.find(L'!') == Key::npos ? L"tile-W~" : L"tile-P~") + id;
    }
};
inline bool sameApp(const Key& a, const Key& b) {
    return !a.empty() && a.size() == b.size() && !_wcsicmp(a.c_str(), b.c_str());
}
inline Key appId(const Key& key) {
    if (key.starts_with(L"tile-") && key.size() > 7 && key[6] == L'~')
        return key.substr(7);
    return {};
}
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
    std::map<Key, LocalApp> localApps;

    bool hasApp(const Key& id) const {
        for (auto& group : groups)
            for (auto& key : group.items) {
                auto it = localApps.find(key);
                if (sameApp(id, it == localApps.end() ? appId(key) : it->second.id))
                    return true;
            }
        return false;
    }
    bool addLocal(const Key& key, LocalApp app, size_t group, size_t gap) {
        if (locked || group >= groups.size() || !key.starts_with(L"local:") || app.id.empty() ||
            app.name.empty() || hasApp(app.id) || !localApps.emplace(key, std::move(app)).second)
            return false;
        auto& dest = groups[group];
        dest.items.insert(dest.items.begin() + std::min(gap, dest.items.size()), key);
        dest.collapsed = false;
        return true;
    }
    bool eraseLocal(const Key& key) {
        if (!localApps.erase(key))
            return false;
        runAsAdmin.erase(key);
        for (auto& group : groups)
            std::erase(group.items, key);
        return true;
    }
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
        count -= int(localApps.size());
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
    // 整个磁贴都用于排序，中央像素插到前面。预览与松手兜底共用这条边界。
    int insertSplit() const {
        return pitch() / 2;
    }
    int rowGap(int x, int rowIndex, int cols, int count) const {
        int start = rowIndex * cols;
        int end = std::min(count, start + cols);
        if (x >= (end - start) * pitch())
            return end;
        return start + x / pitch() + (x % pitch() >= insertSplit());
    }
    static bool isFolder(const Key& key) {
        return key.starts_with(L"folder@");
    }
    // Folder containers have no AutomationId. Remember their native order independently
    // of the group order.
    // Windows 决定哪些应用仍被固定，本地只维护分组和相对次序。
    bool reconcile(const std::vector<Key>& pins) {
        std::set<Key> remaining(pins.begin(), pins.end());
        bool changed = false;
        // 原生快照只包含系统项。在原位置换键，未转换的本地引用继续参与去重。
        for (auto it = localApps.begin(); it != localApps.end();) {
            auto match = std::find_if(pins.begin(), pins.end(), [&](auto& candidate) {
                return sameApp(appId(candidate), it->second.id);
            });
            if (match == pins.end()) {
                remaining.insert(it++->first);
                continue;
            }
            for (auto& group : groups)
                std::replace(group.items.begin(), group.items.end(), it->first, *match);
            if (runAsAdmin.erase(it->first))
                runAsAdmin.insert(*match);
            it = localApps.erase(it);
            changed = true;
        }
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
                    if (remaining.contains(old) || isFolder(old))
                        continue;
                    int rank = 0;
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
