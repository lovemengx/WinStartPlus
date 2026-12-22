#pragma once
#include <algorithm>
namespace plusmenu {
// 所有坐标使用逻辑像素，缩放只在屏幕与菜单交界处转换。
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

// 缩放结束后等待系统完成容器回收，避免把暂时缺失的磁贴当作取消固定。
struct ResizeGuard {
    unsigned long long until = 0;
    void finish(unsigned long long now) {
        until = now + 600;
    }
    bool defer(bool dragging, unsigned long long now) const {
        return dragging || now < until;
    }
};

// 文件夹变动可能引发多轮列表刷新，等成员稳定后再替换拖动快照。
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
} // namespace plusmenu
