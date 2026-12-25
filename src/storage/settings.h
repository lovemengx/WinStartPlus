#pragma once
#include "../core/layout.h"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <fstream>
#include <filesystem>

namespace plusmenu {
namespace json = winrt::Windows::Data::Json;
namespace fs = std::filesystem;
using json::JsonValue;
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
    return state;
}
inline void save(const Layout& state, const fs::path& path) {
    json::JsonObject root;
    root.SetNamedValue(L"iconSize", JsonValue::CreateNumberValue(state.scale));
    root.SetNamedValue(L"tileSize", JsonValue::CreateNumberValue(state.tileSize));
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
    // 先写完临时文件再原子替换，避免中途退出破坏上一次保存的布局。
    fs::path temp = path.wstring() + L".tmp";
    std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream << data;
    stream.close();
    winrt::check_bool(
        MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
}
} // namespace plusmenu
