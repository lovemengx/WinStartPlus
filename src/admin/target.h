#pragma once
#include "protocol.h"
#include <string>

namespace plusmenu::admin {
struct FileFingerprint {
    std::wstring path, hash{};
    DWORD volume{}, indexHigh{}, indexLow{};
};
struct Target {
    std::wstring key, path, args, cwd, pathHash;
};
enum class TargetKind {
    Executable,
    Batch,
    PowerShell,
    WindowsScript
};

// 打开并锁定文件以排除校验后被替换，返回的句柄由调用者关闭。
bool inspectFile(const std::wstring& path, FileFingerprint& out, HANDLE* held = nullptr);
bool fingerprintMatches(const FileFingerprint& a, const FileFingerprint& b);
bool targetKind(const std::wstring& path, TargetKind& kind);
bool resolveTarget(const std::wstring& key, Target& out);
bool validResolvedTarget(const Target& target);
bool lockTarget(const Target& target, FileFingerprint& out, HANDLE& file);
bool buildLaunchCommand(const Target& target, std::wstring& application, std::wstring& command);
bool validKey(const std::wstring& key);
} // namespace plusmenu::admin
