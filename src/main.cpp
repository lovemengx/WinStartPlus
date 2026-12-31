#include "platform/startup.h"
#include "platform/catalog.h"
#include "platform/cleanup.h"
#include "platform/shortcuts.h"
#include "platform/start-menu.h"
#include "platform/host-status.h"
#include "platform/dll-cache.h"
#include "identity.h"
#include "update/controller.h"
#include "update/dialog.h"
#include "update/installer.h"
#include "update/elevation.h"
#include "update/migration.h"
#include <xamlom.h>
#include "platform/tile-request.h"
#include "admin/broker.h"
#include "admin/session-helper.h"
#include <shlobj.h>
#include <tlhelp32.h>
#include <filesystem>
#include <fstream>
#include <vector>
#include <utility>
#include <algorithm>
#include "platform/window-picker.h"

namespace fs = std::filesystem;
namespace {
HWND window;
NOTIFYICONDATAW tray{sizeof(tray)};
DWORD host = 0;
bool exitAndClean = false;
bool zh = true, preview = false, attached = false;
int retries = 0;
std::wstring status;
fs::path dll;
plusmenu::dllcache::Handle detached(nullptr, CloseHandle);
UINT taskbarCreated;
constexpr UINT_PTR startupTimer = 2, shortcutTimer = 3;
plusmenu::ShortcutQueue shortcuts;
plusmenu::WindowPicker picker;
plusmenu::TileRequest tileRequest;
constexpr UINT startupDurationMs = 1500;
bool startupPending = false;

void cancelStartupTimer() {
    startupPending = false;
    KillTimer(window, startupTimer);
}

const wchar_t* tr(const wchar_t* cn, const wchar_t* en) {
    return zh ? cn : en;
}

DWORD startProcess(HWND& h) {
    DWORD pid = 0;
    h = nullptr;
    while ((h = FindWindowExW(nullptr, h, L"Windows.UI.Core.CoreWindow", nullptr))) {
        GetWindowThreadProcessId(h, &pid);
        if (isStartHost(pid))
            return pid;
    }
    return 0;
}

fs::path cacheDirectory() {
    PWSTR local = nullptr;
    plusmenu::ScopeExit freePath([&] { CoTaskMemFree(local); });
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
        throw 1;
    return fs::path(local) / L"WinStartPlus";
}

fs::path unpack(const fs::path& dir) {
    fs::create_directories(dir);
    auto res = FindResourceW(nullptr, MAKEINTRESOURCEW(101), RT_RCDATA);
    auto bytes = static_cast<const char*>(LockResource(LoadResource(nullptr, res)));
    DWORD count = SizeofResource(nullptr, res);
    if (!count || !bytes)
        throw 2;
    auto file = dir / plusmenu::dllcache::filename(bytes, count);
    if (!fs::exists(file)) {
        auto temp = file.wstring() + L".tmp";
        std::ofstream out(fs::path(temp), std::ios::binary | std::ios::trunc);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.write(bytes, count);
        out.close();
        fs::rename(temp, file);
    }
    if (fs::file_size(file) != count)
        throw 3;
    std::vector<char> data(count);
    std::ifstream in(file, std::ios::binary);
    if (!in.read(data.data(), count) || !std::equal(data.begin(), data.end(), bytes))
        throw 4;
    return file;
}

void showNotice(const wchar_t* message) {
    cancelStartupTimer();
    auto notice = tray;
    notice.uFlags = NIF_INFO;
    notice.dwInfoFlags = NIIF_INFO;
    wcscpy_s(notice.szInfoTitle, L"WinStartPlus");
    wcsncpy_s(notice.szInfo, message, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &notice);
}

void report(std::wstring message, bool popup = false) {
    status = message;
    wcsncpy_s(tray.szTip, (L"WinStartPlus · " + message).c_str(), _TRUNCATE);
    tray.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &tray);
    if (popup && !preview)
        showNotice(message.c_str());
    SetWindowTextW(window, status.c_str());
}
void addIcon() {
    tray.hWnd = window;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray.uCallbackMessage = notifyTray;
    tray.hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                               LR_SHARED));
    Shell_NotifyIconW(NIM_ADD, &tray);
    report(status);
}
// 托盘进程只负责连接并监测宿主，所有 XAML 操作都在宿主的 UI 线程上执行。
void attach() {
    HWND source{};
    auto pid = startProcess(source);
    if (!pid) {
        host = 0;
        attached = false;
        report(tr(L"等待开始菜单", L"Waiting for Start"));
        return;
    }
    if (host == pid && !retries) {
        if (auto result = plusmenu::hostStatus::take(source))
            SendMessageW(window, notifyStatus, host, *result);
        return;
    }
    if (host != pid) {
        // 初次启动已清理过。宿主重启后再试一次。
        static bool seenHost = false;
        if (std::exchange(seenHost, true))
            plusmenu::dllcache::cleanup(dll.parent_path(), dll);
        retries = 5;
    }
    host = pid;
    attached = false;
    report(tr(L"正在等待开始菜单加载固定区", L"Waiting for Start to load pinned apps"));
    static auto xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static auto init = reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(
        GetProcAddress(xaml, "InitializeXamlDiagnosticsEx"));
    HRESULT hr = E_NOINTERFACE;
    if (init && isStartHost(host)) {
        for (int i = 1; i <= 4; ++i) {
            auto endpoint = L"VisualDiagConnection" + std::to_wstring(i);
            hr = init(endpoint.c_str(), host, L"", dll.c_str(), winStartPlusTap, L"");
            if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
                break;
        }
    }
    // 登录时宿主窗口可能先于 XAML 诊断端点出现。
    if (FAILED(hr) && --retries > 0)
        return;
    retries = 0;
    if (FAILED(hr)) {
        wchar_t error[200];
        swprintf_s(error, tr(L"无法连接原生菜单 (0x%08lX)", L"Start unavailable (0x%08lX)"), hr);
        report(error, true);
    }
}

// 托盘清理和升级重启共用。只处理当前会话、加载了本程序组件的系统开始菜单宿主。
bool releaseStartHost() {
    if (!host)
        return true;
    using plusmenu::dllcache::Handle;
    Handle process(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, host),
        CloseHandle);
    if (!process)
        return GetLastError() == ERROR_INVALID_PARAMETER;
    auto stopped = [&] { return WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0; };
    if (!isStartHost(host))
        return stopped();
    auto raw = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, host);
    if (raw == INVALID_HANDLE_VALUE)
        return stopped();
    Handle snapshot(raw, CloseHandle);
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Module32FirstW(raw, &entry); ok; ok = Module32NextW(raw, &entry)) {
        fs::path path(entry.szExePath);
        if (_wcsicmp(path.parent_path().c_str(), dll.parent_path().c_str()) ||
            !plusmenu::dllcache::candidate(path.filename().native()))
            continue;
        // Windows 负责重新启动自己的开始菜单宿主。不操作 Explorer 或其他会话。
        if (!TerminateProcess(process.get(), 0))
            return stopped();
        return WaitForSingleObject(process.get(), 3000) == WAIT_OBJECT_0;
    }
    return GetLastError() == ERROR_NO_MORE_FILES || stopped();
}

bool adminModeActive() {
    return !preview && plusmenu::admin::queryMode().status == plusmenu::admin::Status::Active;
}

DWORD runAdminHelper() {
    wchar_t exe[32768]{};
    auto length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (!length || length >= ARRAYSIZE(exe)) return ERROR_BAD_PATHNAME;
    auto args = L"--admin-enable " + std::to_wstring(GetCurrentProcessId());
    SHELLEXECUTEINFOW info{}; info.cbSize = sizeof(info); info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"runas"; info.lpFile = exe; info.lpParameters = args.c_str(); info.nShow = SW_SHOWNORMAL;
    auto started = ShellExecuteExW(&info);
    auto error = started ? ERROR_SUCCESS : GetLastError();
    if (started && info.hProcess) {
        WaitForSingleObject(info.hProcess, INFINITE); DWORD code{}; GetExitCodeProcess(info.hProcess, &code); CloseHandle(info.hProcess);
        if (code == 2) error = ERROR_CANCELLED;
        else if (code != 0) error = ERROR_GEN_FAILURE;
    }
    return error;
}

void enableAdminMode() {
    if (preview || !plusmenu::update::confirm(window, plusmenu::update::Confirmation::EnableAdmin))
        return;
    auto error = runAdminHelper();
    if (adminModeActive()) { report(tr(L"管理员增强模式已开启", L"Administrator enhanced mode is on"), true); return; }
    if (error != ERROR_CANCELLED)
        MessageBoxW(window, tr(L"未能开启管理员增强模式。登录启动设置未更改，普通功能仍可使用。", L"Could not turn on administrator enhanced mode. Login startup was not changed and normal features remain available."), L"WinStartPlus", MB_ICONERROR);
}

void disableAdminMode() {
    if (plusmenu::admin::disableApproved()) {
        report(tr(L"管理员增强模式已关闭", L"Administrator enhanced mode is off"), true);
        return;
    }
    MessageBoxW(window, tr(L"无法关闭管理员增强模式。请稍后重试；状态尚未改变。", L"Could not turn off administrator enhanced mode. Try again later; the state was not changed."), L"WinStartPlus", MB_ICONERROR);
}
void menu() {
    if (!IsWindowEnabled(window))
        return;
    enum {
        AutoStart = 1,
        CheckUpdates,
        About,
        ExitAndClean,
        AdminMode
    };
    std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)> menu(CreatePopupMenu(),
                                                                               DestroyMenu);
    auto m = menu.get();
    if (!m)
        return;
    const bool enabled = plusmenu::startup::enabled();
    const bool admin = adminModeActive();
    AppendMenuW(m, MF_STRING | (enabled ? MF_CHECKED : 0), AutoStart, tr(L"登录时启动", L"Start at login"));
    AppendMenuW(m, MF_STRING | (admin ? MF_CHECKED : 0) | (preview ? MF_GRAYED : 0), AdminMode,
                tr(L"管理员增强模式(实验)", L"Administrator enhanced mode (Experimental)"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    const bool canCheck = !preview && plusmenu::update::canCheckNow();
    AppendMenuW(m, MF_STRING | (canCheck ? MF_ENABLED : MF_GRAYED), CheckUpdates,
                tr(L"检查新版本", L"Check for updates"));
    AppendMenuW(m, MF_STRING, About, tr(L"关于此软件", L"About WinStartPlus"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ExitAndClean, tr(L"退出并清理", L"Exit and clean up"));
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(window);
    auto id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, window, nullptr);
    menu.reset();
    if (id == ExitAndClean) {
        if (!plusmenu::update::confirm(window, plusmenu::update::Confirmation::ExitAndClean))
            return;
        if (admin && !plusmenu::admin::disableApproved()) {
            MessageBoxW(window, tr(L"无法撤销管理员增强模式，已取消清理。", L"Could not revoke administrator enhanced mode; cleanup was cancelled."), L"WinStartPlus", MB_ICONERROR);
            return;
        }
        exitAndClean = true;
        DestroyWindow(window);
    } else if (id == CheckUpdates && canCheck) {
        plusmenu::update::checkNow(window, showNotice);
    } else if (id == About) {
        plusmenu::update::showAbout(window);
    } else if (id == AdminMode && !preview) {
        if (admin) disableAdminMode();
        else enableAdminMode();
    } else if (id == AutoStart) {
        if (enabled && !plusmenu::update::confirm(window, plusmenu::update::Confirmation::DisableStartup))
            return;
        if (plusmenu::startup::setEnabled(!enabled))
            MessageBoxW(window, tr(L"无法更新登录启动设置。", L"Failed to update login preference."),
                        L"WinStartPlus", MB_ICONERROR);
        else if (!enabled && plusmenu::startup::disabledByWindows()) {
            MessageBoxW(window,
                        tr(L"请在 Windows 启动应用设置中启用 WinStartPlus。",
                           L"Enable WinStartPlus in Windows Startup Apps settings."),
                        L"WinStartPlus", MB_ICONINFORMATION);
            ShellExecuteW(window, L"open", L"ms-settings:startupapps", nullptr, nullptr, SW_SHOWNORMAL);
        }
    }
}
// 仅当 Windows 拒绝跨屏移动时才请求授权。子进程只处理所选窗口，不接收程序路径或启动命令。
constexpr UINT requestMove = WM_APP + 31;
constexpr auto moveCommand = plusmenu::Authorization::moveCommand;
struct WindowMove {
    plusmenu::AppWindow app;
    HMONITOR monitor;

    bool valid() const {
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        return app.valid() && GetAncestor(app.hwnd, GA_ROOT) == app.hwnd && GetMonitorInfoW(monitor, &info) &&
               MonitorFromWindow(app.hwnd, MONITOR_DEFAULTTONEAREST) != monitor;
    }
};
WindowMove pendingMove{};

void queueMove(plusmenu::AppWindow app, HMONITOR monitor) {
    pendingMove = {app, monitor};
    if (!PostMessageW(window, requestMove, 0, 0))
        pendingMove = {};
}

void authorizeMove(WindowMove move) {
    if (!move.valid())
        return;
    // 代理在处理移动请求时会核验授权，先查询再连接会撞上单实例管道的重建间隙。
    if (!preview) {
        auto result = plusmenu::admin::moveApproved(move.app.hwnd, move.app.pid, move.monitor);
        if (result == plusmenu::admin::Status::Ok)
            return;
        if (result == plusmenu::admin::Status::OutcomeUnknown) {
            showNotice(tr(L"无法确认移动结果，请检查窗口所在屏幕。",
                          L"Could not confirm the move. Check which display the window is on."));
            return;
        }
        if (result != plusmenu::admin::Status::Disabled && result != plusmenu::admin::Status::Unavailable &&
            result != plusmenu::admin::Status::NotAuthorized) {
            showNotice(tr(L"无法移动该管理员窗口。", L"Could not move this elevated window."));
            move.app.activate();
            return;
        }
    }
    AllowSetForegroundWindow(move.app.pid);
    auto error = plusmenu::Authorization::moveWindow(move.app.hwnd, move.app.pid, move.monitor);
    if (error) {
        if (error != ERROR_CANCELLED)
            showNotice(tr(L"无法授权移动窗口，已在原屏幕切换。",
                          L"Could not authorize the move. Switching on the original display."));
        move.app.activate();
    }
}

int moveWindowOnce(const wchar_t* args) {
    UINT_PTR handle{}, monitor{};
    DWORD pid{};
    wchar_t extra{};
    if (swscanf_s(args, L"%llu %lu %llu%c", &handle, &pid, &monitor, &extra, 1u) != 3)
        return 1;
    WindowMove move{{HWND(handle), pid}, HMONITOR(monitor)};
    if (!move.valid())
        return 1;
    if (!move.app.activate(move.monitor))
        move.app.activate();
    // 异步窗口移动由目标线程执行，完成后再归还前台焦点。
    for (int i = 0; i < 40 && move.app.valid(); ++i) {
        if (!IsIconic(move.app.hwnd) &&
            MonitorFromWindow(move.app.hwnd, MONITOR_DEFAULTTONULL) == move.monitor)
            return 0;
        Sleep(25);
    }
    return 1;
}

static std::vector<ULONG> catalogSubscriptions;
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == taskbarCreated && taskbarCreated) {
        addIcon();
        return 0;
    }
    switch (msg) {
    case requestMove:
        authorizeMove(std::exchange(pendingMove, WindowMove{}));
        return 0;
    case WM_COPYDATA: {
        auto data = reinterpret_cast<const COPYDATASTRUCT*>(l);
        auto sender = reinterpret_cast<HWND>(w);
        DWORD pid{};
        if (!host || !GetWindowThreadProcessId(sender, &pid) || pid != host || !data || !data->lpData || !data->cbData)
            return FALSE;
        if (sender != GetForegroundWindow() ||
            (data->dwData != pickerLight && data->dwData != pickerDark) ||
            data->cbData % sizeof(plusmenu::AppWindow))
            return FALSE;
        try {
            std::vector<plusmenu::AppWindow> apps(data->cbData / sizeof(plusmenu::AppWindow));
            memcpy(apps.data(), data->lpData, data->cbData);
            std::erase_if(apps, [](const auto& app) {
                return app.pid == GetCurrentProcessId() || app.pid == host ||
                       GetAncestor(app.hwnd, GA_ROOT) != app.hwnd;
            });
            const auto single = apps.size() == 1 ? apps.front().hwnd : nullptr;
            picker.show(GetModuleHandleW(nullptr), std::move(apps), data->dwData == pickerDark,
                        tr(L"切换至正在运行", L"Switch to running window"),
                        MonitorFromWindow(sender, MONITOR_DEFAULTTONEAREST), h, queueMove);
            // 单窗口不创建选择器，告知前台宿主请求已受理。
            if (single && pendingMove.app.hwnd == single)
                return TRUE;
            return reinterpret_cast<LRESULT>(picker.handle());
        } catch (...) {
            return FALSE;
        }
    }
    case observeCatalog: {
        if (!host || w != host || GetPropW(h, appsRevision))
            return 0;
        for (auto folder : {&FOLDERID_Programs, &FOLDERID_CommonPrograms, &FOLDERID_AppsFolder}) {
            PIDLIST_ABSOLUTE root{};
            if (SUCCEEDED(SHGetKnownFolderIDList(*folder, KF_FLAG_DEFAULT, nullptr, &root))) {
                SHChangeNotifyEntry entry{root, TRUE};
                auto cookie = SHChangeNotifyRegister(
                    h, SHCNRF_ShellLevel | SHCNRF_InterruptLevel | SHCNRF_NewDelivery,
                    SHCNE_DELETE | SHCNE_RMDIR | SHCNE_RENAMEITEM | SHCNE_CREATE | SHCNE_UPDATEDIR,
                    notifyAppCatalogChange, 1, &entry);
                CoTaskMemFree(root);
                if (cookie)
                    catalogSubscriptions.push_back(cookie);
            }
        }
        SetPropW(h, appsRevision, HANDLE(GetTickCount64()));
        return 0;
    }
    case notifyAppCatalogChange:
        SetPropW(h, appsRevision, HANDLE(GetTickCount64()));
        return 0;
    case notifyCatalog:
        if (host && w == host && HWND(l) == GetForegroundWindow()) {
            DWORD owner{};
            if (GetWindowThreadProcessId(HWND(l), &owner) && owner == host)
                return plusmenu::catalog::start(host);
        }
        return 0;
    case notifyAdminTile: {
        try {
            auto key = tileRequest.receive(host);
            if (key.empty() || !isStartHost(host))
                return FALSE;
            // 及时释放宿主的发送线程，授权或系统 UAC 由托盘独立等待。
            ReplyMessage(TRUE);
            DWORD child{};
            auto result = preview ? plusmenu::admin::Status::Disabled : plusmenu::admin::launchApproved(key, child);
            if (result == plusmenu::admin::Status::Ok)
                return TRUE;
            if (result == plusmenu::admin::Status::OutcomeUnknown) {
                showNotice(tr(L"启动结果暂无法确认，请先检查应用是否已经运行。", L"The launch result is uncertain. Check whether the app is already running before retrying."));
                return TRUE;
            }
            if (result == plusmenu::admin::Status::Disabled || result == plusmenu::admin::Status::Unavailable ||
                result == plusmenu::admin::Status::NotAuthorized) {
                auto error = plusmenu::Authorization::launchTile(key);
                if (error && error != ERROR_CANCELLED)
                    showNotice(tr(L"无法以管理员身份运行此应用。", L"Could not run this app as administrator."));
                return TRUE;
            }
            showNotice(tr(L"管理员增强模式未能启动此应用。", L"Administrator enhanced mode could not launch this app."));
            return TRUE;
        } catch (...) {
            return FALSE;
        }
    }
    case notifyShortcut:
        if (!host || w != host || !shortcuts.request(l, GetTickCount64()))
            return 0;
        if (plusmenu::dismissStart(GetForegroundWindow()) &&
            SetTimer(h, shortcutTimer, plusmenu::startDismissMs, nullptr))
            return 0;
        w = shortcutTimer;
        [[fallthrough]];
    case WM_TIMER:
        if (w == shortcutTimer) {
            KillTimer(h, shortcutTimer);
            auto command = shortcuts.take();
            if (command != plusmenu::Shortcut::none && !plusmenu::openShortcut(h, command))
                showNotice(tr(L"无法打开系统工具。", L"Could not open the system tool."));
        } else if (w == startupTimer) {
            if (startupPending) {
                cancelStartupTimer();
                // Windows 11 忽略 uTimeout，使用空通知撤回启动气泡。
                auto clear = tray;
                clear.uFlags = NIF_INFO;
                clear.szInfo[0] = clear.szInfoTitle[0] = 0;
                Shell_NotifyIconW(NIM_MODIFY, &clear);
            }
        } else if (w == 1)
            attach();
        else
            plusmenu::update::timer(h, w);
        return 0;
    case notifyUpdate:
        if (host && DWORD(w) == host)
            plusmenu::update::prompt(h);
        return 0;
    case notifyTray:
        if (startupPending && l == NIN_BALLOONSHOW)
            SetTimer(h, startupTimer, startupDurationMs, nullptr);
        if (l == WM_RBUTTONUP || l == WM_LBUTTONUP)
            menu();
        return 0;
    case notifyStatus:
        if (!host || DWORD(w) != host)
            return 0;
        attached = l == 0;
        if (attached)
            report(tr(L"原生增强已启用", L"Native enhancement active"));
        else {
            wchar_t error[128]{};
            swprintf_s(error, tr(L"增强已停止，错误 0x%08lX", L"Enhancement stopped (0x%08lX)"), DWORD(l));
            report(error, true);
        }
        return 0;
    case WM_DESTROY:
        for (auto cookie : catalogSubscriptions)
            SHChangeNotifyDeregister(cookie);
        RemovePropW(h, appsRevision);
        picker.close();
        plusmenu::update::cancelCheck();
        if (attached)
            detached.reset(CreateEventW(nullptr, TRUE, FALSE, teardownEventName(h).c_str()));
        RemovePropW(h, updateProp);
        RemovePropW(h, stateProp);
        RemovePropW(h, probeProp);
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
} // namespace
int WINAPI wWinMain(HINSTANCE app, HINSTANCE, LPWSTR args, int) try {
    constexpr std::wstring_view migration = plusmenu::update::migrationCommand;
    if (std::wstring_view(args).starts_with(migration))
        return plusmenu::update::migrationWorker(args + migration.size());
    constexpr std::wstring_view serviceMode=L"--admin-service";
    if (std::wstring_view(args).starts_with(serviceMode))
        return plusmenu::admin::serviceMain();
    constexpr std::wstring_view sessionMode=L"--admin-session ";
    if (std::wstring_view(args).starts_with(sessionMode))
        return plusmenu::admin::sessionHelperMain(args+sessionMode.size());
    constexpr std::wstring_view enableMode=L"--admin-enable ";
    if (std::wstring_view(args).starts_with(enableMode))
        return plusmenu::admin::enableHelperMain(args+enableMode.size());
    if (std::wstring_view(args).starts_with(moveCommand))
        return moveWindowOnce(args+moveCommand.size());
    constexpr auto command = plusmenu::Authorization::installCommand;
    if (std::wstring_view(args).starts_with(command))
        return plusmenu::update::installWorker(args + command.size());
    zh = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    preview = !wcscmp(args, L"--preview");
    if (!wcscmp(args, L"--cleanup-dlls")) {
        try {
            plusmenu::dllcache::cleanup(cacheDirectory());
        } catch (...) {
        }
        return 0;
    }
    auto prior = FindWindowW(controllerClass, nullptr);
    if (!wcscmp(args, L"--exit")) {
        if (prior)
            PostMessageW(prior, WM_CLOSE, 0, 0);
        return 0;
    }
    if (prior) {
        if (!*args && plusmenu::update::canMigrate(prior)) {
            using plusmenu::update::Migration;
            if (MessageBoxW(nullptr,
                            tr(L"检测到旧版和管理员增强服务。是否在原位置升级并保留管理员增强？"
                               L"\n请确认新版来自可信来源。Windows 将请求一次管理员授权。",
                               L"Upgrade the running version in place and keep administrator mode?\n"
                               L"Only continue if you trust this copy. Windows will ask for permission once."),
                            brand, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
                return 0;
            auto result = plusmenu::update::migrate(prior);
            if (result == Migration::Updated || result == Migration::Cancelled)
                return 0;
            auto message = tr(L"升级未完成，请检查程序、服务和系统临时目录中的备份。",
                              L"Upgrade incomplete. Check the app, service and system temporary backups.");
            if (result == Migration::Restored)
                message = tr(L"升级失败，已恢复旧版及管理员增强。",
                             L"Upgrade failed. Previous version and administrator mode restored.");
            if (result == Migration::Unchanged)
                message = tr(L"未能验证或关闭旧版。未替换程序文件。",
                             L"Could not verify or close the old version. No files replaced.");
            MessageBoxW(nullptr, message, brand, MB_ICONERROR);
            return 1;
        }
        PostMessageW(prior, notifyTray, 1, WM_RBUTTONUP);
        return 0;
    }
    auto mutex = CreateMutexW(nullptr, FALSE, L"Local\\WinStartPlus-b27e96dc");
    const auto error = GetLastError();
    plusmenu::dllcache::Handle instance(mutex, CloseHandle);
    if (!instance || error == ERROR_ALREADY_EXISTS)
        return 1;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    plusmenu::ScopeExit apartment([] { CoUninitialize(); });
    const auto dir = cacheDirectory();
    dll = unpack(dir);
    // 其他会话的清理进程也不能删除当前正在使用或等待加载的组件。
    auto raw = CreateFileW(dll.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
        throw 5;
    plusmenu::dllcache::Handle inUse(raw, CloseHandle);
    plusmenu::dllcache::cleanup(dir, dll);
    WNDCLASSW wc{};
    wc.hInstance = app;
    wc.hIcon = LoadIconW(app, MAKEINTRESOURCEW(1));
    wc.lpfnWndProc = proc;
    wc.lpszClassName = controllerClass;
    RegisterClassW(&wc);
    window =
        CreateWindowW(controllerClass, L"WinStartPlus", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, app, nullptr);
    if (!window)
        return 2;
    plusmenu::update::cleanupPrevious(args);
    if (preview)
        SetPropW(window, probeProp, HANDLE(1));
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    addIcon();
    TOKEN_ELEVATION elevation{};
    DWORD tokenBytes{};
    if (!preview && (!GetTokenInformation(GetCurrentProcessToken(), TokenElevation, &elevation,
                                          sizeof(elevation), &tokenBytes) ||
                     elevation.TokenIsElevated || !tileRequest.listen()))
        showNotice(tr(L"管理员磁贴启动不可用。", L"Administrator tile launch is unavailable."));
    const bool migrated = !wcscmp(args, L"--migrated");
    if (migrated && !adminModeActive()) {
        DestroyWindow(window);
        return 1;
    }
    const bool updated = migrated || std::wstring_view(args).starts_with(L"--updated ");
    if (!updated && !preview) {
        report(tr(L"程序已启动。", L"WinStartPlus has started."), true);
        startupPending = true;
        SetTimer(window, startupTimer, startupDurationMs, nullptr);
    }
    SetTimer(window, 1, 2000, nullptr);
    if (!preview)
        plusmenu::update::start(window);
    SetPropW(window, stateProp, HANDLE(1));
    attach();
    if (updated) {
        auto message = std::wstring(tr(L"升级成功，当前版本为 ", L"Successfully updated to ")) + brand;
        showNotice(message.c_str());
    }
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    // 退出或自更新时给 UI 线程留出撤销事件和控件的时间；宿主无响应时不阻塞退出。
    if (detached)
        WaitForSingleObject(detached.get(), 750);
    inUse.reset();
    bool restart = plusmenu::update::restarting();
    bool pending = plusmenu::dllcache::cleanup(dir);
    if (restart || (pending && exitAndClean)) {
        const bool released = releaseStartHost();
        pending = plusmenu::dllcache::cleanup(dir);
        // 其他会话仍可能占用磁盘文件。仅本会话的宿主影响新版加载。
        if (restart && !released) {
            restart = false;
            const bool restored = plusmenu::update::rollback();
            MessageBoxW(
                nullptr,
                restored
                    ? tr(L"无法释放旧版组件，已恢复旧版。请重新登录后再试。",
                         L"Could not release the old component. Previous version restored. Sign in again.")
                    : tr(L"无法释放旧版组件，回滚失败。请检查临时目录中的 WinStartPlus-Update-*.bak。",
                         L"Cleanup and rollback failed. Check WinStartPlus-Update-*.bak in the temporary "
                         L"folder."),
                L"WinStartPlus", MB_ICONERROR);
        } else if (!restart && pending)
            MessageBoxW(nullptr,
                        tr(L"部分组件仍被占用或无法删除。请注销后重新登录再清理。",
                           L"Some components could not be removed. Sign out and back in before retrying."),
                        L"WinStartPlus", MB_OK | MB_ICONWARNING);
    }
    if (pending && !preview && !plusmenu::startup::enabled())
        plusmenu::startup::scheduleCacheCleanup();
    instance.reset();
    if (restart)
        plusmenu::update::restart();
    return 0;
} catch (...) {
    MessageBoxW(nullptr,
                tr(L"无法读取或释放 WinStartPlus 组件。", L"Could not read or extract WinStartPlus."),
                L"WinStartPlus", MB_ICONERROR);
    return 1;
}
