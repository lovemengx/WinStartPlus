#include "../src/platform/open-apps.h"
#include "../src/update/sources.h"
#include "../src/update/installer.h"
// 使用实际的对话框布局和绘制资源，不显示窗口。
#include "../src/update/dialog.cpp"
#include <psapi.h>
#include <tlhelp32.h>
#include <cassert>
#include <fstream>
#include <cstdio>

using namespace plusmenu;
using namespace plusmenu::update;

struct Sample {
    DWORD handles{}, gdi{}, user{}, threads{};
    SIZE_T privateKB{};
};

Sample measure(int round) {
    Sleep(400);
    Sample s;
    auto process = GetCurrentProcess();
    assert(GetProcessHandleCount(process, &s.handles));
    s.gdi = GetGuiResources(process, GR_GDIOBJECTS);
    s.user = GetGuiResources(process, GR_USEROBJECTS);
    PROCESS_MEMORY_COUNTERS_EX mem{};
    assert(GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof(mem)));
    s.privateKB = mem.PrivateUsage / 1024;
    auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    assert(snapshot != INVALID_HANDLE_VALUE);
    ScopeExit close([&] { CloseHandle(snapshot); });
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    assert(Thread32First(snapshot, &entry));
    do {
        if (entry.th32OwnerProcessID == GetCurrentProcessId())
            ++s.threads;
    } while (Thread32Next(snapshot, &entry));
    assert(s.threads && GetLastError() == ERROR_NO_MORE_FILES);
    printf("round=%d handles=%lu GDI=%lu USER=%lu threads=%lu privateKB=%zu\n", round, s.handles, s.gdi,
           s.user, s.threads, s.privateKB);
    fflush(stdout);
    return s;
}

// 在窗口显示前点击真实按钮。只检查模态返回值，不调用打开浏览器的 showAbout。
void testAboutButtons() {
    for (int id : {213, 214, IDOK}) {
        const Releases empty;
        Dialog about{empty, nullptr, nullptr, true};
        struct Click {
            Dialog& dialog;
            int id;
            HWND window{};
        } click{about, id};
        auto result = DialogBoxParamW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(210), nullptr,
            [](HWND w, UINT msg, WPARAM wp, LPARAM lp) -> INT_PTR {
                if (msg != WM_INITDIALOG)
                    return procedure(w, msg, wp, lp);
                auto& test = *reinterpret_cast<Click*>(lp);
                test.window = w;
                SetWindowLongPtrW(w, DWLP_USER, LONG_PTR(&test.dialog));
                SendDlgItemMessageW(w, test.id, BM_CLICK, 0, 0);
                PostMessageW(w, WM_CLOSE, 0, 0);
                return FALSE;
            },
            LPARAM(&click));
        assert(result == id && click.window && !IsWindow(click.window));
    }
}

void dialogs() {
    int closed = 0;
    auto rich = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    assert(rich);
    ScopeExit unload([&] { FreeLibrary(rich); });
    Releases offers;
    offers[{0, 5, 22}] = {L"WinStartPlus", L"Test", L"v0.5.22"};
    for (int i = 1; i <= 10; i++) {
        for (int id : {201, 210, 220, 220}) {
            HWND w = CreateDialogParamW(
                GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id), nullptr,
                [](HWND, UINT, WPARAM, LPARAM) -> INT_PTR { return FALSE; }, 0);
            assert(w);
            Dialog d{offers, nullptr, nullptr, id == 210};
            if (id == 220)
                d.action = closed % 2 ? Confirmation::DisableStartup : Confirmation::ExitAndClean;
            d.theme(w);
            d.layout(w);
            if (d.action)
                d.fillConfirmation(w);
            else if (d.about)
                d.fillAbout(w);
            else
                d.fill(w);
            assert(DestroyWindow(w));
            closed++;
        }
    }

    assert(closed == 40);
}

int main() {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ScopeExit apartment([] { winrt::uninit_apartment(); });
    testAboutButtons();
    auto dir = fs::absolute("build") / ("resources-" + std::to_string(GetCurrentProcessId()));
    assert(fs::create_directory(dir));
    ScopeExit cleanup([&] {
        std::error_code ec;
        fs::remove(dir, ec);
    });
    auto path = dir / "WinStartPlus.exe.previous-12345";
    Sample baseline;
    for (int round = 0; round <= 5; ++round) {
        dialogs();
        for (int i = 0; i < 100; ++i) {
            OpenApps apps;
            assert(EnumWindows(OpenApps::collect, reinterpret_cast<LPARAM>(&apps)));
            std::ofstream(path) << "backup";
            // 独占备份，强制走创建 .cleanup 句柄后重命名失败的路径。
            auto locked = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            assert(locked != INVALID_HANDLE_VALUE);
            assert(!removeCommittedBackup(path));
            assert(!fs::exists(path.wstring() + L".cleanup"));
            assert(CloseHandle(locked));
            assert(removeCommittedBackup(path) && !fs::exists(path));
            assert(sha256("abc").size() == 71);
        }
        for (int i = 0; i < 40; ++i) {
            auto releases = sources::checkFrom(
                {0, 5, 22}, [](auto, auto, const auto&, size_t, std::stop_token) -> sources::Response {
                    return {R"([{"tag_name":"v0.5.22"}])"};
                });
            assert(releases.empty());
        }
        auto s = measure(round);
        if (!round)
            baseline = s;
        assert(s.handles <= baseline.handles + 8 && s.gdi <= baseline.gdi + 2 && s.user <= baseline.user + 2);
        assert(s.threads <= baseline.threads + 4 && s.privateKB <= baseline.privateKB + 8192);
    }
}
