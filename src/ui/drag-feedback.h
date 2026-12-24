#pragma once
#include "xaml.h"
namespace plusmenu::ui {
// 只隐藏“移动”文字和箭头，不改变拖拽图像或系统接收的操作。
inline void hideMoveBadge(const DragEventArgs& e) noexcept {
    try {
        if (auto visual = e.DragUIOverride()) {
            visual.IsCaptionVisible(false);
            visual.IsGlyphVisible(false);
        }
    } catch (const hresult_error&) {
        // 原生目标不提供视觉覆盖时，仍保留拖放功能。
    }
}
} // namespace plusmenu::ui
