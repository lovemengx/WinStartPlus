#pragma once
#include "settings.h"
#include <atomic>
#include <optional>
#include <mutex>
#include <thread>

namespace plusmenu {
// 一次只写一个完整快照。工作线程在写完最新版本后结束，不持有 UI 或 COM 控件。
class LayoutWriter {
    std::mutex lock;
    std::optional<Layout> latest;
    bool busy{};
    std::thread worker;
    void drain(fs::path file) noexcept {
        HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;) {
            std::optional<Layout> copy;
            {
                std::lock_guard guard(lock);
                if (!latest) {
                    busy = false;
                    break;
                }
                copy.swap(latest);
            }
            try {
                save(*copy, file);
                failed = false;
            } catch (...) {
                failed = true;
            }
        }
        if (SUCCEEDED(init))
            CoUninitialize();
    }

  public:
    std::atomic_bool failed{};
    void submit(const Layout& state, const fs::path& file) {
        std::lock_guard guard(lock);
        latest = state;
        if (busy)
            return;
        flush();
        worker = std::thread(&LayoutWriter::drain, this, file);
        busy = true;
    }
    void flush() {
        if (worker.joinable())
            worker.join();
    }
    ~LayoutWriter() {
        flush();
    }
};
} // namespace plusmenu