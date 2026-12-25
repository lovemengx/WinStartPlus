#pragma once
#include <algorithm>
namespace plusmenu {
struct FooterLayout {
    static constexpr int buttonWidth = 40, pairWidth = 2 * buttonWidth;
    int centered, rightRoom;
    int space;
    bool buttons;
    // 给左右两侧原生按钮留出空间，升级时优先保留提示或进度。
    FooterLayout(int width, int left, int right, bool narrow, bool updating) {
        int available = width - left - right;
        buttons = available >= pairWidth + (updating ? 128 : 0);
        int reserve = buttons ? pairWidth : 0;
        rightRoom = width / 2 - right - reserve;
        // 标识以整个菜单的中线为准，更新提示只占用标识右边的空位。
        centered = narrow ? 0 : std::max(0, width - 2 * std::max(left, right + reserve));
        space = updating ? std::max(0, available - reserve) : centered;
    }
};
} // namespace plusmenu
