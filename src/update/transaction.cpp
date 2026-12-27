#include "transaction.h"
#include "../platform/cleanup.h"
#include <objbase.h>
#include <sddl.h>
#include <vector>

namespace plusmenu::update {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
constexpr wchar_t prefix[] = L"WinStartPlus-Update-";

std::wstring uniqueId() {
    GUID guid{};
    wchar_t text[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, text, 40))
        throw std::runtime_error("Update identifier");
    return text;
}

fs::path tempRoot() {
    // 提权进程不信任从调用方继承的 TEMP 环境变量。
    HANDLE raw{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw))
        throw std::runtime_error("Update token");
    Handle token(raw, CloseHandle);
    TOKEN_ELEVATION elevation{};
    DWORD length{};
    if (!GetTokenInformation(raw, TokenElevation, &elevation, sizeof(elevation), &length))
        throw std::runtime_error("Update permissions");
    if (!elevation.TokenIsElevated)
        return fs::temp_directory_path();
    wchar_t windows[MAX_PATH]{};
    auto n = GetSystemWindowsDirectoryW(windows, MAX_PATH);
    if (!n || n >= MAX_PATH)
        throw std::runtime_error("System directory");
    return fs::path(windows) / L"Temp";
}

Handle createBackup(const fs::path& path) {
    PSECURITY_DESCRIPTOR acl{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;OW)",
                                                              SDDL_REVISION_1, &acl, nullptr))
        return {nullptr, CloseHandle};
    ScopeExit free([&] { LocalFree(acl); });
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), acl, FALSE};
    auto raw = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, &attributes, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    return {raw == INVALID_HANDLE_VALUE ? nullptr : raw, CloseHandle};
}

std::string readFile(HANDLE file) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 64 * 1024 * 1024 ||
        !SetFilePointerEx(file, {}, nullptr, FILE_BEGIN))
        throw std::runtime_error("Update file size");
    std::string bytes(size_t(size.QuadPart), '\0');
    DWORD count{};
    if (!ReadFile(file, bytes.data(), DWORD(bytes.size()), &count, nullptr) || count != bytes.size())
        throw std::runtime_error("Update file read");
    return bytes;
}

Handle openImage(const fs::path& path, DWORD access) {
    auto raw = CreateFileW(path.c_str(), GENERIC_READ | access,
                           access == DELETE ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
        throw std::runtime_error("Open update image");
    Handle file(raw, CloseHandle);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(raw, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Unexpected update image");
    return file;
}

bool writeFile(HANDLE file, std::string_view bytes) {
    DWORD count{};
    return WriteFile(file, bytes.data(), DWORD(bytes.size()), &count, nullptr) && count == bytes.size() &&
           FlushFileBuffers(file);
}

bool renameHandle(HANDLE file, const fs::path& destination, DWORD flags) {
    auto bytes = destination.native().size() * sizeof(wchar_t);
    std::vector<BYTE> data(sizeof(FILE_RENAME_INFO) + bytes);
    auto info = reinterpret_cast<FILE_RENAME_INFO*>(data.data());
    info->Flags = flags;
    info->FileNameLength = DWORD(bytes);
    memcpy(info->FileName, destination.c_str(), bytes);
    return SetFileInformationByHandle(file, FileRenameInfoEx, info, DWORD(data.size())) != FALSE;
}

// 不把正在运行的映像重命名成备份。只在目标卷短暂写入待切换的文件，
// 用同卷重命名一次切换目录项；老进程继续使用已映射的对象。
bool publishImage(const fs::path& target, std::string_view bytes, std::optional<Version> version,
                  Handle* retired = nullptr, HANDLE source = nullptr) {
    const auto stage = target.parent_path() / (prefix + uniqueId() + L".tmp");
    auto raw =
        CreateFileW(stage.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
        return false;
    bool published = false;
    ScopeExit cleanup([&] {
        if (!published) {
            for (int i = 0; i < 10; ++i) {
                if (DeleteFileW(stage.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND)
                    return;
                Sleep(50);
            }
        }
    });
    Handle writer(raw, CloseHandle);
    BY_HANDLE_FILE_INFORMATION created{}, reopened{};
    if (!GetFileInformationByHandle(raw, &created) || !writeFile(raw, bytes))
        return false;
    writer.reset();
    if (version && !validImage(stage, *version))
        return false;
    auto ready = openImage(stage, DELETE);
    if (!GetFileInformationByHandle(ready.get(), &reopened) || reopened.nNumberOfLinks != 1 ||
        reopened.dwVolumeSerialNumber != created.dwVolumeSerialNumber ||
        reopened.nFileIndexHigh != created.nFileIndexHigh ||
        reopened.nFileIndexLow != created.nFileIndexLow || readFile(ready.get()) != bytes)
        return false;
    published = renameHandle(ready.get(), target,
                             FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS);
    if (published || !retired || GetLastError() != ERROR_ACCESS_DENIED)
        return published;
    // NTFS 不允许移除映射中映像的最后一个文件名。为它暂留一个链接，
    // 仍用一次重命名切换正式文件。回滚数据始终从独立的临时副本读取。
    auto link = target.parent_path() / (prefix + uniqueId() + L".tmp");
    if ((GetFileAttributesW(target.c_str()) & FILE_ATTRIBUTE_READONLY) ||
        !CreateHardLinkW(link.c_str(), target.c_str(), nullptr))
        return false;
    ScopeExit unlink([&] {
        if (!published)
            DeleteFileW(link.c_str());
    });
    auto mapped = openImage(link, DELETE | FILE_READ_ATTRIBUTES);
    BY_HANDLE_FILE_INFORMATION info{}, original{};
    if (!GetFileInformationByHandle(source, &original) || !GetFileInformationByHandle(mapped.get(), &info) ||
        original.dwVolumeSerialNumber != info.dwVolumeSerialNumber ||
        original.nFileIndexHigh != info.nFileIndexHigh || original.nFileIndexLow != info.nFileIndexLow ||
        info.nNumberOfLinks != 2 || (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY))
        return false;
    published = renameHandle(ready.get(), target,
                             FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS);
    if (published)
        *retired = std::move(mapped);
    return published;
}

bool discard(HANDLE file) {
    FILE_DISPOSITION_INFO remove{TRUE};
    return SetFileInformationByHandle(file, FileDispositionInfo, &remove, sizeof(remove)) != FALSE;
}
} // namespace

Transaction& transaction() {
    static Transaction update;
    return update;
}

bool Transaction::apply(const fs::path& file, const Release& release, std::string_view bytes,
                        std::wstring_view expectedOriginal) try {
    auto version = parseVersion(release.tag);
    if (backup || !version || !release.installable() || bytes.size() != release.size ||
        sha256(bytes) != release.digest)
        return false;
    target = fs::absolute(file);
    auto original = openImage(target, 0);
    auto old = readFile(original.get());
    originalDigest = sha256(old);
    if (!expectedOriginal.empty() && originalDigest != expectedOriginal)
        return false;
    installedDigest = release.digest;
    path = tempRoot() / (prefix + uniqueId() + L".bak");
    backup = createBackup(path);
    if (!backup)
        return false;
    bool applied = false;
    ScopeExit failure([&] {
        if (!applied)
            commit();
    });
    if (!writeFile(backup.get(), old) || sha256(readFile(backup.get())) != originalDigest)
        return false;
    applied = publishImage(target, bytes, version, &retired, original.get());
    return applied;
} catch (...) {
    return false;
}

bool Transaction::rollback() noexcept try {
    if (!backup)
        return false;
    auto bytes = readFile(backup.get());
    if (sha256(bytes) != originalDigest)
        return false;
    // 防止回滚覆盖其他进程随后安装的版本。
    if (GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES) {
        auto current = openImage(target, 0);
        if (sha256(readFile(current.get())) != installedDigest)
            return false;
    } else if (GetLastError() != ERROR_FILE_NOT_FOUND)
        return false;
    if (!publishImage(target, bytes, std::nullopt))
        return false;
    commit();
    return true;
} catch (...) {
    return false;
}

void Transaction::commit() noexcept {
    if (!backup)
        return;
    // 用创建时持有的独占句柄删除，避免跨权限重开和临时路径被替换。
    if (!discard(backup.get())) {
        tryCleanup([&] {
            auto done = path;
            done.replace_extension(L".done");
            if (renameHandle(backup.get(), done, 0)) {
                backup.reset();
                DeleteFileW(done.c_str());
            }
        });
    }
    backup.reset();
}

static bool matches(const fs::path& name, const wchar_t* extension) {
    auto stem = name.stem().wstring();
    GUID guid{};
    return stem.starts_with(prefix) && stem.size() == std::size(prefix) - 1 + 38 &&
           name.extension() == extension && stem[std::size(prefix) - 1] == L'{' &&
           SUCCEEDED(CLSIDFromString(stem.c_str() + std::size(prefix) - 1, &guid));
}
bool isStageName(const fs::path& name) {
    return matches(name, L".tmp");
}

// 只清理明确已提交的备份和超时的安装暂存文件，绝不扫描 .bak。
static void cleanFiles(const fs::path& root, const wchar_t* extension, bool staleOnly) {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    auto ticks = [](FILETIME time) { return (ULONGLONG(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
    WIN32_FIND_DATAW data{};
    auto search = FindFirstFileW((root / (std::wstring(prefix) + L"{*}" + extension)).c_str(), &data);
    if (search == INVALID_HANDLE_VALUE)
        return;
    ScopeExit close([&] { FindClose(search); });
    do {
        fs::path name(data.cFileName);
        if (!matches(name, extension) ||
            (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            continue;
        // 只回收一天前中断的替换，避免干扰同时运行的另一个安装进程。
        if (staleOnly && ticks(data.ftLastWriteTime) >= ticks(now) - 86400ULL * 10000000)
            continue;
        DeleteFileW((root / name).c_str());
    } while (FindNextFileW(search, &data));
}

void cleanCommitted() {
    cleanUpdateFiles(executable().parent_path(), tempRoot());
}

void cleanUpdateFiles(const fs::path& installation, const fs::path& temporary) {
    cleanFiles(installation, L".tmp", true);
    cleanFiles(temporary, L".done", false);
}
} // namespace plusmenu::update
