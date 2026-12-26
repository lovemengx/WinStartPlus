#include "../../src/update/controller.h"
#include "../../src/update/elevation.h"
#include "../../src/update/dialog.h"
#include "../../src/update/installer.h"
#include "../../src/identity.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <stdexcept>

namespace plusmenu::update {
// 用固定的发布顺序运行真实控制器，不访问 GitHub、不弹窗、不替换测试机上的程序。
std::atomic_int requests{}, downloads{};
Install startInstall(HWND, const Release&) {
    assert(!canCheckNow());
    static int attempts = 0;
    return ++attempts == 1 ? Install::Cancelled : Install::Direct;
}
Install pollInstall(int&) {
    std::abort();
}
int dialogs = 0, notices = 0;
Releases check(Version, std::stop_token) {
    const int step = ++requests;
    if (step == 3)
        throw std::runtime_error("offline");
    if (step == 4)
        return {};
    Releases result;
    for (unsigned patch : {15u, 16u}) {
        if (patch == 16 && (step == 1 || step == 7))
            continue;
        auto& r = result[{0, 5, patch}];
        r.tag = L"v0.5." + std::to_wstring(patch);
        r.digest = L"sha256:" + std::wstring(64, patch == 16 ? L'b' : L'a');
        r.size = patch;
        if (step == 6) {
            r.notes = L"same version, different release text";
            r.source = L"gh-proxy.com";
        }
        if (step == 8)
            r.source = L"cdn.gh-proxy.org";
        if (step == 9)
            r.source = L"gitee.com";
    }
    return result;
}
INT_PTR showDialog(HWND owner, const Releases& releases, ReviewPoll review) {
    ++dialogs;
    assert(!canCheckNow() && downloads == 0);
    assert(releases.size() == (dialogs == 5 ? 1u : 2u));
    if (dialogs == 1) {
        assert(!review); // 托盘检查已经获取了最新列表。
        return IDCANCEL;
    }
    assert(review);
    auto state = Refresh::Pending;
    for (int i = 0; i < 500 && state == Refresh::Pending; ++i) {
        Sleep(10);
        state = review(owner);
    }
    if (dialogs == 2)
        assert(state == Refresh::Failed && releases.size() == 2);
    if (dialogs == 3)
        assert(state == Refresh::Withdrawn && releases.empty());
    if (dialogs == 4)
        assert(state == Refresh::Retained && releases.size() == 2);
    if (dialogs == 6) {
        assert(state == Refresh::Unchanged && releases.begin()->second.source == L"gitee.com");
        return IDOK;
    }
    if (dialogs == 5) {
        assert(state == Refresh::Newer && releases.size() == 2);
        assert(releases.begin()->second.source == L"cdn.gh-proxy.org");
        assert(releases.begin()->second.tag == L"v0.5.16" && releases.rbegin()->second.tag == L"v0.5.15");
        return IDOK;
    }
    return IDCANCEL;
}
std::string download(const Release& r, const Progress&) {
    assert(r.tag == L"v0.5.16" && r.size == 16 && dialogs == 6);
    ++downloads;
    return "new";
}
fs::path previous() {
    return {};
}
fs::path executable() {
    return {};
}
bool replace(const fs::path&, const fs::path&, const Release& r, std::string_view bytes) {
    assert(r.tag == L"v0.5.16" && bytes == "new");
    return true;
}
template <typename Done> void waitFor(HWND w, Done done) {
    for (int i = 0; i < 500 && !done(); ++i) {
        Sleep(10);
        timer(w, poll);
        timer(w, openDialog);
    }
    assert(done());
}
} // namespace plusmenu::update

int main() {
    using namespace plusmenu::update;
    auto w = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    assert(w);
    auto target = [w] { return footerUpdate::target(UINT_PTR(GetPropW(w, updateProp))); };
    auto closed = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    assert(closed && DestroyWindow(closed));
    checkNow(closed, [](const wchar_t*) { ++notices; });
    assert(canCheckNow() && requests == 0 && notices == 1);
    notices = 0;
    start(w);
    waitFor(w, [&] { return target() == L"v0.5.15"; });
    checkNow(w, [](const wchar_t*) { ++notices; });
    waitFor(w, canCheckNow);
    assert(dialogs == 1 && requests == 2 && target() == L"v0.5.16");
    prompt(w);
    prompt(w);
    waitFor(w, canCheckNow);
    assert(dialogs == 2 && target() == L"v0.5.16");
    prompt(w);
    waitFor(w, canCheckNow);
    assert(!GetPropW(w, updateProp));
    timer(w, hourly);
    waitFor(w, [&] { return target() == L"v0.5.16"; });
    prompt(w);
    waitFor(w, canCheckNow);
    assert(dialogs == 4 && downloads == 0 && notices == 0);
    timer(w, hourly);
    waitFor(w, [&] { return target() == L"v0.5.15"; });
    prompt(w);
    waitFor(w, canCheckNow);
    assert(dialogs == 5 && downloads == 0 && target() == L"v0.5.16");
    prompt(w);
    waitFor(w, restarting);
    assert(target() == L"v0.5.16" && requests == 9 && downloads == 1 && dialogs == 6);
    DestroyWindow(w);
    puts("Update refresh, cancellation, offline, withdrawal and latest package tests passed");
}
