#include "controller.h"
#include "../identity.h"
#include "installer.h"
#include "dialog.h"
#include <future>
#include <thread>
#include <atomic>
#include <winrt/base.h>

namespace plusmenu::update {
namespace {
Releases offers;
std::future<Releases> checking;
std::future<std::string> downloading;
std::shared_ptr<std::atomic_int> progress;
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
void request(HWND w) {
    if (showing || downloading.valid() || checking.valid() || installed)
        return;
    checking = background([] {
        winrt::init_apartment();
        struct Apartment {
            ~Apartment() {
                winrt::uninit_apartment();
            }
        } apartment;
        return check(parseVersion(WSP_WIDE(WSP_VERSION_TEXT)).value());
    });
    SetTimer(w, poll, 100, nullptr);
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
static void display(HWND w);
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
    if (checking.valid()) {
        if (checking.wait_for(0s) != std::future_status::ready)
            return;
        KillTimer(w, poll);
        try {
            offers = checking.get();
            publish(w, offers.empty() ? 0 : footerUpdate::available);
        } catch (...) { /* 网络不可用时保留已有结果。 */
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
            installed = true;
            publish(w, footerUpdate::restarting);
            SetTimer(w, poll, 450, nullptr);
        } catch (...) {
            failure(w, tr(L"下载或校验失败，原版本未更改。请稍后重试。",
                          L"Download or verification failed. Please try again."));
        }
    } else if (installed)
        DestroyWindow(w);
}
void prompt(HWND w) {
    if (showing || offers.empty() || downloading.valid() || installed)
        return;
    showing = pendingDialog = true;
    // Windows 11 打开开始菜单时也可能由 SearchHost 持有键盘焦点。
    DWORD pid{};
    auto foreground = GetForegroundWindow();
    GetWindowThreadProcessId(foreground, &pid);
    wchar_t path[MAX_PATH]{};
    DWORD count = MAX_PATH;
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process) {
        QueryFullProcessImageNameW(process, 0, path, &count);
        CloseHandle(process);
    }
    if ((isStartHost(pid) || !_wcsicmp(std::filesystem::path(path).filename().c_str(), L"SearchHost.exe")) &&
        GetForegroundWindow() == foreground) {
        INPUT escape[2]{};
        for (auto& key : escape) {
            key.type = INPUT_KEYBOARD;
            key.ki.wVk = VK_ESCAPE;
        }
        escape[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, escape, sizeof(INPUT));
    }
    if (!SetTimer(w, openDialog, 220, nullptr))
        display(w);
}
static void display(HWND w) {
    KillTimer(w, openDialog);
    if (!pendingDialog)
        return;
    pendingDialog = false;
    auto result = showDialog(w, offers);
    showing = false;
    if (result != IDOK || !IsWindow(w))
        return;
    if (!offers.begin()->second.installable()) {
        failure(w, tr(L"发布文件或校验值不可用，无法安全升级。", L"Missing release file or checksum."));
        return;
    }
    checking = {};
    progress = std::make_shared<std::atomic_int>(footerUpdate::downloading);
    publish(w, footerUpdate::downloading);
    downloading = background([r = offers.begin()->second, state = progress] {
        return download(r, [state](int value) { state->store(value); });
    });
    SetTimer(w, poll, 100, nullptr);
}
} // namespace plusmenu::update
