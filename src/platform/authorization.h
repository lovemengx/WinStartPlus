#pragma once
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <memory>
#include <string>
#include <string_view>
#include "../update/installer.h"

namespace plusmenu {
// 仅封装 Windows 的交互授权。磁贴偏好不代表授权，不接受外部传入的命令行。
class Authorization {
    static DWORD request(SHELLEXECUTEINFOW& info) {
        info.cbSize = sizeof(info);
        info.fMask |= SEE_MASK_NOASYNC;
        info.lpVerb = L"runas";
        if (ShellExecuteExW(&info))
            return ERROR_SUCCESS;
        const DWORD error = GetLastError();
        return error ? error : ERROR_GEN_FAILURE;
    }

  public:
    static constexpr std::wstring_view moveCommand = L"--move-window ";
    static constexpr std::wstring_view installCommand = L"--install-update ";

    static bool validTile(std::wstring_view key) {
        if (key.size() <= 7 || key.size() >= 32768 ||
            (!key.starts_with(L"tile-W~") && !key.starts_with(L"tile-P~")))
            return false;
        auto id = key.substr(7);
        if (id.find_first_of(L"\"\r\n\t") != id.npos || id.find(L'\0') != id.npos)
            return false;
        if (id.find(L':') == id.npos)
            return id.front() != L'\\' && id.front() != L'/' && id != L"." && id != L"..";
        return key.starts_with(L"tile-W~") && id.size() > 3 &&
               ((id[0] >= L'A' && id[0] <= L'Z') || (id[0] >= L'a' && id[0] <= L'z')) && id[1] == L':' &&
               id[2] == L'\\' && id.find(L':', 2) == id.npos;
    }

    static DWORD launchTile(const std::wstring& key) {
        if (!validTile(key))
            return ERROR_INVALID_PARAMETER;
        auto id = key.substr(7);
        auto path = id.size() > 2 && id[1] == L':' ? id : L"shell:AppsFolder\\" + id;
        PIDLIST_ABSOLUTE raw{};
        if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &raw, 0, nullptr)) || !raw)
            return ERROR_NOT_FOUND;
        std::unique_ptr<std::remove_pointer_t<PIDLIST_ABSOLUTE>, decltype(&ILFree)> item(raw, ILFree);
        SHELLEXECUTEINFOW info{};
        info.fMask = SEE_MASK_INVOKEIDLIST;
        info.lpIDList = item.get();
        info.nShow = SW_SHOWNORMAL;
        return request(info);
    }

    static DWORD moveWindow(HWND target, DWORD pid, HMONITOR monitor) {
        DWORD actual{}, session{}, own{};
        MONITORINFO destination{sizeof(MONITORINFO)};
        if (!pid || !GetWindowThreadProcessId(target, &actual) || actual != pid ||
            !ProcessIdToSessionId(pid, &session) || !ProcessIdToSessionId(GetCurrentProcessId(), &own) ||
            session != own || GetAncestor(target, GA_ROOT) != target || !IsWindowVisible(target) ||
            !GetMonitorInfoW(monitor, &destination) ||
            MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST) == monitor)
            return ERROR_INVALID_PARAMETER;
        wchar_t exe[32768]{}, args[128]{};
        auto length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
        if (!length || length >= ARRAYSIZE(exe))
            return ERROR_BAD_PATHNAME;
        swprintf_s(args, L"%s%llu %lu %llu", moveCommand.data(), UINT_PTR(target), pid, UINT_PTR(monitor));
        SHELLEXECUTEINFOW info{};
        info.fMask = SEE_MASK_FLAG_NO_UI;
        info.lpFile = exe;
        info.lpParameters = args;
        info.nShow = SW_HIDE;
        return request(info);
    }

    static DWORD install(HWND owner, const GUID& channel, const update::Release& release, HANDLE& child,
                         bool rebind = false) {
        wchar_t id[40]{};
        if (!StringFromGUID2(channel, id, 40) || !update::parseVersion(release.tag) || !release.installable())
            return ERROR_INVALID_PARAMETER;
        auto path = update::executable();
        auto dir = path.parent_path();
        auto args = std::wstring(installCommand) + std::to_wstring(GetCurrentProcessId()) + L" " + id + L" " +
                    release.tag + L" " + std::to_wstring(release.size) + L" " + release.digest;
        if (rebind)
            args += L" rebind";
        SHELLEXECUTEINFOW info{};
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        info.hwnd = owner;
        info.lpFile = path.c_str();
        info.lpDirectory = dir.c_str();
        info.lpParameters = args.c_str();
        info.nShow = SW_HIDE;
        auto error = request(info);
        if (!error)
            child = info.hProcess;
        return error;
    }
};
} // namespace plusmenu
