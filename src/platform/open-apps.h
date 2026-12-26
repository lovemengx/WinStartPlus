#pragma once
#include "cleanup.h"
#include <windows.h>
#include <appmodel.h>
#include <shlobj.h>
#include <shellapi.h>
#include <propkey.h>
#include <winrt/base.h>
#include <set>
#include <string>

namespace plusmenu {
struct AppIdLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

struct OpenApps {
    std::set<std::wstring, AppIdLess> ids;
    std::set<DWORD> seen;

    bool matches(const std::wstring& id, const std::wstring& target) const {
        return ids.contains(id) || ids.contains(target);
    }

    void add(HWND window) {
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        if (!pid || pid == GetCurrentProcessId() || window == GetShellWindow() || !IsWindowVisible(window))
            return;
        auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        if (!(style & WS_EX_APPWINDOW) && ((style & WS_EX_TOOLWINDOW) || GetWindow(window, GW_OWNER)))
            return;
        // 同一个宿主进程可承载不同的应用，窗口上的显式 ID 需要逐个读取。
        winrt::com_ptr<IPropertyStore> store;
        if (SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(store.put())))) {
            constexpr PROPERTYKEY property = INIT_PKEY_AppUserModel_ID;
            PROPVARIANT value{};
            ScopeExit clear([&] { PropVariantClear(&value); });
            if (SUCCEEDED(store->GetValue(property, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
                ids.emplace(value.pwszVal);
        }
        if (!seen.insert(pid).second)
            return;
        winrt::handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (!process)
            return;
        wchar_t id[256]{};
        UINT32 size = ARRAYSIZE(id);
        if (GetApplicationUserModelId(process.get(), &size, id) == ERROR_SUCCESS)
            ids.emplace(id);
        std::wstring path(32768, L'\0');
        DWORD length = DWORD(path.size());
        if (QueryFullProcessImageNameW(process.get(), 0, path.data(), &length)) {
            path.resize(length);
            ids.insert(std::move(path));
        }
    }

    static BOOL CALLBACK collect(HWND window, LPARAM data) noexcept {
        try {
            reinterpret_cast<OpenApps*>(data)->add(window);
        } catch (...) {
        }
        return TRUE;
    }
};
} // namespace plusmenu
