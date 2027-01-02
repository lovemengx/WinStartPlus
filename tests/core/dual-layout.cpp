#include <windows.h>
#undef GetCurrentTime
#include "../../src/core/grid.h"
#include "../../src/core/drag-scroll.h"
#include "../../src/storage/layout-writer.h"
#include "../../src/core/app-menu.h"
#include "../../src/core/app-category.h"
#include "../../src/platform/web-shortcut.h"
#include <cassert>
#include <random>
#include <cstdio>
using namespace plusmenu;
int main() {
    using catalog::web::exclude;
    assert(exclude(L"HTTP://site.test", L"", L""));
    assert(exclude(L"app", L"https://site.test/help", L""));
    assert(exclude(L"app", LR"(C:\Docs\Help.URL)", L""));
    assert(exclude(LR"({Folder}\Help.Website)", L"", L""));
    assert(exclude(L"app", LR"(C:\Browser\Chrome.exe)",
                   LR"(--profile-directory="Profile 1" "https://site.test")"));
    assert(exclude(L"app", L"firefox.exe", L"-new-tab https://site.test"));
    assert(!exclude(L"Microsoft.Edge", L"msedge.exe", L""));
    assert(!exclude(L"pwa", L"chrome.exe", L"--app=https://site.test"));
    assert(!exclude(L"pwa", L"msedge.exe", L"--app-id=abcd https://site.test"));
    assert(!exclude(L"Chrome._crx_abcd", L"chrome.exe", L"https://site.test"));
    assert(!exclude(L"family_123!App", L"https://site.test", L""));
    assert(!exclude(L"app", L"msedge_proxy.exe", L"https://site.test"));
    assert(!exclude(L"app", L"editor.exe", L"https://site.test"));
    assert(!exclude(L"app", L"chrome.exe", L"--unknown https://site.test"));
    assert(!exclude(L"tools.url", L"", L""));
    assert(!exclude(L"Website", L"Help.url.exe", L""));
    using category::profileCandidate;
    constexpr auto localRoot = LR"(C:\Users\Test\AppData\Local)";
    constexpr auto roaming = LR"(C:\Users\Test\AppData\Roaming)";
    assert(profileCandidate(LR"(C:\Users\Test\AppData\Local\Vendor\App.exe)", L"", localRoot, roaming));
    assert(profileCandidate(LR"(C:\Users\Test\AppData\Roaming\Vendor\App.EXE)", L"", localRoot, roaming));
    assert(
        !profileCandidate(LR"(C:\Users\Test\AppData\Local\Vendor\App.exe)", L"--site", localRoot, roaming));
    assert(!profileCandidate(LR"(C:\Users\Test\AppData\Local2\App.exe)", L"", localRoot, roaming));
    assert(!profileCandidate(LR"(C:\Users\Test\AppData\Local\..\App.exe)", L"", localRoot, roaming));
    assert(!profileCandidate(LR"(C:\Users\Test\AppData\Local\App.cmd)", L"", localRoot, roaming));
    assert(!profileCandidate(LR"(C:\Users\Test\AppData\Local\App.exe)", L"", L"", L""));
    using category::PackageEvidence;
    assert((PackageEvidence{true, false, false, false, false}.builtIn()));
    assert((PackageEvidence{false, true, false, false, false}.builtIn()));
    assert((PackageEvidence{false, false, true, true, false}.builtIn()));
    assert((PackageEvidence{false, false, true, false, true}.builtIn()));
    assert((!PackageEvidence{false, false, true, false, false}.builtIn()));
    assert((!PackageEvidence{false, false, false, true, true}.builtIn()));
    assert(category::templateMatch(true, true, true, false));
    assert(category::templateMatch(true, true, false, true));
    assert(!category::templateMatch(true, false, true, true));
    assert(!category::templateMatch(false, true, true, true));
    assert(!category::templateMatch(true, true, false, false));
    assert(category::under(L"D:\\Programs\\Tool.lnk", L"d:\\programs"));
    assert(!category::under(L"D:\\Programs2\\Tool.lnk", L"D:\\Programs"));
    assert(!category::under(L"D:\\Programs\\..\\Tool.lnk", L"D:\\Programs"));

    // 相同停留时间的滚动距离不受鼠标事件频率影响，换向和离开后重新计时。
    for (int interval : {1, 7, 30, 2000}) {
        DragScroll scroll;
        int distance = 0;
        for (int ms = 0; ms <= 1264; ++ms) {
            if (ms % interval == 0)
                assert(scroll.advance(1, ms, false) == 0);
            if (ms % 16 == 0)
                distance += scroll.advance(1, ms, true);
            if (ms <= 250)
                assert(distance == 0);
        }
        assert(distance == 253);
        assert(scroll.advance(-1, 1265, false) == 0);
        assert(scroll.advance(-1, 1515, true) == 0);
        assert(scroll.advance(-1, 1531, true) == -4);
        assert(scroll.advance(-1, 2200, true) == -12);
        assert(scroll.advance(0, 2201, false) == 0);
        assert(scroll.advance(-1, 2202, true) == 0);
        assert(scroll.advance(-1, 2400, true) == 0);
    }
    winrt::init_apartment();
    auto dir = fs::path(L"build") / newLocalKey().substr(6);
    fs::create_directory(dir);
    auto path = dir / L"layout.json";
    Layout model;
    std::vector<Key> pins;
    std::vector<std::vector<Key>> expected(5);
    for (int i = 0; i < 4; i++) {
        model.add(L"Group" + std::to_wstring(i));
        pins.push_back(L"tile-W~native" + std::to_wstring(i));
        model.groups[i].items.push_back(pins.back());
        expected[i].push_back(pins.back());
    }
    std::mt19937 random(73142);
    auto check = [&] {
        assert(!model.reconcile(pins));
        GridPlan grid(model, 10);
        for (size_t i = 0; i < expected.size(); i++) {
            assert(model.groups[i].items == expected[i]);
            if (expected[i].empty())
                continue;
            auto hit = grid.hitTest(model, 10, 2, grid.starts[i] + 36);
            assert(hit.kind == DropKind::Insert && hit.group == i && hit.gap == 0);
        }
    };
    for (int i = 0; i < 220; i++) {
        auto key = newLocalKey();
        LocalApp app{L"app-" + std::to_wstring(i), L"Same name"};
        assert(model.addLocal(key, app, i % 4, 0));
        assert(!model.addLocal(newLocalKey(), app, 0, 0));
        expected[i % 4].insert(expected[i % 4].begin(), key);
    }
    check();
    for (int i = 0; i < 1500; i++) {
        auto from = random() % 4, to = i < 200 ? from : (from + 1 + random() % 3) % 4;
        if (expected[from].empty()) {
            --i;
            continue;
        }
        auto index = random() % expected[from].size();
        auto& src = expected[from];
        Key key = src[index];
        src.erase(src.begin() + index);
        auto& dst = expected[to];
        auto gap = random() % (dst.size() + 1);
        dst.insert(dst.begin() + gap, key);
        model.move(key, to, gap + (from == to && gap > index));
        if (i % 5 == 0 && model.localApps.contains(key)) {
            auto app = model.localApps.at(key);
            assert(model.eraseLocal(key));
            auto replacement = newLocalKey();
            assert(model.addLocal(replacement, app, to, gap));
            assert(!model.eraseLocal(key));
            dst[gap] = replacement;
        }
        if (i % 50 == 0) {
            save(model, path);
            model = load(path);
        }
        check();
    }
    for (int i = 0; i < 20; ++i) {
        auto [local, app] = *model.localApps.begin();
        pins.push_back(app.target());
        for (auto& g : expected)
            std::replace(g.begin(), g.end(), local, pins.back());
        assert(model.reconcile(pins));
        check();
    }
    model.remove(2);
    assert(model.localApps.size() == 200);
    model.locked = true;
    assert(!model.addLocal(newLocalKey(), {L"blocked", L"blocked"}, 0, 0));
    assert(appmenu::identify(L"从开始菜单中移除").action == appmenu::Start);
    {
        LayoutWriter writer;
        for (int i = 0; i < 100; ++i) {
            model.groups.front().title = std::to_wstring(i);
            writer.submit(model, path);
        }
        writer.flush();
        assert(!writer.failed && load(path).groups.front().title == L"99");
    }
    // 外部固定仅接管同一身份，取消固定后不能恢复旧本地记录。
    Layout lifecycle;
    lifecycle.add(L"Group");
    auto key = newLocalKey();
    LocalApp entry{L"Vendor.Product_family!App", L"Same"};
    assert(lifecycle.addLocal(key, entry, 0, 0));
    lifecycle.runAsAdmin.insert(key);
    assert(!lifecycle.addLocal(newLocalKey(), {L"vendor.PRODUCT_family!App", L"Localized"}, 0, 0));
    auto sibling = newLocalKey();
    assert(lifecycle.addLocal(sibling, {L"Vendor.Product_family!Other", L"Same"}, 0, 1));
    lifecycle.groups[0].collapsed = true;
    auto pin = entry.target();
    assert(lifecycle.reconcile({pin}));
    assert(lifecycle.groups[0].collapsed && lifecycle.groups[0].items[0] == pin);
    assert(lifecycle.runAsAdmin.contains(pin) && !lifecycle.runAsAdmin.contains(key));
    assert(lifecycle.reconcile({}));
    assert(!lifecycle.hasApp(entry.id) && lifecycle.localApps.contains(sibling));
    lifecycle.remove(0);
    assert(lifecycle.groups.back().items == std::vector<Key>{sibling});
    auto bad = dir / L"corrupt.json";
    std::ofstream(bad) << R"({"groups":[],"monitors":[],"localApps":{"local:orphan":{}}})";
    bool rejected = false;
    try {
        load(bad);
    } catch (...) {
        rejected = true;
    }
    assert(rejected && fs::file_size(bad) > 0);
    Layout legacy;
    legacy.add(L"Migration");
    legacy.groups[0].items = {L"tile-W~a"};
    save(legacy, path);
    std::ifstream stream(path, std::ios::binary);
    std::string layout(std::istreambuf_iterator<char>(stream), {});
    stream.close();
    auto data = json::JsonObject::Parse(
        LR"({"entries":[{"id":"candidate","name":"Test","slot":0,"group":0,"queued":true}]})");
    data.SetNamedValue(L"layout", JsonValue::CreateStringValue(winrt::to_hstring(layout)));
    std::ofstream(dir / L"local-pins.json", std::ios::binary) << winrt::to_string(data.Stringify());
    importLegacy(legacy, path);
    assert(load(path).localApps.size() == 1 && legacy.groups[0].items.front().starts_with(L"local:"));
    assert(fs::exists(dir / L"layout.pre-import.json") && fs::exists(dir / L"local-pins.pre-import.json"));
    assert(!fs::exists(dir / L"local-pins.json"));
    fs::remove_all(dir);
    puts("Dual layout seed 73142: 220 apps, 1500 moves, 30 reloads, 20 conversions and legacy import passed");
}