#pragma once
#include <windows.h>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plusmenu::dllcache {
namespace fs = std::filesystem;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

inline std::wstring filename(const char* bytes, size_t count) {
    unsigned long long hash = 14695981039346656037ULL;
    for (size_t i = 0; i < count; ++i)
        hash = (hash ^ static_cast<unsigned char>(bytes[i])) * 1099511628211ULL;
    return L"WinStartPlus-" + std::to_wstring(hash) + L".dll";
}

inline bool candidate(std::wstring_view name) {
    constexpr std::wstring_view prefix = L"WinStartPlus-", suffix = L".dll";
    if (!name.starts_with(prefix) || !name.ends_with(suffix))
        return false;
    auto digits = name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
    return !digits.empty() && digits.size() <= 20 && digits.find_first_not_of(L"0123456789") == digits.npos;
}

// 校验与删除使用同一文件句柄。不跟随重解析点，也不处理硬链接、只读文件或目录。
inline bool removeUnused(const fs::path& file) {
    constexpr DWORD skip = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY;
    if (GetFileAttributesW(file.c_str()) & skip)
        return true;
    auto raw = CreateFileW(file.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) {
        auto error = GetLastError();
        return error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED;
    }
    Handle handle(raw, CloseHandle);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(raw, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & skip) || info.nFileSizeHigh || info.nFileSizeLow > 64 * 1024 * 1024 ||
        info.nFileSizeLow < 2)
        return true;
    std::vector<char> bytes(info.nFileSizeLow);
    DWORD read{};
    if (!ReadFile(raw, bytes.data(), info.nFileSizeLow, &read, nullptr) || read != info.nFileSizeLow ||
        bytes[0] != 'M' || bytes[1] != 'Z' || filename(bytes.data(), read) != file.filename().native())
        return true;
    FILE_DISPOSITION_INFO disposition{TRUE};
    return SetFileInformationByHandle(raw, FileDispositionInfo, &disposition, sizeof(disposition)) != FALSE;
}

// 仅遍历缓存目录的直接子项。清理失败不影响启动或退出。
// 运行时传入要保留的组件，退出时不排除任何版本。返回是否仍需重试。
inline bool cleanup(const fs::path& dir, const fs::path& keep = {}) noexcept {
    bool pending = false;
    try {
        if (GetFileAttributesW(dir.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
            return false;
        for (const auto& entry : fs::directory_iterator(dir)) {
            const auto& path = entry.path();
            if (path == keep)
                continue;
            if (candidate(path.filename().native()) && !removeUnused(path))
                pending = true;
        }
    } catch (...) {
    }
    return pending;
}
} // namespace plusmenu::dllcache
