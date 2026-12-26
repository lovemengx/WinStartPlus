#include "../src/identity.h"
#include <xamlom.h>
#include <cstdio>
#include "../src/platform/cleanup.h"
#include <string>

// Read-only inspection of the current Windows Start controls.
int wmain() {
    auto start = FindWindowW(L"Windows.UI.Core.CoreWindow", L"开始");
    DWORD pid = 0;
    GetWindowThreadProcessId(start, &pid);
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    plusmenu::ScopeExit close([&] {
        if (process)
            CloseHandle(process);
    });
    wchar_t path[MAX_PATH]{};
    DWORD n = MAX_PATH;
    if (!process || !QueryFullProcessImageNameW(process, 0, path, &n))
        return 2;
    wchar_t dir[MAX_PATH];
    GetWindowsDirectoryW(dir, MAX_PATH);
    auto expected =
        std::wstring(dir) +
        L"\\SystemApps\\Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy\\StartMenuExperienceHost.exe";
    if (_wcsicmp(path, expected.c_str()))
        return 3;
    printf("StartMenuExperienceHost %lu\n", pid);
    auto lib = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib)
        return 4;
    plusmenu::ScopeExit unload([&] { FreeLibrary(lib); });
    auto init = reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(
        GetProcAddress(lib, "InitializeXamlDiagnosticsEx"));
    if (!init)
        return 4;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return 5;
    plusmenu::ScopeExit apartment([] { CoUninitialize(); });
    for (int i = 1; i <= 4; i++) {
        auto endpoint = L"VisualDiagConnection" + std::to_wstring(i);
        wchar_t file[MAX_PATH]{};
        GetFullPathNameW(L"build\\layout-snapshot.dll", MAX_PATH, file, nullptr);
        if (!isStartHost(pid))
            return 5;
        auto hr = init(endpoint.c_str(), pid, L"", file, winStartPlusTap, L"");
        printf("XAML Diagnostics preflight %d: 0x%08lx\n", i, hr);
        if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
            break;
    }
}
