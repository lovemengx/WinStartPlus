#include "app-classifier.h"
#include "../admin/account.h"
#include <appmodel.h>
#include <sfc.h>
#include <winevt.h>
#include <propsys.h>
#include <propkey.h>
#include <winrt/Windows.Management.Deployment.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <memory>
#include <bit>
#include <shellapi.h>
#include <userenv.h>
#include <wintrust.h>
#include <softpub.h>

namespace plusmenu::catalog {
namespace {
using namespace category;
using Key = std::wstring;
using Event = std::unique_ptr<void, decltype(&EvtClose)>;

Key familyName(const Key& full) {
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
    UINT32 size = ARRAYSIZE(family);
    return PackageFamilyNameFromFullName(full.c_str(), &size, family) == ERROR_SUCCESS ? family : L"";
}

void registered(const wchar_t* branch, auto& names) {
    auto path = Key(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Appx\\AppxAllUserStore\\") + branch;
    HKEY key{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_ENUMERATE_SUB_KEYS, &key))
        return;
    std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> close(key, RegCloseKey);
    for (DWORD i = 0;; ++i) {
        wchar_t full[256]{};
        DWORD size = ARRAYSIZE(full);
        if (RegEnumKeyExW(key, i, full, &size, nullptr, nullptr, nullptr, nullptr))
            break;
        if (auto family = familyName(full); !family.empty())
            names.insert(family);
    }
}

// 日志可被清理或禁止访问，只读取指定字段并限制每次扫描的工作量。
void evidenceEvents(const wchar_t* channel, const wchar_t* queryText, const wchar_t* field, auto visit) {
    const wchar_t* paths[] = {L"Event/System/TimeCreated/@SystemTime", field};
    Event context(EvtCreateRenderContext(2, paths, EvtRenderContextValues), EvtClose);
    Event query(EvtQuery(nullptr, channel, queryText, EvtQueryChannelPath | EvtQueryForwardDirection),
                EvtClose);
    if (!context || !query)
        return;
    for (int i = 0; i < 128; ++i) {
        EVT_HANDLE raw{};
        DWORD count{};
        if (!EvtNext(query.get(), 1, &raw, 100, 0, &count))
            break;
        Event event(raw, EvtClose);
        DWORD used{}, fields{};
        EvtRender(context.get(), raw, EvtRenderEventValues, 0, nullptr, &used, &fields);
        if (!used || used > 1024 * 1024)
            continue;
        std::vector<BYTE> buffer(used);
        if (!EvtRender(context.get(), raw, EvtRenderEventValues, used, buffer.data(), &used, &fields) ||
            fields != 2)
            continue;
        auto values = reinterpret_cast<const EVT_VARIANT*>(buffer.data());
        if (values[0].Type != EvtVarTypeFileTime || values[1].Type != EvtVarTypeString)
            continue;
        if (!visit(values[0].FileTimeVal, Text(values[1].StringVal)))
            break;
    }
}

// 只看本次系统安装附近的部署批次，不把后续单独安装、更新当作系统预装。
void deployment(auto& families) {
    DWORD seconds{}, bytes = sizeof(seconds);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"InstallDate",
                     RRF_RT_REG_DWORD, nullptr, &seconds, &bytes) ||
        !seconds)
        return;
    const auto stamp = (11644473600ULL + seconds) * 10000000ULL;
    evidenceEvents(L"Microsoft-Windows-AppXDeployment/Operational", L"*[System[EventID=327]]",
                   L"Event/EventData/Data[@Name='InstallPackageList']", [&](ULONGLONG time, Text list) {
                       constexpr auto window = 60ULL * 10000000;
                       if (time > stamp + window)
                           return false;
                       if (time + window < stamp || list.find(L' ') == Text::npos)
                           return true;
                       while (!list.empty()) {
                           auto end = list.find(L' ');
                           if (auto family = familyName(Key(list.substr(0, end))); !family.empty())
                               families.insert(family);
                           if (end == Text::npos)
                               break;
                           list.remove_prefix(end + 1);
                       }
                       return true;
                   });
}

// 当前账户的自动部署成功记录还须与机器级登记一致。
void accountPackages(const auto& machine, auto& packages) {
    auto sid = admin::currentSid();
    if (machine.empty() || sid.empty())
        return;
    auto query =
        L"*[System[EventID=213] and EventData[Data[@Name='Operation']=1 and Data[@Name='Username']='" + sid +
        L"']]";
    evidenceEvents(L"Microsoft-Windows-AppReadiness/Admin", query.c_str(),
                   L"Event/EventData/Data[@Name='Package']", [&](ULONGLONG, Text family) {
                       if (auto it = machine.find(Key(family)); it != machine.end())
                           packages.insert(*it);
                       return true;
                   });
}

Key folder(REFKNOWNFOLDERID id, HANDLE user = nullptr) {
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, user, &raw)))
        return {};
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    return raw;
}
bool local(const Key& path) {
    if (path.size() < 3 || path[1] != L':' || path[2] != L'\\')
        return false;
    return GetDriveTypeW(path.substr(0, 3).c_str()) == DRIVE_FIXED;
}
Key linkPath(IShellItem2* item, const PROPERTYKEY& key) {
    PROPVARIANT value{};
    if (FAILED(item->GetProperty(key, &value)))
        return {};
    wchar_t path[2048]{};
    if (value.vt == (VT_VECTOR | VT_UI1) && value.caub.cElems >= 2) {
        auto p = value.caub.pElems;
        auto left = value.caub.cElems;
        while (left >= 2) {
            USHORT cb{};
            memcpy(&cb, p, sizeof cb);
            if (!cb) {
                SHGetPathFromIDListEx(reinterpret_cast<PCIDLIST_ABSOLUTE>(value.caub.pElems), path,
                                      ARRAYSIZE(path), GPFIDL_DEFAULT);
                break;
            }
            if (cb < 2 || cb > left)
                break;
            p += cb;
            left -= cb;
        }
    }
    PropVariantClear(&value);
    return path;
}
bool readLink(const Key& file, Key& target, Key& args) {
    winrt::com_ptr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) ||
        FAILED(link.as<IPersistFile>()->Load(file.c_str(), STGM_READ)))
        return false;
    wchar_t buf[4096]{};
    if (FAILED(link->GetPath(buf, ARRAYSIZE(buf), nullptr, SLGP_RAWPATH)) ||
        wcslen(buf) >= ARRAYSIZE(buf) - 1)
        return false;
    wchar_t expanded[ARRAYSIZE(buf)]{};
    const auto length = ExpandEnvironmentStringsW(buf, expanded, ARRAYSIZE(expanded));
    if (!length || length > ARRAYSIZE(expanded))
        return false;
    target = expanded;
    buf[0] = 0;
    if (FAILED(link->GetArguments(buf, ARRAYSIZE(buf))) || wcslen(buf) >= ARRAYSIZE(buf) - 1)
        return false;
    args = buf;
    if (!target.empty())
        return true;
    PIDLIST_ABSOLUTE id{};
    if (FAILED(link->GetIDList(&id)) || !id)
        return false;
    std::unique_ptr<std::remove_pointer_t<PIDLIST_ABSOLUTE>, decltype(&CoTaskMemFree)> hold(id,
                                                                                            CoTaskMemFree);
    PWSTR raw{};
    if (FAILED(SHGetNameFromIDList(id, SIGDN_DESKTOPABSOLUTEPARSING, &raw)) || !raw)
        return false;
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(raw, CoTaskMemFree);
    target = raw;
    return !target.empty();
}

// 同一产品可能同时有包内启动器和 Program Files 中的桌面工具。
Key product(const Key& file) {
    DWORD ignored{};
    auto n = GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL, file.c_str(), &ignored);
    if (!n || n > 4 * 1024 * 1024)
        return {};
    std::vector<BYTE> data(n);
    if (!GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL, file.c_str(), 0, n, data.data()))
        return {};
    void* block{};
    UINT size{};
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", &block, &size) || size < 4)
        return {};
    auto lang = static_cast<WORD*>(block);
    Key result;
    for (auto field : {L"CompanyName", L"ProductName"}) {
        wchar_t query[96]{};
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\%s", lang[0], lang[1], field);
        if (!VerQueryValueW(data.data(), query, &block, &size) || size <= 1)
            return {};
        result += static_cast<LPCWSTR>(block);
        result += L'\n';
    }
    return result;
}

// 只用本地信任信息核对客户端签名，不联网、不显示证书对话框。
bool signedBy(const Key& target, Text publisher) {
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = target.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool match = false;
    if (WinVerifyTrust(nullptr, &action, &data) == ERROR_SUCCESS) {
        auto provider = WTHelperProvDataFromStateData(data.hWVTStateData);
        auto signer = provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
        auto cert = signer ? WTHelperGetProvCertFromChain(signer, 0) : nullptr;
        wchar_t organization[256]{};
        char oid[] = szOID_ORGANIZATION_NAME;
        if (cert && CertGetNameStringW(cert->pCert, CERT_NAME_ATTR_TYPE, 0, oid, organization,
                                       ARRAYSIZE(organization)) > 1)
            match = equal(organization, publisher);
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &data);
    return match;
}

// 离线读取 Windows 默认用户的登录启动项，不挂载、写回或执行任何命令。
void readProfileProducts(auto& products) {
    wchar_t dir[MAX_PATH]{};
    DWORD length = ARRAYSIZE(dir);
    if (!GetDefaultUserProfileDirectoryW(dir, &length) || !local(dir))
        return;
    auto hivePath = Key(dir) + L"\\NTUSER.DAT";
    auto module = LoadLibraryExW(L"offreg.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module)
        return;
    std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> library(module, FreeLibrary);
    using OpenHive = DWORD(WINAPI*)(LPCWSTR, HANDLE*);
    using OpenKey = DWORD(WINAPI*)(HANDLE, LPCWSTR, HANDLE*);
    using EnumValue = DWORD(WINAPI*)(HANDLE, DWORD, LPWSTR, DWORD*, DWORD*, BYTE*, DWORD*);
    using Close = DWORD(WINAPI*)(HANDLE);
    const auto openHive = std::bit_cast<OpenHive>(GetProcAddress(module, "OROpenHive"));
    const auto openKey = std::bit_cast<OpenKey>(GetProcAddress(module, "OROpenKey"));
    const auto next = std::bit_cast<EnumValue>(GetProcAddress(module, "OREnumValue"));
    const auto closeHive = std::bit_cast<Close>(GetProcAddress(module, "ORCloseHive"));
    const auto closeKey = std::bit_cast<Close>(GetProcAddress(module, "ORCloseKey"));
    HANDLE root{};
    if (!openHive || !openKey || !next || !closeHive || !closeKey || openHive(hivePath.c_str(), &root))
        return;
    std::unique_ptr<void, Close> hive(root, closeHive);
    for (auto branch : {L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce"}) {
        HANDLE key{};
        if (openKey(root, branch, &key))
            continue;
        std::unique_ptr<void, Close> hold(key, closeKey);
        for (DWORD i = 0; i < 256; ++i) {
            wchar_t name[256], value[4096]{}, expanded[4096]{};
            DWORD chars = ARRAYSIZE(name), type{}, bytes = sizeof(value) - sizeof(wchar_t);
            auto error = next(key, i, name, &chars, &type, reinterpret_cast<BYTE*>(value), &bytes);
            if (error == ERROR_MORE_DATA)
                continue;
            if (error)
                break;
            if ((type != REG_SZ && type != REG_EXPAND_SZ) || !bytes || bytes % sizeof(wchar_t))
                continue;
            auto n = ExpandEnvironmentStringsW(value, expanded, ARRAYSIZE(expanded));
            if (!n || n > ARRAYSIZE(expanded) || !*expanded)
                continue;
            int count{};
            auto args = CommandLineToArgvW(expanded, &count);
            std::unique_ptr<wchar_t*, decltype(&LocalFree)> command(args, LocalFree);
            if (!args || !count || !local(args[0]) || !SfcIsFileProtected(nullptr, args[0]))
                continue;
            auto identity = product(args[0]);
            if (!identity.empty())
                products.insert(std::move(identity));
        }
    }
}
} // namespace

AppClassifier::AppClassifier() noexcept {
    try {
        PSGetPropertyKeyFromName(L"System.AppUserModel.BestShortcut", &shortcut);
        programs = folder(FOLDERID_Programs);
        defaults = folder(FOLDERID_Programs, INVALID_HANDLE_VALUE);
        common = folder(FOLDERID_CommonPrograms);
        programFiles = folder(FOLDERID_ProgramFiles);
        programFiles32 = folder(FOLDERID_ProgramFilesX86);
        localData = folder(FOLDERID_LocalAppData);
        roamingData = folder(FOLDERID_RoamingAppData);
        readProfileProducts(profileProducts);
        Keys machine, deployed;
        registered(L"InboxApplications", packages);
        registered(L"Applications", machine);
        deployment(deployed);
        accountPackages(machine, packages);
        using namespace winrt::Windows;
        Management::Deployment::PackageManager manager;
        try {
            for (auto p : manager.FindProvisionedPackages())
                packages.emplace(p.Id().FamilyName().c_str());
        } catch (const winrt::hresult_error&) {
            // 普通权限可能无法查询预配包，仍使用其余证据。
        }
        for (auto p : manager.FindPackagesForUser(L""))
            try {
                if (p.IsFramework() || p.IsResourcePackage())
                    continue;
                Key family(p.Id().FamilyName());
                auto kind = p.SignatureKind();
                using Kind = ApplicationModel::PackageSignatureKind;
                bool setup = deployed.contains(family);
                category::PackageEvidence evidence{kind == Kind::System, packages.contains(family), setup,
                                                   machine.contains(family), kind == Kind::Store};
                if (evidence.builtIn())
                    packages.insert(family);
                if (kind == Kind::System || (!setup && !packages.contains(family)))
                    continue;
                if (auto path = p.InstalledPath(); !path.empty())
                    installed.emplace_back(path.c_str());
                if (auto path = p.EffectiveExternalPath(); !path.empty())
                    external.emplace(path.c_str());
            } catch (const winrt::hresult_error&) {
                // 单个包可能正在更新。
            }
    } catch (...) {
        // 系统元数据不可用时不阻止枚举。
    }
}

bool AppClassifier::desktop(IShellItem2* item) const {
    auto link = linkPath(item, shortcut);
    if (!local(link))
        return false;
    if (SfcIsFileProtected(nullptr, link.c_str()))
        return true;
    Key target, args;
    if (category::under(link, programs)) {
        if (!readLink(link, target, args))
            return false;
        if (!profileProducts.empty() && category::profileCandidate(target, args, localData, roamingData) &&
            local(target)) {
            auto identity = product(target);
            auto it = profileProducts.find(identity);
            if (it != profileProducts.end() && signedBy(target, Text(*it).substr(0, it->find(L'\n'))))
                return true;
        }
        if (!local(defaults))
            return false;
        auto original = defaults + link.substr(programs.size());
        Key other, otherArgs;
        if (!readLink(original, other, otherArgs))
            return false;
        return category::templateMatch(category::equal(target, other), args == otherArgs,
                                       SfcIsFileProtected(nullptr, original.c_str()) != FALSE,
                                       local(target) && SfcIsFileProtected(nullptr, target.c_str()));
    }
    // 用户自己创建的宿主快捷方式不能继承系统工具的分类。
    if (!category::under(link, common) || !readLink(link, target, args) || !local(target))
        return false;
    const auto& root = category::under(target, programFiles) ? programFiles : programFiles32;
    if (!category::under(target, root))
        return false;
    for (const auto& dir : external)
        if (category::under(target, dir) && args.find(L"--app") == Key::npos)
            return true;
    auto end = target.find(L'\\', root.size() + 1);
    if (end == Key::npos)
        return false;
    auto base = target.substr(0, end);
    auto exe = base.substr(root.size()) + L".exe";
    // 仅匹配与部署包中同名启动器具有相同产品和公司信息的公共入口。
    for (const auto& dir : installed) {
        auto file = dir + exe;
        if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES)
            continue;
        auto key = product(file);
        if (!key.empty() && key == product(base + exe) && key == product(target))
            return true;
    }
    return false;
}

bool AppClassifier::builtIn(IShellItem2* item, const std::wstring& id) const noexcept try {
    auto sep = id.find(L'!');
    if (sep != Key::npos && sep && sep + 1 < id.size() && packages.contains(id.substr(0, sep)))
        return true;
    return desktop(item);
} catch (...) {
    return false;
}
} // namespace plusmenu::catalog
