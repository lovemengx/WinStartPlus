#pragma once
#include "../core/app-category.h"
#include <shlobj.h>
#include <shellapi.h>
#include <propkey.h>
#include <memory>
#include <string>

namespace plusmenu::catalog {
namespace web {
using namespace category;

inline bool address(Text value) {
    return (strip(value, L"https://") || strip(value, L"http://")) && !value.empty() &&
           value.find_first_of(L" \t\r\n") == Text::npos;
}

inline bool shortcut(Text value) {
    auto ext = value.rfind(L'.');
    return ext != Text::npos && oneOf(value.substr(ext), {L".url", L".website"});
}

// 只接受浏览器的普通网页启动方式。应用模式、特殊命令和未知参数均保留。
inline bool browser(Text target) {
    auto exe = target.substr(target.find_last_of(L"\\/") + 1);
    return oneOf(exe, {L"msedge.exe", L"chrome.exe", L"firefox.exe", L"brave.exe", L"opera.exe",
                       L"vivaldi.exe", L"iexplore.exe", L"chromium.exe"});
}
inline bool browserLink(const std::wstring& args) {
    if (args.empty())
        return false;
    int count = 0;
    auto line = L"browser " + args;
    auto argv = CommandLineToArgvW(line.c_str(), &count);
    if (!argv)
        return false;
    std::unique_ptr<wchar_t*, decltype(&LocalFree)> hold(argv, LocalFree);
    bool url = false;
    for (int i = 1; i < count; ++i) {
        Text arg(argv[i]);
        if (address(arg))
            url = true;
        else if (!oneOf(arg, {L"--new-window", L"--incognito", L"--inprivate", L"-inprivate", L"-new-window",
                              L"-new-tab", L"-url", L"-private-window"}) &&
                 !strip(arg, L"--profile-directory="))
            return false;
    }
    return url;
}

inline bool exclude(Text id, Text target, const std::wstring& args) {
    if (address(id))
        return true;
    // 包应用与浏览器安装的 Web 应用保留自己的启动身份。
    if (id.find_first_of(L"\\/") == Text::npos &&
        (id.find(L'!') != Text::npos || strip(id, L"MSEdge._crx_") || strip(id, L"Chrome._crx_")))
        return false;
    if (address(target) || shortcut(target))
        return true;
    if (target.empty())
        return id.find_first_of(L"\\/") != Text::npos && shortcut(id);
    return browser(target) && browserLink(args);
}
} // namespace web

inline bool webShortcut(IShellItem2* item, category::Text id) noexcept try {
    auto read = [&](const PROPERTYKEY& key) {
        PWSTR raw{};
        if (FAILED(item->GetString(key, &raw)) || !raw)
            return std::wstring{};
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> hold(raw, CoTaskMemFree);
        return std::wstring(raw);
    };
    constexpr PROPERTYKEY target = INIT_PKEY_Link_TargetParsingPath;
    constexpr PROPERTYKEY arguments = INIT_PKEY_Link_Arguments;
    auto path = read(target);
    return web::exclude(id, path, web::browser(path) ? read(arguments) : std::wstring{});
} catch (...) {
    return false;
}
} // namespace plusmenu::catalog
