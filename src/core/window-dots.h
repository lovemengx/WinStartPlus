#pragma once
#include <algorithm>
#include <cstddef>

namespace plusmenu {
struct WindowDots {
    static constexpr int limit = 3;
    int count, diameter, pitch;

    // 最小磁贴为右下角的管理员盾牌留出空间。
    constexpr WindowDots(std::size_t windows, int tile)
        : count(int(std::min<std::size_t>(windows, limit))), diameter(tile < 36 ? 2 : 3),
          pitch(tile < 36 ? 6 : 8) {}

    constexpr int width() const {
        return count ? 2 * pitch + diameter : 0;
    }
    constexpr int lineWidth() const {
        return count == 1 ? width() : count == 2 ? pitch + diameter : 0;
    }
    constexpr int circles() const {
        return count == 3 ? 3 : count == 2 ? 1 : 0;
    }
};
} // namespace plusmenu
