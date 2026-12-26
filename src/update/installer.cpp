#include "installer.h"
#include "elevation.h"
#include "../identity.h"
#include <fstream>
#include <algorithm>
#include <thread>
#include <vector>
#include <memory>

namespace plusmenu::update {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
fs::path backupName(DWORD pid) {
    return executable().wstring() + L".previous-" + std::to_wstring(pid);
}
Handle launch(const fs::path& path, const std::wstring& args, DWORD& pid) {
    std::wstring cmd = L"\"" + path.wstring() + L"\" " + args;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        path.parent_path().c_str(), &si, &pi))
        return {nullptr, CloseHandle};
    CloseHandle(pi.hThread);
    pid = pi.dwProcessId;
    return {pi.hProcess, CloseHandle};
}
} // namespace

fs::path executable() {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    return path;
}
fs::path previous() {
    return backupName(GetCurrentProcessId());
}

bool validImage(const fs::path& path, Version version) {
    DWORD type{};
    if (!GetBinaryTypeW(path.c_str(), &type) || type != SCS_64BIT_BINARY)
        return false;
    std::ifstream in(path, std::ios::binary);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!in.read(reinterpret_cast<char*>(&dos), sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        !in.seekg(dos.e_lfanew).read(reinterpret_cast<char*>(&nt), sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        (nt.FileHeader.Characteristics & IMAGE_FILE_DLL))
        return false;
    auto size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    std::vector<BYTE> bytes(size);
    if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, bytes.data()))
        return false;
    void* value{};
    UINT len{};
    if (!VerQueryValueW(bytes.data(), L"\\StringFileInfo\\040904B0\\ProductName", &value, &len) || !len ||
        wcscmp(static_cast<wchar_t*>(value), L"WinStartPlus"))
        return false;
    if (!VerQueryValueW(bytes.data(), L"\\", &value, &len) || len < sizeof(VS_FIXEDFILEINFO))
        return false;
    auto& info = *static_cast<VS_FIXEDFILEINFO*>(value);
    return info.dwProductVersionMS == DWORD(MAKELONG(version[1], version[0])) &&
           info.dwProductVersionLS == DWORD(MAKELONG(0, version[2]));
}

bool restore(const fs::path& target, const fs::path& backup) {
    return MoveFileExW(backup.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) !=
           0;
}

bool replace(const fs::path& target, const fs::path& backup, const Release& r, std::string_view bytes) {
    auto version = parseVersion(r.tag);
    if (!version || !r.installable() || bytes.size() != r.size || sha256(bytes) != r.digest ||
        GetFileAttributesW(backup.c_str()) != INVALID_FILE_ATTRIBUTES)
        return false;
    auto stage = backup.wstring() + L".tmp";
    HANDLE file =
        CreateFileW(stage.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written{};
    bool ok = WriteFile(file, bytes.data(), DWORD(bytes.size()), &written, nullptr) &&
              written == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && validImage(stage, *version)) {
        // ReplaceFileW 需要独占打开替换文件，在此之前核对实际落盘内容。
        std::ifstream in(stage, std::ios::binary);
        char block[32768];
        while (!bytes.empty() && in) {
            auto count = std::min(bytes.size(), sizeof(block));
            if (!in.read(block, count) || bytes.substr(0, count) != std::string_view(block, count))
                break;
            bytes.remove_prefix(count);
        }
        ok = bytes.empty() && in.peek() == std::char_traits<char>::eof() && !in.bad();
        in.close();
        if (ok && ReplaceFileW(target.c_str(), stage.c_str(), backup.c_str(), 0, nullptr, nullptr))
            return true;
    }
    if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES)
        restore(target, backup);
    DeleteFileW(stage.c_str());
    return false;
}

bool removeCommittedBackup(const fs::path& backup) {
    auto removed = [&] {
        return GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES &&
               GetLastError() == ERROR_FILE_NOT_FOUND;
    };
    DeleteFileW(backup.c_str());
    if (removed())
        return true;
    // 安装进程自身仍映射着旧 EXE。提交后用关闭即删除的空文件替换目录项，
    // 旧映像由系统在最后一个进程退出时释放。失败时保持原备份供后续清理。
    auto path = fs::absolute(backup).wstring();
    const auto bytes = path.size() * sizeof(wchar_t);
    std::vector<BYTE> buffer(sizeof(FILE_RENAME_INFO) + bytes);
    auto info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    info->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
    info->FileNameLength = DWORD(bytes);
    memcpy(info->FileName, path.data(), bytes);
    auto temp = path + L".cleanup";
    HANDLE raw = CreateFileW(temp.c_str(), DELETE, FILE_SHARE_DELETE, nullptr, CREATE_NEW,
                             FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
        return false;
    Handle file(raw, CloseHandle);
    if (!SetFileInformationByHandle(raw, FileRenameInfoEx, info, DWORD(buffer.size())))
        return removed();
    file.reset();
    for (int i = 0; i < 20 && !removed(); ++i)
        Sleep(25);
    return removed();
}

// 旧进程释放托盘和单实例锁后继续监督新进程，直到新控制窗口准备完毕。
void restart() {
    auto path = executable();
    DWORD pid{};
    auto process = launch(path, L"--updated " + std::to_wstring(GetCurrentProcessId()), pid);
    if (process) {
        for (int i = 0; i < 150 && WaitForSingleObject(process.get(), 100) == WAIT_TIMEOUT; ++i) {
            HWND w = FindWindowW(controllerClass, nullptr);
            DWORD owner{};
            if (w && GetWindowThreadProcessId(w, &owner) && owner == pid && GetPropW(w, stateProp)) {
                if (!finishInstall(true))
                    removeCommittedBackup(previous());
                return;
            }
        }
        if (WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT) {
            TerminateProcess(process.get(), 1);
            WaitForSingleObject(process.get(), 5000);
        }
    }
    bool ok = rollback() && launch(path, L"", pid);
    MessageBoxW(nullptr, ok ? L"新版启动失败，已恢复旧版。" : L"升级失败，请检查程序目录中的旧版备份。",
                L"WinStartPlus", MB_ICONERROR);
}

void cleanupPrevious(const wchar_t* args) {
    if (!std::wstring_view(args).starts_with(L"--updated "))
        return;
    auto pid = wcstoul(args + 10, nullptr, 10);
    auto backup = backupName(pid);
    Handle parent(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
    wchar_t path[32768]{};
    DWORD n = 32768;
    if (!parent || !QueryFullProcessImageNameW(parent.get(), 0, path, &n) ||
        (executable() != path && backup != path))
        return;
    std::thread([h = std::move(parent), backup] {
        if (WaitForSingleObject(h.get(), 30000) != WAIT_OBJECT_0)
            return;
        // 管理员安装进程可能比托盘进程稍晚退出。
        for (int i = 0; i < 20 && !DeleteFileW(backup.c_str()); ++i) {
            if (GetLastError() == ERROR_FILE_NOT_FOUND)
                break;
            Sleep(100);
        }
    }).detach();
}
} // namespace plusmenu::update
