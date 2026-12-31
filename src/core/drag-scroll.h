#pragma once
#include <algorithm>
#include <cstdint>

namespace plusmenu {
// 边缘停留 250 ms 后每 4 ms 滚动一个逻辑像素。卡顿时不补跳整段距离。
struct DragScroll {
    std::uint64_t next{};
    int direction{};

    int advance(int edge, std::uint64_t now, bool tick) {
        if (direction != edge) {
            direction = edge;
            next = now + 250;
        }
        if (!edge || !tick || now <= next)
            return 0;
        auto pixels = (now - next) / 4;
        next += pixels * 4;
        return direction * int(std::min<std::uint64_t>(pixels, 12));
    }
};
} // namespace plusmenu
