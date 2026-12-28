#include "../src/platform/open-apps.h"
#include "../src/update/sources.h"
#include "../src/update/transaction.h"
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

void testWindowPicker();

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

void testEnableButtons() {
    for (int id : {IDOK, IDCANCEL}) {
        const Releases empty;
        Dialog dialog{empty, nullptr, nullptr, false, Confirmation::EnableAdmin};
        struct Click {
            Dialog& dialog;
            int id;
            HWND window{};
        } click{dialog, id};
        auto result = DialogBoxParamW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(220), nullptr,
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
        for (int id : {201, 210, 220, 220, 220}) {
            HWND w = CreateDialogParamW(
                GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id), nullptr,
                [](HWND, UINT, WPARAM, LPARAM) -> INT_PTR { return FALSE; }, 0);
            assert(w);
            Dialog d{offers, nullptr, nullptr, id == 210};
            if (id == 220) {
                int action = closed % 3;
                d.action = action == 0 ? Confirmation::EnableAdmin
                                       : action == 1 ? Confirmation::DisableStartup : Confirmation::ExitAndClean;
            }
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

    assert(closed == 50);
}

static std::string contents(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static HANDLE runCopy(const fs::path& path, const wchar_t* mode) {
    std::wstring command = L"\"" + path.wstring() + L"\" " + mode;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    assert(CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                          nullptr, &startup, &process));
    CloseHandle(process.hThread);
    return process.hProcess;
}

// 资源测试程序带有真实版本资源，在独立目录运行副本，不启动托盘或连接开始菜单。
static void testReplacement(const fs::path& file) {
    const auto before = contents(file);
    const auto after = before + "test update";
    const Release release{L"", L"", L"v" WSP_WIDE(WSP_VERSION_TEXT), sha256(after), after.size()};
    Transaction update;
    auto checkFolder = [&] {
        size_t pending = 0;
        for (auto& item : fs::directory_iterator(file.parent_path())) {
            if (item.path() == file)
                continue;
            assert(update.retiredImage() && isStageName(item.path().filename()) &&
                   item.file_size() == before.size());
            ++pending;
        }
        assert(pending == (update.retiredImage() ? 1u : 0u));
    };
    // 让旧进程持续到提交检查完成，避免磁盘较慢时固定休眠提前结束。
    auto eventName = L"Local\\WinStartPlus.ResourceTest." + std::to_wstring(GetCurrentProcessId());
    HANDLE releaseOld = CreateEventW(nullptr, TRUE, FALSE, eventName.c_str());
    assert(releaseOld && GetLastError() != ERROR_ALREADY_EXISTS);
    ScopeExit closeEvent([&] { CloseHandle(releaseOld); });
    auto old = runCopy(file, (L"--old " + eventName).c_str());
    ScopeExit close([&] { CloseHandle(old); });
    // 旧版迁移必须匹配登记的原始文件，校验失败不能生成备份或替换目标。
    assert(!update.apply(file, release, after, sha256("different installation")));
    assert(update.backupPath().empty() && contents(file) == before);
    assert(update.apply(file, release, after, sha256(before)));
    assert(update.backupPath().parent_path() != file.parent_path());
    assert(fs::exists(update.backupPath()) && !DeleteFileW(update.backupPath().c_str()));
    assert(contents(file) == after);
    checkFolder();
    assert(update.rollback());
    assert(contents(file) == before && !fs::exists(update.backupPath()));
    checkFolder();
    assert(update.apply(file, release, after));
    // 模拟中断时留下的暂存文件。仅删除过期的记录，保留活动文件及回滚副本。
    const auto base = file.parent_path() / "WinStartPlus-Update-{1F32B2D3-6B3C-48AD-9332-932EE783CF75}";
    auto stale = fs::path(base).replace_extension(".tmp");
    auto recent = file.parent_path() / "WinStartPlus-Update-{2F32B2D3-6B3C-48AD-9332-932EE783CF75}.tmp";
    auto saved = fs::path(base).replace_extension(".bak");
    auto done = fs::path(base).replace_extension(".done");
    for (const auto& item : {stale, recent, saved, done})
        std::ofstream(item) << "sample";
    fs::last_write_time(stale, fs::file_time_type::clock::now() - std::chrono::hours(48));
    auto child = runCopy(file, L"--new");
    DWORD result{};
    assert(WaitForSingleObject(child, 5000) == WAIT_OBJECT_0 && GetExitCodeProcess(child, &result) &&
           result == 0);
    CloseHandle(child);
    assert(!fs::exists(stale) && !fs::exists(done));
    assert(fs::remove(recent) && fs::remove(saved));
    update.commit();
    assert(WaitForSingleObject(old, 0) == WAIT_TIMEOUT);
    assert(!fs::exists(update.backupPath()) && contents(file) == after);
    checkFolder();
    assert(SetEvent(releaseOld));
    assert(WaitForSingleObject(old, 10000) == WAIT_OBJECT_0);
    DWORD oldResult{};
    assert(GetExitCodeProcess(old, &oldResult) && oldResult == 0);
    if (auto handle = update.takeRetiredImage()) {
        FILE_DISPOSITION_INFO remove{TRUE};
        assert(SetFileInformationByHandle(handle, FileDispositionInfo, &remove, sizeof(remove)));
        CloseHandle(handle);
    }
    checkFolder();
    auto wrong = release;
    wrong.tag = L"v1.2.3";
    assert(!update.apply(file, wrong, after) && !fs::exists(update.backupPath()));
    checkFolder();
    assert(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY));
    assert(!update.apply(file, release, after) && !fs::exists(update.backupPath()));
    assert(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL));
    assert(contents(file) == after);
    checkFolder();
    // 第三方修改后不覆盖该文件，保留备份直到可以安全地恢复。
    assert(update.apply(file, release, after));
    std::ofstream(file, std::ios::binary) << "modified";
    assert(!update.rollback() && fs::exists(update.backupPath()));
    assert(contents(file) == "modified");
    std::ofstream(file, std::ios::binary) << after;
    assert(update.rollback() && !fs::exists(update.backupPath()));
    checkFolder();
    puts("Live replacement, rollback, commit, backup protection and conflict checks passed");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--old") {
        HANDLE done = OpenEventA(SYNCHRONIZE, FALSE, argv[2]);
        if (!done)
            return 1;
        auto result = WaitForSingleObject(done, 60000);
        CloseHandle(done);
        return result == WAIT_OBJECT_0 ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--new") {
        auto dir = executable().parent_path();
        cleanUpdateFiles(dir, dir);
        return 0;
    }
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ScopeExit apartment([] { winrt::uninit_apartment(); });
    testAboutButtons();
    testEnableButtons();
    testWindowPicker();
    auto dir = fs::absolute("build") / ("resources-" + std::to_string(GetCurrentProcessId()));
    assert(fs::create_directory(dir));
    ScopeExit cleanup([&] {
        std::error_code ec;
        fs::remove(dir, ec);
    });
    auto path = dir / "WinStartPlus.exe";
    assert(fs::copy_file(executable(), path));
    const Release bad{L"", L"", L"v1.0.0", sha256("abc"), 3};
    ScopeExit remove([&] { DeleteFileW(path.c_str()); });
    testReplacement(path);
    std::ofstream(path, std::ios::binary) << "old";
    Sample baseline;
    for (int round = 0; round <= 5; ++round) {
        dialogs();
        for (int i = 0; i < 100; ++i) {
            OpenApps apps;
            assert(EnumWindows(OpenApps::collect, reinterpret_cast<LPARAM>(&apps)));
            // 无效映像在备份后被拒绝，失败路径必须释放两个文件和句柄。
            Transaction update;
            assert(!update.apply(path, bad, "abc"));
            assert(!update.backupPath().empty() && !fs::exists(update.backupPath()));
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
