#include "target.h"
#include <bcrypt.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <algorithm>
#include <cwctype>
#include <memory>

namespace plusmenu::admin {
namespace {
bool equal(const std::wstring& a, const std::wstring& b, bool ignoreCase = true) {
    return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()),
                                ignoreCase ? TRUE : FALSE) == CSTR_EQUAL;
}
std::wstring expand(const std::wstring& value) {
    if (value.find(L'%') == value.npos)
        return value;
    DWORD n = ExpandEnvironmentStringsW(value.c_str(), nullptr, 0);
    if (!n || n > maxText)
        return {};
    std::wstring result(n, L'\0');
    if (!ExpandEnvironmentStringsW(value.c_str(), result.data(), n))
        return {};
    while (!result.empty() && result.back() == L'\0')
        result.pop_back();
    return result;
}
bool hexHash(HANDLE file, std::wstring& hex) {
    BCRYPT_ALG_HANDLE alg{};
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    struct Closer {
        BCRYPT_ALG_HANDLE h;
        ~Closer() {
            if (h)
                BCryptCloseAlgorithmProvider(h, 0);
        }
    } close{alg};
    BCRYPT_HASH_HANDLE hash{};
    if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) < 0)
        return false;
    struct HashCloser {
        BCRYPT_HASH_HANDLE h;
        ~HashCloser() {
            if (h)
                BCryptDestroyHash(h);
        }
    } closeHash{hash};
    std::vector<uint8_t> buffer(64 * 1024);
    DWORD read{};
    for (;;) {
        if (!ReadFile(file, buffer.data(), DWORD(buffer.size()), &read, nullptr)) {
            if (GetLastError() == ERROR_HANDLE_EOF)
                break;
            return false;
        }
        if (!read)
            break;
        if (BCryptHashData(hash, buffer.data(), read, 0) < 0)
            return false;
    }
    BYTE digest[32]{};
    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0)
        return false;
    static constexpr wchar_t digits[] = L"0123456789abcdef";
    hex.resize(64);
    for (size_t i = 0; i < sizeof(digest); ++i) {
        hex[i * 2] = digits[digest[i] >> 4];
        hex[i * 2 + 1] = digits[digest[i] & 15];
    }
    LARGE_INTEGER zero{};
    SetFilePointerEx(file, zero, nullptr, FILE_BEGIN);
    return true;
}
bool readProperty(IShellItem2* item, const PROPERTYKEY& key, std::wstring& out) {
    PWSTR raw{};
    if (FAILED(item->GetString(key, &raw)) || !raw)
        return false;
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> free(raw, CoTaskMemFree);
    out = raw;
    return true;
}
bool peFile(const std::wstring& path) {
    DWORD type{};
    return GetBinaryTypeW(path.c_str(), &type) &&
           (type == SCS_32BIT_BINARY || type == SCS_64BIT_BINARY || type == SCS_WOW_BINARY);
}
std::wstring parentPath(const std::wstring& path) {
    auto slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring{} : path.substr(0, slash);
}
bool lookupAumid(const std::wstring& id, Target& out) {
    IShellItem2* item{};
    auto path = L"shell:AppsFolder\\" + id;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) || !item)
        return false;
    std::unique_ptr<IShellItem2, decltype([](IShellItem2* p) { p->Release(); })> hold(item);
    std::wstring target;
    if (!readProperty(item, PKEY_Link_TargetParsingPath, target) || target.empty())
        return false;
    target = expand(target);
    if (target.find(L"\\WindowsApps\\") != target.npos)
        return false;
    FileFingerprint print;
    if (!inspectFile(target, print) || print.path.empty())
        return false;
    TargetKind kind{};
    if (!targetKind(print.path, kind) || (kind == TargetKind::Executable && !peFile(print.path)))
        return false;
    std::wstring args, cwd;
    readProperty(item, PKEY_Link_Arguments, args);
    (void)cwd;
    out.path = print.path;
    out.args = args;
    out.cwd = parentPath(print.path);
    out.pathHash = print.hash;
    return true;
}
bool fromShortcut(const std::wstring& shortcut, Target& out) {
    FileFingerprint linkPrint;
    if (!inspectFile(shortcut, linkPrint))
        return false;
    IShellLinkW* raw{};
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&raw))) || !raw)
        return false;
    std::unique_ptr<IShellLinkW, decltype([](IShellLinkW* p) { p->Release(); })> link(raw);
    IPersistFile* rawFile{};
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(&rawFile))) || !rawFile)
        return false;
    std::unique_ptr<IPersistFile, decltype([](IPersistFile* p) { p->Release(); })> file(rawFile);
    if (FAILED(file->Load(linkPrint.path.c_str(), STGM_READ)))
        return false;
    wchar_t target[maxText + 1]{}, args[maxText + 1]{}, cwd[maxText + 1]{};
    if (FAILED(link->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH)) || !target[0])
        return false;
    if (FAILED(link->GetArguments(args, ARRAYSIZE(args))) ||
        FAILED(link->GetWorkingDirectory(cwd, ARRAYSIZE(cwd))))
        return false;
    auto expanded = expand(target);
    TargetKind kind{};
    if (!targetKind(expanded, kind))
        return false;
    FileFingerprint print;
    if (!inspectFile(expanded, print) || (kind == TargetKind::Executable && !peFile(print.path)))
        return false;
    out.path = print.path;
    out.args = expand(args);
    out.cwd = expand(cwd);
    if (out.cwd.empty())
        out.cwd = parentPath(print.path);
    out.pathHash = print.hash;
    return true;
}
std::wstring systemTool(const wchar_t* relative) {
    wchar_t directory[32768]{};
    auto length = GetSystemDirectoryW(directory, ARRAYSIZE(directory));
    if (!length || length >= ARRAYSIZE(directory))
        return {};
    return std::wstring(directory) + L"\\" + relative;
}
std::wstring quoted(const std::wstring& value) {
    return L"\"" + value + L"\"";
}
} // namespace

bool inspectFile(const std::wstring& path, FileFingerprint& out, HANDLE* held) {
    if (held)
        *held = INVALID_HANDLE_VALUE;
    if (path.empty() || path.size() >= maxText || path.starts_with(L"\\\\") || path.starts_with(L"//"))
        return false;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    struct Closer {
        HANDLE h;
        ~Closer() {
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
        }
    } close{file};
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return false;
    wchar_t finalPath[32768]{};
    auto n = GetFinalPathNameByHandleW(file, finalPath, ARRAYSIZE(finalPath),
                                       FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!n || n >= ARRAYSIZE(finalPath))
        return false;
    std::wstring canonical(finalPath, n);
    if (canonical.starts_with(L"\\\\?\\"))
        canonical.erase(0, 4);
    if (canonical.starts_with(L"\\\\") || canonical.size() < 4 || canonical[1] != L':' ||
        canonical[2] != L'\\')
        return false;
    out.path = canonical;
    out.volume = info.dwVolumeSerialNumber;
    out.indexHigh = info.nFileIndexHigh;
    out.indexLow = info.nFileIndexLow;
    if (!hexHash(file, out.hash) || out.hash.size() != 64)
        return false;
    if (held) {
        *held = file;
        close.h = INVALID_HANDLE_VALUE;
    }
    return true;
}

bool fingerprintMatches(const FileFingerprint& a, const FileFingerprint& b) {
    return equal(a.path, b.path) && equal(a.hash, b.hash) && a.volume == b.volume &&
           a.indexHigh == b.indexHigh && a.indexLow == b.indexLow;
}

bool targetKind(const std::wstring& path, TargetKind& kind) {
    auto dot = path.find_last_of(L'.');
    auto slash = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash))
        return false;
    auto extension = path.substr(dot);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t c) { return wchar_t(std::towlower(c)); });
    if (extension == L".exe")
        kind = TargetKind::Executable;
    else if (extension == L".bat" || extension == L".cmd")
        kind = TargetKind::Batch;
    else if (extension == L".ps1")
        kind = TargetKind::PowerShell;
    else if (extension == L".vbs" || extension == L".js" || extension == L".wsf")
        kind = TargetKind::WindowsScript;
    else
        return false;
    return true;
}

bool validKey(const std::wstring& key) {
    if (key.size() <= 7 || key.size() >= maxText ||
        (!key.starts_with(L"tile-W~") && !key.starts_with(L"tile-P~")))
        return false;
    auto id = key.substr(7);
    if (id.find_first_of(L"\"\r\n\t") != id.npos || id.find(L'\0') != id.npos)
        return false;
    if (id.find(L':') == id.npos)
        return !id.empty() && id.front() != L'\\' && id.front() != L'/' && id != L"." && id != L"..";
    return key.starts_with(L"tile-W~") && id.size() > 3 &&
           ((id[0] >= L'A' && id[0] <= L'Z') || (id[0] >= L'a' && id[0] <= L'z')) && id[1] == L':' &&
           id[2] == L'\\' && id.find(L':', 2) == id.npos;
}

bool validResolvedTarget(const Target& target) {
    if (!validKey(target.key) || !target.key.starts_with(L"tile-W~") || target.path.size() < 4 ||
        target.path.size() >= maxText || target.path[1] != L':' || target.path[2] != L'\\' ||
        target.cwd.empty() || target.cwd.size() >= maxText || target.args.size() >= maxText ||
        !validFileHash(target.pathHash))
        return false;
    TargetKind kind{};
    if (!targetKind(target.path, kind))
        return false;
    return true;
}

bool resolveTarget(const std::wstring& key, Target& out) {
    if (!validKey(key) || !key.starts_with(L"tile-W~"))
        return false;
    out = {};
    out.key = key;
    auto id = key.substr(7);
    try {
        if (id.find(L':') == id.npos) {
            if (!lookupAumid(id, out))
                return false;
            out.key = key;
            return validResolvedTarget(out);
        }
        std::wstring lower = id;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](wchar_t c) { return wchar_t(std::towlower(c)); });
        if (lower.ends_with(L".lnk")) {
            if (!fromShortcut(id, out))
                return false;
        } else {
            auto expanded = expand(id);
            TargetKind kind{};
            if (!targetKind(expanded, kind))
                return false;
            FileFingerprint print;
            if (!inspectFile(expanded, print) || (kind == TargetKind::Executable && !peFile(print.path)))
                return false;
            out.path = print.path;
            out.args.clear();
            out.cwd = parentPath(print.path);
            out.pathHash = print.hash;
        }
        out.key = key;
        return validResolvedTarget(out);
    } catch (...) {
        return false;
    }
}

bool lockTarget(const Target& target, FileFingerprint& print, HANDLE& file) {
    file = INVALID_HANDLE_VALUE;
    if (!validResolvedTarget(target) || !inspectFile(target.path, print, &file))
        return false;
    return equal(print.path, target.path) && equal(print.hash, target.pathHash);
}

bool buildLaunchCommand(const Target& target, std::wstring& application, std::wstring& command) {
    if (!validResolvedTarget(target))
        return false;
    TargetKind kind{};
    if (!targetKind(target.path, kind))
        return false;
    application.clear();
    command.clear();
    if (kind == TargetKind::Executable) {
        application = target.path;
        command = quoted(target.path);
        if (!target.args.empty())
            command += L" " + target.args;
        return true;
    }
    if (kind == TargetKind::Batch) {
        application = systemTool(L"cmd.exe");
        if (application.empty())
            return false;
        // /D 禁用 AutoRun，/S 与 Windows 为 .bat/.cmd 注册的 runas 命令保持相同的引用语义。
        command = quoted(application) + L" /D /S /C \"\"" + target.path + L"\"";
        if (!target.args.empty())
            command += L" " + target.args;
        command += L"\"";
        return true;
    }
    if (kind == TargetKind::PowerShell) {
        application = systemTool(L"WindowsPowerShell\\v1.0\\powershell.exe");
        if (application.empty())
            return false;
        command = quoted(application) + L" -NoLogo -NoProfile -File " + quoted(target.path);
        if (!target.args.empty())
            command += L" " + target.args;
        return true;
    }
    application = systemTool(L"wscript.exe");
    if (application.empty())
        return false;
    command = quoted(application) + L" " + quoted(target.path);
    if (!target.args.empty())
        command += L" " + target.args;
    return true;
}
} // namespace plusmenu::admin
