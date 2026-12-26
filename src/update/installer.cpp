#include "installer.h"
#include "elevation.h"
#include "transaction.h"
#include "../platform/cleanup.h"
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
Handle launch(const fs::path& path, const std::wstring& args, DWORD& pid, HANDLE mapped) {
    std::wstring cmd = L"\"" + path.wstring() + L"\" " + args;
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(STARTUPINFOW);
    std::vector<BYTE> buffer;
    Handle inherited(nullptr, CloseHandle);
    ScopeExit release([&] {
        if (si.lpAttributeList)
            DeleteProcThreadAttributeList(si.lpAttributeList);
    });
    HANDLE copy{};
    if (mapped) {
        if (!DuplicateHandle(GetCurrentProcess(), mapped, GetCurrentProcess(), &copy,
                             DELETE | FILE_READ_ATTRIBUTES, TRUE, 0))
            return {nullptr, CloseHandle};
        inherited.reset(copy);
        SIZE_T size{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        buffer.resize(size);
        auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
        if (!InitializeProcThreadAttributeList(list, 1, 0, &size))
            return {nullptr, CloseHandle};
        si.lpAttributeList = list;
        si.StartupInfo.cb = sizeof(si);
        if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &copy, sizeof(copy),
                                       nullptr, nullptr))
            return {nullptr, CloseHandle};
        cmd += L" " + std::to_wstring(reinterpret_cast<UINT_PTR>(copy));
    }
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, mapped != nullptr,
                        mapped ? EXTENDED_STARTUPINFO_PRESENT : 0, nullptr, path.parent_path().c_str(),
                        &si.StartupInfo, &pi))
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

bool install(const Release& release, std::string_view bytes) {
    return transaction().apply(executable(), release, bytes);
}

// 旧进程释放托盘和单实例锁后继续监督新进程，直到新控制窗口准备完毕。
void restart() {
    auto path = executable();
    DWORD pid{};
    Handle mapped(takeRetiredImage(), CloseHandle);
    auto process = launch(path, L"--updated temp", pid, mapped.get());
    if (process) {
        for (int i = 0; i < 150 && WaitForSingleObject(process.get(), 100) == WAIT_TIMEOUT; ++i) {
            HWND w = FindWindowW(controllerClass, nullptr);
            DWORD owner{};
            if (w && GetWindowThreadProcessId(w, &owner) && owner == pid && GetPropW(w, stateProp)) {
                if (!finishInstall(true))
                    transaction().commit();
                return;
            }
        }
        if (WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT) {
            TerminateProcess(process.get(), 1);
            WaitForSingleObject(process.get(), 5000);
        }
    }
    bool ok = rollback() && launch(path, mapped ? L"--restored" : L"", pid, mapped.get());
    MessageBoxW(nullptr,
                ok ? L"新版启动失败，已恢复旧版。"
                   : L"升级失败，请检查临时目录中的 WinStartPlus-Update-*.bak。",
                L"WinStartPlus", MB_ICONERROR);
}

// 只接受启动时继承、位于本程序目录且符合随机暂存名的文件句柄。
static void cleanupMapped(const wchar_t* value) {
    wchar_t* end{};
    auto raw = reinterpret_cast<HANDLE>(_wcstoui64(value, &end, 10));
    DWORD flags{};
    if (!raw || *end || !GetHandleInformation(raw, &flags) || !(flags & HANDLE_FLAG_INHERIT))
        return;
    wchar_t path[32768]{};
    DWORD n = GetFinalPathNameByHandleW(raw, path, 32768, FILE_NAME_OPENED);
    if (!n || n >= 32768)
        return;
    std::wstring_view full(path);
    if (!full.starts_with(L"\\\\?\\"))
        return;
    fs::path file(full.substr(4));
    if (file.parent_path() != executable().parent_path() || !isStageName(file.filename()))
        return;
    SetHandleInformation(raw, HANDLE_FLAG_INHERIT, 0);
    std::thread([h = Handle(raw, CloseHandle)] {
        FILE_DISPOSITION_INFO remove{TRUE};
        for (int i = 0; i < 600; ++i) {
            if (SetFileInformationByHandle(h.get(), FileDispositionInfo, &remove, sizeof(remove)))
                return;
            Sleep(100);
        }
    }).detach();
}

void cleanupPrevious(const wchar_t* args) {
    for (auto prefix : {std::wstring_view(L"--updated temp "), std::wstring_view(L"--restored ")})
        if (std::wstring_view(args).starts_with(prefix))
            tryCleanup([&] { cleanupMapped(args + prefix.size()); });
    tryCleanup([] { cleanCommitted(); });
    // 兼容由旧版发起的 --updated PID，不用新版本命令行指定任何备份路径。
    if (!std::wstring_view(args).starts_with(L"--updated "))
        return;
    wchar_t* end{};
    auto pid = wcstoul(args + 10, &end, 10);
    if (!pid || *end)
        return;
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
