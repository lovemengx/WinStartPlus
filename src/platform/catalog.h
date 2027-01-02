#pragma once
#include "../identity.h"
#include "web-shortcut.h"
#include "app-classifier.h"
#include "../core/layout.h"
#include <shlobj.h>
#include <propkey.h>
#include <winrt/base.h>
#include <thread>
namespace plusmenu::catalog {
using Pipe = std::unique_ptr<void, decltype(&CloseHandle)>;
inline Key identity(IShellItem2* item) {
    constexpr PROPERTYKEY id = INIT_PKEY_AppUserModel_ID;
    PWSTR raw{};
    if (FAILED(item->GetString(id, &raw)) || !raw)
        return {};
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> value(raw, CoTaskMemFree);
    return raw;
}
inline winrt::com_ptr<IShellItem2> resolve(const Key& id) {
    winrt::com_ptr<IShellItem2> item;
    if (id.empty() || id.size() > 32767 || id.find(L'\0') != Key::npos)
        return item;
    auto path = L"shell:AppsFolder\\" + id;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.put()))) ||
        !sameApp(identity(item.get()), id))
        return {};
    return item;
}
// 托盘按需打开应用目录，仅向已验证的开始宿主传递只读端。
inline void enumerate(Pipe output) noexcept try {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    winrt::com_ptr<IShellItem> folder;
    winrt::check_hresult(
        SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, IID_PPV_ARGS(folder.put())));
    winrt::com_ptr<IEnumShellItems> items;
    winrt::check_hresult(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(items.put())));
    AppClassifier classifier;
    auto send = [&](const void* data, DWORD bytes) {
        DWORD written{};
        return WriteFile(output.get(), data, bytes, &written, nullptr) && written == bytes;
    };
    for (;;) {
        winrt::com_ptr<IShellItem> next;
        auto hr = items->Next(1, next.put(), nullptr);
        if (hr == S_FALSE) {
            DWORD end[3]{};
            send(end, sizeof end);
            break;
        }
        if (hr != S_OK || !next)
            return;
        auto item = next.try_as<IShellItem2>();
        if (!item)
            continue;
        Key id = identity(item.get());
        PWSTR raw{};
        if (id.empty() || webShortcut(item.get(), id) ||
            FAILED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &raw)) || !raw)
            continue;
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(raw, CoTaskMemFree);
        DWORD lengths[] = {DWORD(id.size()), DWORD(wcslen(raw)), DWORD(classifier.builtIn(item.get(), id))};
        if (!lengths[1] || lengths[0] > 32767 || lengths[1] > 32767)
            continue;
        if (!send(lengths, sizeof lengths) || !send(id.data(), lengths[0] * 2) || !send(raw, lengths[1] * 2))
            return;
    }
} catch (...) {
}
inline LRESULT start(DWORD host) noexcept try {
    Pipe process(OpenProcess(PROCESS_DUP_HANDLE, FALSE, host), CloseHandle);
    if (!process || !isStartHost(host))
        return 0;
    HANDLE read{}, write{}, remote{};
    if (!CreatePipe(&read, &write, nullptr, 65536))
        return 0;
    Pipe in(read, CloseHandle), out(write, CloseHandle);
    std::thread(enumerate, std::move(out)).detach();
    return DuplicateHandle(GetCurrentProcess(), read, process.get(), &remote, 0, FALSE, DUPLICATE_SAME_ACCESS)
               ? LRESULT(remote)
               : 0;
} catch (...) {
    return 0;
}
} // namespace plusmenu::catalog