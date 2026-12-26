#pragma once
#include <utility>

namespace plusmenu {
template <class F> void tryCleanup(F&& action) noexcept {
    try {
        action();
    } catch (...) {
        // 宿主可能已断开，继续释放其余资源。
    }
}

template <class F> class ScopeExit {
    F action;

  public:
    explicit ScopeExit(F f) : action(std::move(f)) {}
    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
    ~ScopeExit() noexcept {
        action();
    }
};
} // namespace plusmenu
