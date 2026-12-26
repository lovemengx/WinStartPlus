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
std::stop_source checkStop{std::nostopstate};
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
    checkStop = std::stop_source{};
    return background([stop = checkStop.get_token()] {
        winrt::init_apartment();
        struct Apartment {
            ~Apartment() {
                winrt::uninit_apartment();
            }
        } apartment;
        return check(parseVersion(WSP_WIDE(WSP_VERSION_TEXT)).value(), stop);
    });
}
void request(HWND w) {
    if (installing || showing || downloading.valid() || checking.valid() || installed)
        return;
    if (SetTimer(w, poll, 100, nullptr)) {
        try {
            checking = latestReleases();
            return;
        } catch (...) {
            KillTimer(w, poll);
        }
    }
    if (auto notify = std::exchange(manualNotice, nullptr))
        notify(tr(L"无法启动版本检查，请稍后重试。", L"Could not start the update check. Try again later."));
}
void beginRestart(HWND w) {
    installed = true;
    publish(w, footerUpdate::restarting);
    if (!SetTimer(w, poll, 450, nullptr))
        DestroyWindow(w);
}
void failure(HWND w, const wchar_t* reason) {
    publish(w, footerUpdate::available);
    MessageBoxW(w, reason, L"WinStartPlus", MB_ICONERROR);
}
} // namespace

void cancelCheck() {
    checkStop.request_stop();
}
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
    cancelCheck();
    checking = {};
    if (refresh) {
        try {
            checking = latestReleases();
        } catch (...) {
            pendingDialog = showing = false;
            failure(w, tr(L"无法启动版本检查，请稍后重试。",
                          L"Could not start the update check. Try again later."));
            return;
        }
    }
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
        progress.reset();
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
    cancelCheck();
    checking = {};
    showing = false;
    if (result != IDOK || !IsWindow(w) || offers.empty())
        return;
    if (!offers.begin()->second.installable()) {
        failure(w, tr(L"发布文件或校验值不可用，无法安全升级。", L"Missing release file or checksum."));
        return;
    }
    // 轮询负责回收提权进程和共享映射，必须先确保能收到进度通知。
    if (!SetTimer(w, poll, 100, nullptr)) {
        failure(w, tr(L"无法启动升级，请稍后重试。", L"Could not start the update. Try again later."));
        return;
    }
    showing = true;
    try {
        auto mode = startInstall(w, offers.begin()->second);
        showing = false;
        if (mode == Install::Cancelled) {
            KillTimer(w, poll);
            return;
        }
        if (mode == Install::Pending) {
            installing = true;
        } else if (mode == Install::Direct) {
            progress = std::make_shared<std::atomic_int>(footerUpdate::downloading);
            downloading = background([r = offers.begin()->second, state = progress] {
                return download(r, [state](int value) { state->store(value); });
            });
        }
        if (installing || downloading.valid()) {
            publish(w, footerUpdate::downloading);
            return;
        }
    } catch (...) {
        showing = false;
    }
    KillTimer(w, poll);
    progress.reset();
    failure(w, tr(L"无法启动升级程序，请检查权限或手动升级。",
                  L"Could not start the updater. Check permissions or update manually."));
}
} // namespace plusmenu::update
