#pragma once
#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

namespace plusmenu::appmenu {
enum Action {
    Admin,
    Target,
    Shortcut,
    Taskbar,
    Start,
    Uninstall,
    Count
};
struct Command {
    Action action;
    std::wstring_view label;
};

inline Command identify(std::wstring_view text) {
    if (text == L"以管理员身份运行" || text == L"Run as administrator")
        return {Admin, text};
    if (text == L"打开文件位置" || text == L"打开文件所在位置")
        return {Shortcut, L"打开图标所在位置"};
    if (text == L"Open file location")
        return {Shortcut, L"Open shortcut location"};
    if (text == L"固定到任务栏" || text == L"将其固定到任务栏")
        return {Taskbar, L"将其固定到任务栏"};
    if (text == L"从任务栏取消固定" || text == L"Pin to taskbar" || text == L"Unpin from taskbar")
        return {Taskbar, text};
    if (text == L"从“开始”屏幕取消固定" || text == L"从“开始”菜单取消固定" || text == L"从开始屏幕取消固定")
        return {Start, L"从“开始”屏幕取消固定"};
    if (text == L"从开始菜单中移除" || text == L"Remove from Start menu")
        return {Start, text};
    if (text == L"Unpin from Start")
        return {Start, text};
    if (text == L"卸载" || text == L"卸载软件")
        return {Uninstall, L"卸载软件"};
    if (text == L"Uninstall")
        return {Uninstall, text};
    return {Count, {}};
}

// ShowAt 的 Position 是菜单起点，使用整个弹层尺寸约束位置。
inline double menuOrigin(double point, double extent, double available) {
    const auto last = available - extent;
    if (last <= 0)
        return 0;
    // MainMenu 的布局外框还包含边框和阴影，按逻辑像素留出可见边距。
    const auto inset = std::min(12., last / 2);
    return std::clamp(point, inset, last - inset);
}

inline bool hasTarget(std::wstring_view key, bool hasShortcut) {
    if (!key.starts_with(L"tile-W~") || key.size() <= 7)
        return false;
    auto id = key.substr(7);
    return hasShortcut || (id.size() > 3 && id[1] == L':' && id[2] == L'\\');
}

struct Selection {
    std::array<int, Count> index{-1, -1, -1, -1, -1, -1};
    void add(Action action, int i) {
        if (action != Count && index[action] < 0)
            index[action] = i;
    }
    // 管理员、位置、固定、卸载。负数仅表示两个非空组之间的分隔线。
    std::vector<int> rows() const {
        std::vector<int> result;
        constexpr std::array<int, Count> groups{0, 1, 1, 2, 2, 3};
        int group = -1;
        for (int i = 0; i < Count; ++i) {
            if (index[i] < 0)
                continue;
            if (group >= 0 && groups[i] != group)
                result.push_back(-1);
            group = groups[i];
            result.push_back(index[i]);
        }
        return result;
    }
};
} // namespace plusmenu::appmenu
