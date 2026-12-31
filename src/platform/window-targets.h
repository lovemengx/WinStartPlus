#pragma once
#include "open-apps.h"
#include <winternl.h>
#include <bit>
#include <memory>
#include <optional>

namespace plusmenu {
using LaunchArgs = std::vector<std::wstring>;

// 用相同的 Windows 引号规则解析快捷方式与进程参数。保留参数的大小写、顺序和空参数。
inline std::optional<LaunchArgs> launchArgs(const wchar_t* command) {
    if (!command || !*command)
        return {};
    int count{};
    auto argv = CommandLineToArgvW(command, &count);
    if (!argv)
        return {};
    ScopeExit freeArgs([&] { LocalFree(argv); });
    if (count < 1 || !*argv[0])
        return {};
    return LaunchArgs(argv + 1, argv + count);
}

// 只请求有限查询权限。系统不支持或拒绝访问时，不根据共用路径猜测归属。
inline std::optional<LaunchArgs> processArgs(DWORD pid) {
    using Query = decltype(&NtQueryInformationProcess);
    static const auto query =
        std::bit_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    if (!query)
        return {};
    winrt::handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process)
        return {};
    constexpr auto commandLine = static_cast<PROCESSINFOCLASS>(60); // ProcessCommandLineInformation
    ULONG size{};
    query(process.get(), commandLine, nullptr, 0, &size);
    if (size < sizeof(UNICODE_STRING) || size > 65536 + sizeof(UNICODE_STRING))
        return {};
    std::vector<unsigned char> buffer(size);
    ULONG used{};
    if (query(process.get(), commandLine, buffer.data(), size, &used) < 0 || used < sizeof(UNICODE_STRING) ||
        used > size)
        return {};
    auto& line = *reinterpret_cast<const UNICODE_STRING*>(buffer.data());
    if (!line.Buffer || !line.Length || line.Length % sizeof(wchar_t) || line.Length > used ||
        reinterpret_cast<const unsigned char*>(line.Buffer) < buffer.data() + sizeof(UNICODE_STRING) ||
        reinterpret_cast<const unsigned char*>(line.Buffer) > buffer.data() + used - line.Length)
        return {};
    std::wstring text(line.Buffer, line.Length / sizeof(wchar_t));
    if (text.find(L'\0') != text.npos)
        return {};
    return launchArgs(text.c_str());
}

struct WindowTarget {
    std::wstring path;
    std::shared_ptr<const LaunchArgs> args;
    bool shared = false;
    bool ambiguous = false;
};
using WindowTargets = std::map<std::wstring, WindowTarget>;

template <class ReadArgs> void groupTargets(WindowTargets& pins, ReadArgs readArgs) {
    std::map<std::wstring, std::vector<WindowTargets::value_type*>, AppIdLess> paths;
    for (auto& pin : pins) {
        auto& target = pin.second;
        target.shared = target.ambiguous = false;
        if (!target.path.empty())
            paths[target.path].push_back(&pin);
    }
    for (auto& [path, group] : paths) {
        // Explorer 复用同一进程打开不同目录。即使只有一个目录快捷方式，
        // 也不能将其他目录窗口归给它，必须有明确的窗口标识。
        const auto slash = path.find_last_of(L"\\/");
        const auto file = path.c_str() + (slash == path.npos ? 0 : slash + 1);
        if (!_wcsicmp(file, L"explorer.exe")) {
            for (auto pin : group) {
                auto& target = pin->second;
                if (!target.args)
                    target.args = readArgs(pin->first);
                if (target.args && !target.args->empty())
                    target.shared = target.ambiguous = true;
            }
            continue;
        }
        if (group.size() < 2)
            continue;
        for (auto pin : group) {
            auto& target = pin->second;
            target.shared = true;
            if (!target.args)
                target.args = readArgs(pin->first);
        }
        // 同一程序和相同参数仍无法区分时，只有明确的应用标识可以命中。
        for (auto pin : group)
            for (auto other : group)
                if (pin != other && pin->second.args && other->second.args &&
                    *pin->second.args == *other->second.args)
                    pin->second.ambiguous = true;
    }
}

// 生命周期限于一次后台枚举，多个窗口和快捷方式共用同一 PID 的查询结果。
struct WindowMatcher {
    const OpenApps& apps;
    std::map<DWORD, std::optional<LaunchArgs>> arguments;
    explicit WindowMatcher(const OpenApps& source) : apps(source) {}

    std::vector<AppWindow> matches(const std::wstring& id, const WindowTarget& target) {
        if (!target.shared)
            return apps.matches(id, target.path);
        // 直接固定 EXE 时标识就是路径，不能把整个路径下的窗口当成精确命中。
        std::vector<AppWindow> result;
        if (CompareStringOrdinal(id.c_str(), -1, target.path.c_str(), -1, TRUE) != CSTR_EQUAL)
            result = apps.matches(id, L"");
        auto it = apps.windows.find(target.path);
        if (!target.args || target.ambiguous || it == apps.windows.end())
            return result;
        for (auto app : it->second) {
            auto [entry, added] = arguments.try_emplace(app.pid);
            if (added)
                entry->second = processArgs(app.pid);
            if (entry->second && *entry->second == *target.args)
                result.push_back(app);
        }
        return result;
    }
};
} // namespace plusmenu
