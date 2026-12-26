#include "session.h"
#include "../platform/open-apps.h"

namespace plusmenu::ui {
void Session::refreshRunning() {
    if (!scanning.expired() || (marks.empty() && folderMarks.empty()) ||
        (phase != 1 && GetTickCount64() < nextScan))
        return;
    auto pins = std::make_shared<std::map<Key, Key>>();
    for (auto group : {&marks, &folderMarks})
        for (auto& [key, mark] : *group) {
            auto it = targets.find(key);
            pins->emplace(key, it == targets.end() ? Key{} : it->second);
        }
    scanning = pins;
    nextScan = GetTickCount64() + 1500;
    scanWindows(weak_from_this(), std::move(pins));
}

fire_and_forget Session::scanWindows(std::weak_ptr<Session> weak, std::shared_ptr<std::map<Key, Key>> pins) {
    try {
        apartment_context ui;
        co_await resume_background();
        OpenApps apps;
        EnumWindows(OpenApps::collect, reinterpret_cast<LPARAM>(&apps));
        std::set<Key> open;
        for (auto& [key, target] : *pins) {
            auto id = key.substr(7);
            if (target.empty()) {
                target = id;
                if (key.starts_with(L"tile-W~"))
                    try {
                        auto path = pinTarget(key);
                        if (path.is_absolute() && !_wcsicmp(path.extension().c_str(), L".exe"))
                            target = path.native();
                    } catch (...) {
                    }
            }
            if (apps.matches(id, target))
                open.insert(key);
        }
        co_await ui;
        auto s = weak.lock();
        if (!s || !s->active)
            co_return;
        s->targets = std::move(*pins);
        s->running = std::move(open);
        for (auto group : {&s->marks, &s->folderMarks})
            for (auto& [key, mark] : *group) {
                auto visibility = s->running.contains(key) ? Visibility::Visible : Visibility::Collapsed;
                if (mark.Visibility() != visibility)
                    mark.Visibility(visibility);
            }
    } catch (...) {
        // 宿主退出时 UI 上下文可能已断开。
    }
}
} // namespace plusmenu::ui
