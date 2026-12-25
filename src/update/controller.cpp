#include "controller.h"
#include "../identity.h"
#include "../platform/start-menu.h"
#include "installer.h"
#include "elevation.h"
#include "dialog.h"
#include <algorithm>
#include <future>
#include <thread>
#include <atomic>
#include <utility>
#include <winrt/base.h>

namespace plusmenu::update {
namespace {
Releases offers;
void (*manualNotice)(const wchar_t*) = nullptr;
std::future<Releases> checking;
std::future<std::string> downloading;
std::shared_ptr<std::atomic_int> progress;
bool installing = false;
bool showing = false, pendingDialog = false, installed = false;
const wchar_t* tr(const wchar_t* cn, const wchar_t* en) {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE ? cn : en;
}
void publish(HWND w, int state) {
    if (state) {
        auto [major, minor, patch] = offers.begin()->first;
        SetPropW(w, updateProp, HANDLE(footerUpdate::pack(major, minor, patch, state)));
    } else
        RemovePropW(w, updateProp);
}
template <typename F> auto background(F run) {
    std::packaged_task<decltype(run())()> task(std::move(run));
    auto result = task.get_future();
    std::thread(std::move(task)).detach();
    return result;
}
std::future<Releases> latestReleases() {
    return background([] {
        winrt::init_apartment();
        struct Apartment {
            ~Apartment() {
                winrt::uninit_apartment();
            }
        } apartment;
        return check(parseVersion(WSP_WIDE(WSP_VERSION_TEXT)).value());
    });
}
void request(HWND w) {
    if (installing || showing || downloading.valid() || checking.valid() || installed)
        return;
    checking = latestReleases();
    SetTimer(w, poll, 100, nullptr);
}
void beginRestart(HWND w) {
    installed = true;
    publish(w, footerUpdate::restarting);
    SetTimer(w, poll, 450, nullptr);
}
void failure(HWND w, const wchar_t* reason) {
    publish(w, footerUpdate::available);
    MessageBoxW(w, reason, L"WinStartPlus", MB_ICONERROR);
}
} // namespace

bool restarting() {
    return installed;
}
void start(HWND w) {
    SetTimer(w, hourly, 3600000, nullptr);
    request(w);
}
bool canCheckNow() {
    return !installing && !manualNotice && !showing && !downloading.valid() && !installed;
}
void checkNow(HWND w, void (*notify)(const wchar_t*)) {
    if (!canCheckNow())
        return;
    // 启动或定时检查尚未结束时，共用该请求，只反馈一次。
    manualNotice = notify;
    request(w);
}
static void display(HWND w);
static void open(HWND w, bool refresh) {
    showing = pendingDialog = true;
    KillTimer(w, poll);
    checking = refresh ? latestReleases() : std::future<Releases>{};
    dismissStart(GetForegroundWindow());
    if (!SetTimer(w, openDialog, startDismissMs, nullptr))
        display(w);
}
void timer(HWND w, WPARAM id) {
    if (id == openDialog) {
        display(w);
        return;
    }
    if (id == hourly) {
        request(w);
        return;
    }
    if (id != poll || showing)
        return;
    using namespace std::chrono_literals;
    if (installing) {
        int value{};
        auto result = pollInstall(value);
        if (result == Install::Pending) {
            publish(w, value);
            return;
        }
        installing = false;
        KillTimer(w, poll);
        if (result == Install::Ready)
            beginRestart(w);
        else
            failure(w, tr(L"升级失败，请检查网络和安装目录权限后重试。",
                          L"Update failed. Check your connection and installation folder permissions."));
    } else if (checking.valid()) {
        if (checking.wait_for(0s) != std::future_status::ready)
            return;
        KillTimer(w, poll);
        auto notify = std::exchange(manualNotice, nullptr);
        try {
            offers = checking.get();
        } catch (...) {
            // 保留上次的底栏提醒。后台检查失败不打扰用户。
            if (notify)
                notify(tr(L"检查新版本失败，请检查网络连接或稍后重试。",
                          L"Could not check for updates. Check your connection or try again later."));
            return;
        }
        publish(w, offers.empty() ? 0 : footerUpdate::available);
        if (notify) {
            if (offers.empty())
                notify(tr(L"当前已是最新版本。", L"WinStartPlus is up to date."));
            else
                open(w, false);
        }
    } else if (downloading.valid()) {
        publish(w, progress->load());
        if (downloading.wait_for(0s) != std::future_status::ready)
            return;
        KillTimer(w, poll);
        try {
            auto bytes = downloading.get();
            if (!replace(executable(), previous(), offers.begin()->second, bytes)) {
                failure(w, tr(L"无法验证或替换程序，请检查目录写入权限后重试。",
                              L"Could not verify or replace the application. Check folder permissions."));
                return;
            }
            beginRestart(w);
        } catch (...) {
            failure(w, tr(L"下载或校验失败，原版本未更改。请稍后重试。",
                          L"Download or verification failed. Please try again."));
        }
    } else if (installed)
        DestroyWindow(w);
}
void prompt(HWND w) {
    if (installing || showing || offers.empty() || downloading.valid() || installed)
        return;
    manualNotice = nullptr;
    open(w, true);
}
// 由模态窗口的定时器轮询。只有版本变新才重绘说明，保留原来的阅读位置。
static Refresh pollReview(HWND w) {
    using namespace std::chrono_literals;
    if (checking.wait_for(0s) != std::future_status::ready)
        return Refresh::Pending;
    Releases fresh;
    try {
        fresh = checking.get();
    } catch (...) {
        return Refresh::Failed;
    }
    if (fresh.empty() || fresh.begin()->first < offers.begin()->first) {
        offers = std::move(fresh);
        publish(w, offers.empty() ? 0 : footerUpdate::available);
        return Refresh::Withdrawn;
    }
    const bool newer = fresh.begin()->first > offers.begin()->first;
    // 同一版本不重绘说明。只有展示内容一致时，才把来源切换到本次成功的站点。
    const bool retain = !newer && !std::equal(offers.begin(), offers.end(), fresh.begin(), fresh.end(),
                                              [](const auto& a, const auto& b) {
                                                  return a.first == b.first &&
                                                         a.second.name == b.second.name &&
                                                         a.second.notes == b.second.notes;
                                              });
    offers = std::move(fresh);
    publish(w, footerUpdate::available);
    if (retain)
        return Refresh::Retained;
    return newer ? Refresh::Newer : Refresh::Unchanged;
}
static void display(HWND w) {
    KillTimer(w, openDialog);
    if (!pendingDialog)
        return;
    pendingDialog = false;
    auto result = showDialog(w, offers, checking.valid() ? pollReview : nullptr);
    // 取消时丢弃本次结果，后台任务不持有窗口或发布列表。
    checking = {};
    showing = false;
    if (result != IDOK || !IsWindow(w) || offers.empty())
        return;
    if (!offers.begin()->second.installable()) {
        failure(w, tr(L"发布文件或校验值不可用，无法安全升级。", L"Missing release file or checksum."));
        return;
    }
    showing = true;
    auto mode = startInstall(w, offers.begin()->second);
    showing = false;
    if (mode == Install::Cancelled)
        return;
    if (mode == Install::Failed) {
        failure(w, tr(L"无法启动升级程序，请检查权限或手动升级。",
                      L"Could not start the updater. Check permissions or update manually."));
        return;
    }
    if (mode == Install::Pending) {
        installing = true;
        publish(w, footerUpdate::downloading);
        SetTimer(w, poll, 100, nullptr);
        return;
    }
    progress = std::make_shared<std::atomic_int>(footerUpdate::downloading);
    publish(w, footerUpdate::downloading);
    downloading = background([r = offers.begin()->second, state = progress] {
        return download(r, [state](int value) { state->store(value); });
    });
    SetTimer(w, poll, 100, nullptr);
}
} // namespace plusmenu::update
