#pragma once
#include <algorithm>
namespace plusmenu {
struct FooterLayout {
    static constexpr int buttonWidth = 36;
    int space;
    bool buttons;
    // 给左右两侧原生按钮留出空间，升级时优先保留提示或进度。
    FooterLayout(int width, int left, int right, bool narrow, bool updating) {
        int available = width - left - right;
        buttons = available >= 2 * buttonWidth + (updating ? 128 : 0);
        space = std::max(0, available - (buttons ? 2 * buttonWidth : 0));
        if (narrow && !updating)
            space = 0;
    }
};
} // namespace plusmenu
