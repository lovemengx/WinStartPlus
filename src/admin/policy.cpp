#include "policy.h"
#include "account.h"
#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <algorithm>
#include <fstream>
#include <memory>

namespace plusmenu::admin {
namespace {
std::wstring known(REFKNOWNFOLDERID id) {
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) || !raw)
        return {};
    std::wstring out(raw);
    CoTaskMemFree(raw);
    return out;
}
bool samePath(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) == CSTR_EQUAL;
}
void podOut(std::vector<uint8_t>& out, const void* p, size_t n) {
    auto b = static_cast<const uint8_t*>(p);
    out.insert(out.end(), b, b + n);
}
template <class T> void put(std::vector<uint8_t>& out, T v) {
    podOut(out, &v, sizeof(v));
}
void putText(std::vector<uint8_t>& out, const std::wstring& s) {
    put(out, uint32_t(s.size()));
    if (!s.empty())
        podOut(out, s.data(), s.size() * sizeof(wchar_t));
}
struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    template <class T> T get() {
        if (size_t(end - p) < sizeof(T))
            throw std::runtime_error("policy short");
        T v{};
        memcpy(&v, p, sizeof(v));
        p += sizeof(T);
        return v;
    }
    std::wstring text() {
        auto n = get<uint32_t>();
        if (n > maxText || size_t(end - p) < size_t(n) * sizeof(wchar_t))
            throw std::runtime_error("policy text");
        std::wstring s(reinterpret_cast<const wchar_t*>(p), n);
        p += size_t(n) * sizeof(wchar_t);
        if (s.find(L'\0') != s.npos)
            throw std::runtime_error("policy nul");
        return s;
    }
};
struct Handle {
    HANDLE value{INVALID_HANDLE_VALUE};
    ~Handle() {
        if (value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
bool trustedOwner(HANDLE handle) {
    PSID owner{};
    PSECURITY_DESCRIPTOR descriptor{};
    if (GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr,
                        &descriptor) != ERROR_SUCCESS)
        return false;
    std::unique_ptr<void, decltype(&LocalFree)> freeDescriptor(descriptor, LocalFree);
    LPWSTR text{};
    if (!owner || !ConvertSidToStringSidW(owner, &text))
        return false;
    std::wstring sid(text);
    LocalFree(text);
    return sid == L"S-1-5-18" || sid == L"S-1-5-32-544";
}
bool openRealDirectory(const std::wstring& path, Handle& out) {
    HANDLE raw =
        CreateFileW(path.c_str(), READ_CONTROL | WRITE_DAC | WRITE_OWNER | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
        return false;
    out.value = raw;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(raw, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return false;
    wchar_t finalPath[32768]{};
    auto n = GetFinalPathNameByHandleW(raw, finalPath, ARRAYSIZE(finalPath),
                                       FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!n || n >= ARRAYSIZE(finalPath))
        return false;
    std::wstring canonical(finalPath, n);
    if (canonical.starts_with(L"\\\\?\\"))
        canonical.erase(0, 4);
    return samePath(canonical, path);
}
bool protectDirectory(const std::wstring& path, const std::wstring& programData) {
    if (!samePath(programData, known(FOLDERID_ProgramData)))
        return false;
    enablePrivilege(SE_RESTORE_NAME);
    enablePrivilege(SE_TAKE_OWNERSHIP_NAME);
    Handle base;
    if (!openRealDirectory(programData, base))
        return false;
    PSECURITY_DESCRIPTOR descriptor{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)",
                                                              SDDL_REVISION_1, &descriptor, nullptr))
        return false;
    std::unique_ptr<void, decltype(&LocalFree)> freeDescriptor(descriptor, LocalFree);
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    auto current = programData + L"\\WinStartPlus";
    if (!CreateDirectoryW(current.c_str(), &attributes) && GetLastError() != ERROR_ALREADY_EXISTS)
        return false;
    Handle first;
    if (!openRealDirectory(current, first))
        return false;
    // A normal user may pre-create folders under ProgramData. Only inherit a
    // folder already owned by SYSTEM or Administrators; otherwise fail closed.
    if (!trustedOwner(first.value))
        return false;
    current += L"\\Admin";
    if (!CreateDirectoryW(current.c_str(), &attributes) && GetLastError() != ERROR_ALREADY_EXISTS)
        return false;
    Handle admin;
    if (!openRealDirectory(current, admin) || !trustedOwner(admin.value))
        return false;
    if (!samePath(path, current))
        return false;
    PSID owner{};
    PACL dacl{};
    BOOL present{}, defaulted{};
    if (!GetSecurityDescriptorOwner(descriptor, &owner, &defaulted) || !owner ||
        !GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted) || !present)
        return false;
    for (HANDLE directory : {first.value, admin.value})
        if (SetSecurityInfo(directory, SE_FILE_OBJECT,
                            OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION |
                                PROTECTED_DACL_SECURITY_INFORMATION,
                            owner, nullptr, dacl, nullptr) != ERROR_SUCCESS ||
            !trustedOwner(directory))
            return false;
    return true;
}
} // namespace

std::wstring protectedDirectory() {
    auto base = known(FOLDERID_ProgramData);
    return base.empty() ? std::wstring{} : base + L"\\WinStartPlus\\Admin";
}
std::wstring serviceExecutable() {
    auto dir = protectedDirectory();
    return dir.empty() ? std::wstring{} : dir + L"\\WinStartPlus.exe";
}
std::filesystem::path policyFile() {
    auto dir = protectedDirectory();
    return dir.empty() ? std::filesystem::path{} : std::filesystem::path(dir) / L"policy.bin";
}
bool ensureProtectedDirectory(const std::wstring& path) {
    if (path.empty() || !samePath(path, protectedDirectory()))
        return false;
    auto base = known(FOLDERID_ProgramData);
    return !base.empty() && protectDirectory(path, base);
}

PolicyStore::PolicyStore(std::filesystem::path p) : file(std::move(p)) {}
bool PolicyStore::load() {
    users.clear();
    if (file.empty() || !std::filesystem::exists(file))
        return true;
    return loadFromDisk();
}
bool PolicyStore::loadFromDisk() {
    try {
        std::ifstream in(file, std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
        if (bytes.size() < 12 || bytes.size() > 16 * 1024 * 1024)
            return false;
        Reader r{bytes.data(), bytes.data() + bytes.size()};
        if (r.get<uint32_t>() != 0x57535050)
            return false;
        auto version = r.get<uint32_t>();
        if (version != 1 && version != 2)
            return false;
        auto count = r.get<uint32_t>();
        if (count > 128)
            return false;
        std::vector<UserPolicy> next;
        for (uint32_t i = 0; i < count; ++i) {
            UserPolicy u;
            u.sid = r.text();
            u.trayPath = r.text();
            u.trayHash = r.text();
            if (u.sid.empty() || u.trayPath.empty() || !validFileHash(u.trayHash))
                return false;
            if (version == 1) {
                auto targets = r.get<uint32_t>();
                if (targets > 512)
                    return false;
                // Legacy per-app catalogs are no longer authorization inputs.
                for (uint32_t j = 0; j < targets; ++j) {
                    for (int field = 0; field < 7; ++field)
                        (void)r.text();
                    (void)r.get<uint32_t>();
                }
            }
            next.push_back(std::move(u));
        }
        if (r.p != r.end)
            return false;
        users = std::move(next);
        return true;
    } catch (...) {
        return false;
    }
}
bool PolicyStore::saveToDisk() const {
    if (file.empty())
        return false;
    try {
        std::vector<uint8_t> bytes;
        put(bytes, uint32_t(0x57535050));
        put(bytes, uint32_t(2));
        put(bytes, uint32_t(users.size()));
        for (const auto& u : users) {
            putText(bytes, u.sid);
            putText(bytes, u.trayPath);
            putText(bytes, u.trayHash);
        }
        auto temp = file.wstring() + L".tmp";
        {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            if (!out)
                return false;
            out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
            if (!out)
                return false;
        }
        return MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) !=
               FALSE;
    } catch (...) {
        return false;
    }
}
bool PolicyStore::enroll(const UserPolicy& p) {
    if (p.sid.empty() || p.trayPath.empty() || !validFileHash(p.trayHash))
        return false;
    auto next = users;
    bool replaced = false;
    for (auto& u : next)
        if (u.sid == p.sid) {
            u = p;
            replaced = true;
            break;
        }
    if (!replaced)
        next.push_back(p);
    if (next.size() > 128)
        return false;
    auto old = users;
    users = std::move(next);
    if (!saveToDisk()) {
        users = std::move(old);
        return false;
    }
    return true;
}
bool PolicyStore::remove(const std::wstring& sid) {
    auto old = users;
    std::erase_if(users, [&](const auto& u) { return u.sid == sid; });
    if (users.size() == old.size())
        return true;
    if (!saveToDisk()) {
        users = std::move(old);
        return false;
    }
    return true;
}
const UserPolicy* PolicyStore::find(const std::wstring& sid) const {
    for (const auto& u : users)
        if (u.sid == sid)
            return &u;
    return nullptr;
}
} // namespace plusmenu::admin
