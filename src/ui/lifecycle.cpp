#include "session.h"
#include "../platform/catalog.h"
#include <appmodel.h>
namespace plusmenu::ui {
// 缺失一次不能据此清理图标。只接受本机固定盘上的缺失目标，或包管理器确认不存在的包。
static bool removed(const Key& id) {
    if (id.size() > 3 && id[1] == L':' && id[2] == L'\\') {
        auto drive = id.substr(0, 3);
        if (GetDriveTypeW(drive.c_str()) != DRIVE_FIXED ||
            GetFileAttributesW(drive.c_str()) == INVALID_FILE_ATTRIBUTES)
            return false;
        if (GetFileAttributesW(id.c_str()) != INVALID_FILE_ATTRIBUTES)
            return false;
        auto e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
    }
    auto sep = id.find(L'!');
    if (sep == Key::npos)
        return false;
    UINT32 count = 0, n = 0;
    return GetPackagesByPackageFamily(id.substr(0, sep).c_str(), &count, nullptr, &n, nullptr) ==
               ERROR_SUCCESS &&
           !count;
}
void Session::checkLocalApps() {
    if (state.localApps.empty())
        return;
    auto revision = ULONGLONG(GetPropW(controller, appsRevision));
    if (!revision) {
        if (!catalogRevision)
            PostMessageW(controller, observeCatalog, GetCurrentProcessId(), 0);
        return;
    }
    if (revision != catalogRevision) {
        catalogRevision = revision;
        validateLocal(weak_from_this(), state.localApps, revision);
    }
}
fire_and_forget Session::validateLocal(std::weak_ptr<Session> owner, std::map<Key, LocalApp> apps,
                                       ULONGLONG revision) {
    try {
        apartment_context ui;
        co_await resume_after(std::chrono::milliseconds(1300));
        std::vector<Key> missing;
        std::map<Key, Key> renamed;
        for (auto& [key, app] : apps) {
            if (owner.expired())
                co_return;
            auto entry = catalog::resolve(app.id);
            if (removed(app.id)) {
                missing.push_back(key);
                continue;
            }
            if (!entry)
                continue;
            PWSTR name{};
            if (SUCCEEDED(entry->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && name) {
                if (*name && app.name != name)
                    renamed[key] = name;
                CoTaskMemFree(name);
            }
        }
        if (!missing.empty()) {
            co_await resume_after(std::chrono::seconds(5));
            std::erase_if(missing, [&](auto& key) { return !removed(apps.at(key).id); });
        }
        if (missing.empty() && renamed.empty())
            co_return;
        co_await ui;
        auto s = owner.lock();
        if (!s || !s->active || revision != ULONGLONG(GetPropW(s->controller, appsRevision)))
            co_return;
        if (s->gesture.owner || s->dragGroup >= 0 || !s->drag.empty() || s->side) {
            s->catalogRevision = 0;
            co_return;
        }
        bool changed = false;
        for (auto& key : missing)
            changed |= s->state.eraseLocal(key);
        for (auto& [key, name] : renamed) {
            auto entry = s->state.localApps.find(key);
            if (entry != s->state.localApps.end()) {
                entry->second.name = name;
                changed = true;
            }
        }
        if (changed) {
            s->saveState();
            s->refreshShelf();
        }
    } catch (...) {
    }
}
} // namespace plusmenu::ui