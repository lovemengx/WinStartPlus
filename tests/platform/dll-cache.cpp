#include "../../src/platform/dll-cache.h"
#include <cassert>
#include <fstream>

void testDllCache() {
    using namespace plusmenu::dllcache;
    auto dir = fs::path(L"build") / (L"dll-cache-test-" + std::to_wstring(GetCurrentProcessId()));
    assert(fs::create_directory(dir));
    auto write = [&](const fs::path& path, const std::string& bytes) {
        std::ofstream out(path, std::ios::binary);
        out << bytes;
        assert(out.good());
    };
    auto component = [&](const std::string& bytes) {
        auto path = dir / filename(bytes.data(), bytes.size());
        write(path, bytes);
        return path;
    };

    auto current = component("MZ-current");
    auto stale = component("MZ-old");
    auto busy = component("MZ-busy");
    auto other = dir / L"WinStartPlus-123.dll";
    write(other, "MZ-unrelated");
    write(dir / L"layout.json", "{}");
    write(dir / L"another.dll", "MZ");
    auto nested = dir / L"WinStartPlus-999.dll";
    assert(fs::create_directory(nested));
    fs::copy_file(stale, nested / stale.filename());
    assert(!candidate(L"WinStartPlus-.dll") && !candidate(L"WinStartPlus-123.dll.tmp"));
    assert(!candidate(L"WinStartPlus-ab.dll") && !candidate(L"Other-123.dll"));
    Handle lock(CreateFileW(busy.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr),
                CloseHandle);
    assert(lock.get() != INVALID_HANDLE_VALUE);
    assert(cleanup(dir, current));
    assert(fs::exists(current) && !fs::exists(stale) && fs::exists(busy));
    lock.reset();
    assert(!cleanup(dir, current));
    assert(!fs::exists(busy) && fs::exists(current));

    // 将隔离副本映射为可执行映像，模拟宿主占用，不加载第三方组件。
    wchar_t exe[32768]{};
    assert(GetModuleFileNameW(nullptr, exe, 32768));
    std::ifstream input(exe, std::ios::binary);
    auto image = component(std::string(std::istreambuf_iterator<char>(input), {}));
    Handle file(CreateFileW(image.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, 0, nullptr),
                CloseHandle);
    Handle mapping(CreateFileMappingW(file.get(), nullptr, PAGE_READONLY | SEC_IMAGE, 0, 0, nullptr),
                   CloseHandle);
    assert(mapping);
    auto view = MapViewOfFile(mapping.get(), FILE_MAP_READ, 0, 0, 0);
    assert(view);
    mapping.reset();
    file.reset();
    // 只剩当前组件时，运行中应跳过它，退出后必须报告仍被占用。
    assert(!cleanup(dir, image));
    assert(!fs::exists(current) && fs::exists(image));
    assert(cleanup(dir));
    assert(!fs::exists(current) && fs::exists(image));
    assert(UnmapViewOfFile(view));
    assert(!cleanup(dir));
    assert(!fs::exists(image));
    assert(fs::exists(other) && fs::exists(dir / L"layout.json") && fs::exists(dir / L"another.dll"));
    assert(fs::exists(nested / stale.filename()));
    fs::remove_all(dir);
    assert(!cleanup(dir));
}
