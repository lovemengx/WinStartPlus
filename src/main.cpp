#include "platform/startup.h"
#include "identity.h"
#include "update/controller.h"
#include "update/installer.h"
#include <xamlom.h>
#include <shellapi.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <vector>
#include <algorithm>

namespace fs = std::filesystem;
namespace {
HWND window;
NOTIFYICONDATAW tray{sizeof(tray)};
DWORD host = 0;
bool zh = true, preview = false, attached = false;
int retries = 0, waitCount = 0;
std::wstring status;
fs::path dll;
UINT taskbarCreated;
const wchar_t* tr(const wchar_t* cn, const wchar_t* en) {
    return zh ? cn : en;
}

DWORD startProcess() {
    DWORD pid = 0;
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, L"Windows.UI.Core.CoreWindow", nullptr))) {
        GetWindowThreadProcessId(h, &pid);
        if (isStartHost(pid))
            return pid;
    }
    return 0;
}

fs::path unpack() {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
        throw 1;
    fs::path dir = fs::path(local) / L"WinStartPlus";
    CoTaskMemFree(local);
    fs::create_directories(dir);
    auto res = FindResourceW(nullptr, MAKEINTRESOURCEW(101), RT_RCDATA);
    auto bytes = static_cast<const char*>(LockResource(LoadResource(nullptr, res)));
    DWORD count = SizeofResource(nullptr, res);
    if (!count || !bytes)
        throw 2;
    unsigned long long hash = 14695981039346656037ULL;
    for (DWORD i = 0; i < count; ++i)
        hash = (hash ^ static_cast<unsigned char>(bytes[i])) * 1099511628211ULL;
    auto file = dir / (L"WinStartPlus-" + std::to_wstring(hash) + L".dll");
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

void report(std::wstring message, bool popup = false) {
    status = message;
    wcsncpy_s(tray.szTip, (L"WinStartPlus · " + message).c_str(), _TRUNCATE);
    tray.uFlags = NIF_TIP;
    if (popup && !preview) {
        tray.uFlags |= NIF_INFO;
        tray.dwInfoFlags = NIIF_INFO;
        wcscpy_s(tray.szInfoTitle, L"WinStartPlus");
        wcsncpy_s(tray.szInfo, message.c_str(), _TRUNCATE);
    }
    Shell_NotifyIconW(NIM_MODIFY, &tray);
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
    auto pid = startProcess();
    if (!pid) {
        host = 0;
        report(tr(L"等待开始菜单", L"Waiting for Start"));
        return;
    }
    if (host == pid && !retries) {
        if (!attached && waitCount > 0 && --waitCount == 0)
            report(tr(L"未找到兼容的固定区，系统菜单保持原样。",
                      L"Pinned layout unavailable. Native Start retained."),
                   true);
        return;
    }
    if (host != pid)
        retries = 5;
    host = pid;
    attached = false;
    waitCount = 5;
    report(tr(L"正在检查原生布局", L"Checking layout"));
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
        waitCount = 0;
        wchar_t error[200];
        swprintf_s(error, tr(L"无法连接原生菜单 (0x%08lX)", L"Start unavailable (0x%08lX)"), hr);
        report(error, true);
    }
}

void menu() {
    enum {
        AutoStart = 1,
        Exit
    };
    auto m = CreatePopupMenu();
    const bool enabled = plusmenu::startup::enabled();
    AppendMenuW(m, MF_STRING | (enabled ? MF_CHECKED : 0), AutoStart, tr(L"登录时启动", L"Start at login"));
    AppendMenuW(m, MF_STRING, Exit, tr(L"退出", L"Exit"));
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(window);
    auto id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, window, nullptr);
    DestroyMenu(m);
    if (id == Exit)
        DestroyWindow(window);
    else if (id == AutoStart) {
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
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == taskbarCreated && taskbarCreated) {
        addIcon();
        return 0;
    }
    switch (msg) {
    case WM_TIMER:
        if (w == 1)
            attach();
        else
            plusmenu::update::timer(h, w);
        return 0;
    case notifyUpdate:
        if (host && DWORD(w) == host)
            plusmenu::update::prompt(h);
        return 0;
    case notifyTray:
        if (l == WM_RBUTTONUP || l == WM_LBUTTONUP)
            menu();
        return 0;
    case notifyStatus:
        if (DWORD(w) != host)
            return 0;
        waitCount = 0;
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
    zh = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    preview = !wcscmp(args, L"--preview");
    auto prior = FindWindowW(controllerClass, nullptr);
    if (!wcscmp(args, L"--exit")) {
        if (prior)
            PostMessageW(prior, WM_CLOSE, 0, 0);
        return 0;
    }
    if (prior) {
        PostMessageW(prior, notifyTray, 1, WM_RBUTTONUP);
        return 0;
    }
    auto instance = CreateMutexW(nullptr, FALSE, L"Local\\WinStartPlus-b27e96dc");
    if (!instance || GetLastError() == ERROR_ALREADY_EXISTS)
        return 1;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    dll = unpack();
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
    SetTimer(window, 1, 2000, nullptr);
    if (!preview)
        plusmenu::update::start(window);
    SetPropW(window, stateProp, HANDLE(1));
    attach();
    if (std::wstring_view(args).starts_with(L"--updated ")) {
        tray.uFlags = NIF_INFO;
        tray.dwInfoFlags = NIIF_INFO;
        wcscpy_s(tray.szInfoTitle, L"WinStartPlus");
        auto message = std::wstring(tr(L"升级成功，当前版本为 ", L"Successfully updated to ")) + brand;
        wcsncpy_s(tray.szInfo, message.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &tray);
    }
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    CloseHandle(instance);
    if (plusmenu::update::restarting())
        plusmenu::update::restart();
    return 0;
} catch (...) {
    MessageBoxW(nullptr,
                tr(L"无法读取或释放 WinStartPlus 组件。", L"Could not read or extract WinStartPlus."),
                L"WinStartPlus", MB_ICONERROR);
    return 1;
}
