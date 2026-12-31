#pragma once
#include "../core/layout.h"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <fstream>
#include <objbase.h>
#include <filesystem>

namespace plusmenu {
namespace json = winrt::Windows::Data::Json;
namespace fs = std::filesystem;
using json::JsonValue;
inline Key newLocalKey() {
    GUID id{};
    winrt::check_hresult(CoCreateGuid(&id));
    wchar_t text[40]{};
    StringFromGUID2(id, text, 40);
    return Key(L"local:") + text;
}
inline Layout load(const fs::path& file) {
    Layout state;
    if (!fs::exists(file))
        return state;
    if (fs::file_size(file) > 4 * 1024 * 1024)
        throw std::runtime_error("settings size");
    std::ifstream stream(file, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(stream)), {});
    auto cfg = json::JsonObject::Parse(winrt::to_hstring(bytes));
    state.scale = std::clamp(int(cfg.GetNamedNumber(L"iconSize", 32)), Layout::minIcon, Layout::maxIcon);
    int legacy = state.scale == 24 ? 72 : state.scale == 48 ? 120 : 96;
    state.tileSize =
        std::clamp(int(cfg.GetNamedNumber(L"tileSize", legacy)), Layout::minTile, Layout::maxTile);
    for (auto key : cfg.GetNamedArray(L"folderOrder", json::JsonArray()))
        state.folderOrder.emplace_back(key.GetString());
    for (auto key : cfg.GetNamedArray(L"runAsAdmin", json::JsonArray()))
        state.runAsAdmin.emplace(key.GetString());
    state.locked = cfg.GetNamedBoolean(L"locked", false);
    state.showLabels = cfg.GetNamedBoolean(L"showLabels", true);
    for (auto entry : cfg.GetNamedArray(L"groups")) {
        auto obj = entry.GetObject();
        auto name = obj.GetNamedString(L"name");
        // A named legacy default belongs to the user. Keep its position and members.
        bool loose = name.empty() && obj.GetNamedBoolean(L"ungrouped", true);
        if (!loose)
            state.add(name.c_str());
        auto& g = loose ? state.groups.back() : state.groups[state.groupCount() - 1];
        g.collapsed = !loose && obj.GetNamedBoolean(L"collapsed", false);
        for (auto id : obj.GetNamedArray(L"items"))
            g.items.emplace_back(id.GetString());
    }
    for (auto entry : cfg.GetNamedArray(L"monitors")) {
        auto obj = entry.GetObject();
        state.screens[obj.GetNamedString(L"device").c_str()] = {
            int(obj.GetNamedNumber(L"x")), int(obj.GetNamedNumber(L"y")), int(obj.GetNamedNumber(L"w")),
            int(obj.GetNamedNumber(L"h"))};
    }
    if (cfg.HasKey(L"localApps")) {
        auto table = cfg.GetNamedObject(L"localApps");
        std::set<Key> seen;
        for (auto& g : state.groups)
            for (auto& key : g.items) {
                if (!key.starts_with(L"local:"))
                    continue;
                auto row = table.GetNamedObject(key);
                LocalApp app{Key(row.GetNamedString(L"appId")), Key(row.GetNamedString(L"name"))};
                if (app.id.empty() || app.id.find(L'\0') != Key::npos || app.name.empty() ||
                    !seen.insert(key).second || state.hasApp(app.id))
                    throw std::runtime_error("invalid local app");
                state.localApps.emplace(key, std::move(app));
            }
        if (table.Size() != seen.size())
            throw std::runtime_error("orphan app");
    }
    return state;
}
inline void save(const Layout& state, const fs::path& path) {
    json::JsonObject root;
    root.SetNamedValue(L"iconSize", JsonValue::CreateNumberValue(state.scale));
    root.SetNamedValue(L"tileSize", JsonValue::CreateNumberValue(state.tileSize));
    if (!state.localApps.empty()) {
        json::JsonObject table;
        for (auto& [key, app] : state.localApps) {
            json::JsonObject row;
            row.SetNamedValue(L"appId", JsonValue::CreateStringValue(app.id));
            row.SetNamedValue(L"name", JsonValue::CreateStringValue(app.name));
            table.SetNamedValue(key, row);
        }
        root.SetNamedValue(L"localApps", table);
    }
    json::JsonArray admin;
    for (const auto& key : state.runAsAdmin)
        admin.Append(JsonValue::CreateStringValue(key));
    root.SetNamedValue(L"runAsAdmin", admin);
    json::JsonArray folders;
    for (auto& key : state.folderOrder)
        folders.Append(JsonValue::CreateStringValue(key));
    root.SetNamedValue(L"folderOrder", folders);
    root.SetNamedValue(L"locked", JsonValue::CreateBooleanValue(state.locked));
    root.SetNamedValue(L"showLabels", JsonValue::CreateBooleanValue(state.showLabels));
    json::JsonArray groups;
    for (auto& g : state.groups) {
        if (g.unassigned && g.items.empty())
            continue;
        json::JsonObject o;
        o.SetNamedValue(L"name", JsonValue::CreateStringValue(g.title));
        o.SetNamedValue(L"ungrouped", JsonValue::CreateBooleanValue(g.unassigned));
        o.SetNamedValue(L"collapsed", JsonValue::CreateBooleanValue(g.collapsed));
        json::JsonArray ids;
        for (auto& id : g.items)
            ids.Append(JsonValue::CreateStringValue(id));
        o.SetNamedValue(L"items", ids);
        groups.Append(o);
    }
    root.SetNamedValue(L"groups", groups);
    json::JsonArray screens;
    for (auto& [id, r] : state.screens) {
        json::JsonObject o;
        o.SetNamedValue(L"device", JsonValue::CreateStringValue(id));
        o.SetNamedValue(L"x", JsonValue::CreateNumberValue(r.left));
        o.SetNamedValue(L"y", JsonValue::CreateNumberValue(r.top));
        o.SetNamedValue(L"w", JsonValue::CreateNumberValue(r.width));
        o.SetNamedValue(L"h", JsonValue::CreateNumberValue(r.height));
        screens.Append(o);
    }
    root.SetNamedValue(L"monitors", screens);
    auto data = winrt::to_string(root.Stringify());
    if (data.size() > 4 * 1024 * 1024)
        throw std::runtime_error("layout too large");
    // 先写完临时文件再原子替换，避免中途退出破坏上一次保存的布局。
    fs::path temp = path.wstring() + L".tmp";
    std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream << data;
    stream.close();
    winrt::check_bool(
        MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
}

// 只导入与当前文件逐字节匹配的旧记录。保留两份原始文件，永远不执行旧操作。
inline void importLegacy(Layout& current, const fs::path& path) noexcept try {
    auto old = path.parent_path() / L"local-pins.json";
    auto copy = path.parent_path() / L"local-pins.pre-import.json";
    auto original = path.parent_path() / L"layout.pre-import.json";
    if (!current.localApps.empty() || !fs::exists(old) || fs::file_size(old) > 16 * 1024 * 1024)
        return;
    auto read = [](const fs::path& f) {
        std::ifstream input(f, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    auto backup = [&](auto from, auto to) {
        if (!fs::exists(to))
            fs::copy_file(from, to);
        return read(from) == read(to);
    };
    auto data = json::JsonObject::Parse(winrt::to_hstring(read(old)));
    if (!backup(old, copy) || !backup(path, original) ||
        winrt::to_string(data.GetNamedString(L"layout")) != read(path))
        return;
    Layout next = current;
    next.locked = false;
    std::map<std::pair<size_t, size_t>, LocalApp> records;
    for (auto value : data.GetNamedArray(L"entries")) {
        auto obj = value.GetObject();
        auto g = obj.GetNamedNumber(L"group"), i = obj.GetNamedNumber(L"slot");
        if (g < 0 || g >= next.groups.size() || i < 0 || i > 100000 || int(i) != i || int(g) != g)
            return;
        if (!records
                 .emplace(std::pair{size_t(g), size_t(i)},
                          LocalApp{Key(obj.GetNamedString(L"id")), Key(obj.GetNamedString(L"name"))})
                 .second)
            return;
    }
    for (auto& [pos, app] : records) {
        if (next.hasApp(app.id))
            continue;
        auto [g, i] = pos;
        if (i > next.groups[g].items.size() || !next.addLocal(newLocalKey(), app, g, i))
            return;
        next.groups[g].collapsed = current.groups[g].collapsed;
    }
    next.locked = current.locked;
    save(next, path);
    current = std::move(next);
    fs::remove(old);
} catch (...) {
}
} // namespace plusmenu
