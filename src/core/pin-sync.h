#pragma once
#include "layout.h"

namespace plusmenu {
// Windows 重建列表时可能短暂缺项。连续两次看到同一组变更后才允许保存。
// 时间由调用方提供，测试不依赖系统时钟或真实桌面。
class PinSync {
    std::vector<Key> pending;
    bool observedOnce = false;
    unsigned long long firstSeen = 0;

  public:
    void clear() {
        pending.clear();
        observedOnce = false;
    }
    bool ready(const std::vector<Key>& current, const std::vector<Key>& observed,
               FolderTransition& transition, unsigned long long now) {
        if (transition.released) {
            if (!observedOnce || pending != observed) {
                transition.lastChange = now;
                pending = observed;
                observedOnce = true;
            }
            return !transition.waiting(now);
        }
        if ((current != observed || observed.empty()) && (!observedOnce || pending != observed)) {
            pending = observed;
            firstSeen = now;
            observedOnce = true;
            return false;
        }
        return true;
    }
    // 宿主初始化时可能先给出一页应用，帧数不足以证明列表已经完整。
    // 只对缩短的列表延迟确认，新增应用和已知的文件夹操作不受影响。
    bool confirmCount(size_t previous, size_t observed, unsigned long long now) const {
        return observed >= previous || (observedOnce && now - firstSeen >= 650);
    }
    // 两个应用先消失、文件夹稍后出现时，暂缓提交中间状态。
    static bool waitingForFolder(const std::vector<Key>& observed, const Key& target,
                                 unsigned long long elapsed, bool folderAdded) {
        return !target.empty() && elapsed < 750 && !folderAdded &&
               std::find(observed.begin(), observed.end(), target) == observed.end();
    }
};
} // namespace plusmenu
