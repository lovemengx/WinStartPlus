#include "../../src/admin/account.h"
#include "../../src/admin/broker.h"
#include "../../src/admin/pipe.h"
#include "../../src/admin/policy.h"
#include "../../src/admin/protocol.h"
#include "../../src/admin/target.h"
#include "../../src/admin/update-binding.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <shobjidl.h>
#include <thread>

using namespace plusmenu::admin;
namespace {
void put(std::vector<uint8_t>& out, const void* data, size_t size) {
    auto bytes = static_cast<const uint8_t*>(data);
    out.insert(out.end(), bytes, bytes + size);
}
template <class T> void put(std::vector<uint8_t>& out, T value) {
    put(out, &value, sizeof(value));
}
void putText(std::vector<uint8_t>& out, const std::wstring& value) {
    put(out, uint32_t(value.size()));
    put(out, value.data(), value.size() * sizeof(wchar_t));
}
void writeFile(const std::filesystem::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
    assert(out.good());
}
bool run(const std::wstring& application, std::wstring command, const std::filesystem::path& cwd) {
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(0);
    if (!CreateProcessW(application.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        cwd.c_str(), &startup, &process))
        return false;
    WaitForSingleObject(process.hProcess, 15000);
    DWORD code{};
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return code == 0;
}
std::string readText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string value((std::istreambuf_iterator<char>(in)), {});
    while (!value.empty() && (value.back() == '\r' || value.back() == '\n'))
        value.pop_back();
    return value;
}
void saveShortcut(const std::filesystem::path& shortcut, const std::filesystem::path& target,
                  const std::wstring& args, const std::filesystem::path& cwd) {
    IShellLinkW* link{};
    assert(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))));
    assert(SUCCEEDED(link->SetPath(target.c_str())));
    assert(SUCCEEDED(link->SetArguments(args.c_str())));
    assert(SUCCEEDED(link->SetWorkingDirectory(cwd.c_str())));
    IPersistFile* file{};
    assert(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))));
    assert(SUCCEEDED(file->Save(shortcut.c_str(), TRUE)));
    file->Release();
    link->Release();
}
void testProtocol() {
    for (Kind kind : {Kind::Query, Kind::Enroll, Kind::Disable, Kind::LaunchTile, Kind::MoveWindow,
                      Kind::InstallUpdate, Kind::Rebind, Kind::PrepareRebind}) {
        Request request;
        request.kind = kind;
        request.id = 0x123456789abcdef0ull;
        request.key = L"tile-W~C:\\Apps\\Example.lnk";
        request.hwnd = 123;
        request.monitor = 456;
        request.peerPid = 77;
        request.tag = L"v9.9.9";
        request.digest = std::wstring(64, L'a');
        if (kind == Kind::InstallUpdate || kind == Kind::PrepareRebind)
            request.digest = L"sha256:" + request.digest;
        request.size = 999;
        request.enrollment.sid = L"S-1-5-21-1-2-3-1001";
        request.enrollment.trayPath = L"C:\\Apps\\WinStartPlus.exe";
        request.enrollment.trayHash = std::wstring(64, L'b');
        auto bytes = encodeRequest(request);
        auto parsed = decodeRequest(bytes.data(), bytes.size());
        assert(parsed.kind == kind && parsed.id == request.id);
        if (kind == Kind::Enroll)
            assert(parsed.enrollment.sid == request.enrollment.sid &&
                   parsed.enrollment.trayHash == request.enrollment.trayHash);
        if (kind == Kind::LaunchTile)
            assert(parsed.key == request.key);
        if (kind == Kind::MoveWindow)
            assert(parsed.hwnd == 123 && parsed.monitor == 456 && parsed.peerPid == 77);
        if (kind == Kind::InstallUpdate)
            assert(parsed.key == request.key && parsed.tag == request.tag &&
                   parsed.digest == request.digest && parsed.size == 999 && parsed.peerPid == 77);
        if (kind == Kind::Rebind)
            assert(parsed.digest == request.digest);
        if (kind == Kind::PrepareRebind)
            assert(parsed.digest == request.digest && parsed.peerPid == 77);
        bool rejected = false;
        try {
            bytes[8] ^= 1;
            decodeRequest(bytes.data(), bytes.size());
        } catch (...) {
            rejected = true;
        }
        assert(rejected);
        rejected = false;
        try {
            decodeRequest(bytes.data(), bytes.size() - 1);
        } catch (...) {
            rejected = true;
        }
        assert(rejected);
    }
    Response response;
    response.status = Status::Ok;
    response.id = 42;
    response.pid = 99;
    response.detail = 7;
    auto wire = encodeResponse(response);
    assert(wire.size() == 28);
    auto got = decodeResponse(wire.data(), wire.size());
    assert(got.status == Status::Ok && got.id == 42 && got.pid == 99 && got.detail == 7);
    assert(validFileHash(std::wstring(64, L'a')));
    assert(!validFileHash(L"sha256:" + std::wstring(64, L'a')));
    assert(validReleaseDigest(L"sha256:" + std::wstring(64, L'a')));
    assert(!validReleaseDigest(std::wstring(64, L'a')));
    assert(!validReleaseDigest(L"sha256:" + std::wstring(64, L'A')));
    assert(validVersionTag(L"v0.5.26") && !validVersionTag(L"0.5.26") && !validVersionTag(L"v1.2"));
}
void testTargets() {
    auto root = std::filesystem::current_path() / L"build" /
                (L"admin-targets-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / L"script folder");
    for (const auto* extension : {L".bat", L".cmd", L".ps1", L".vbs", L".js", L".wsf"}) {
        auto script = root / L"script folder" / (std::wstring(L"sample") + extension);
        writeFile(script, "echo sample");
        Target target;
        auto key = L"tile-W~" + script.wstring();
        assert(resolveTarget(key, target));
        assert(target.path == script.wstring() || _wcsicmp(target.path.c_str(), script.c_str()) == 0);
        assert(validResolvedTarget(target));
        FileFingerprint locked;
        HANDLE file = INVALID_HANDLE_VALUE;
        assert(lockTarget(target, locked, file));
        HANDLE writer = CreateFileW(script.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        assert(writer == INVALID_HANDLE_VALUE);
        CloseHandle(file);
        writer = CreateFileW(script.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        assert(writer != INVALID_HANDLE_VALUE);
        CloseHandle(writer);
    }
    auto unsupported = root / L"sample.txt";
    writeFile(unsupported, "not a script");
    Target target;
    assert(!resolveTarget(L"tile-W~" + unsupported.wstring(), target));
    assert(!resolveTarget(L"tile-W~C:\\missing\\app.cmd", target));
    assert(!resolveTarget(L"tile-W~\\\\server\\share\\app.cmd", target));
    assert(!resolveTarget(L"tile-P~Package_family!App", target));
    auto script = root / L"script folder" / L"sample.cmd";
    auto shortcut = root / L"sample.lnk";
    saveShortcut(shortcut, script, L"--flag value", root / L"script folder");
    assert(resolveTarget(L"tile-W~" + shortcut.wstring(), target));
    assert(_wcsicmp(target.path.c_str(), script.c_str()) == 0);
    assert(target.args == L"--flag value");
    assert(validResolvedTarget(target));
    std::wstring application, command;
    assert(buildLaunchCommand(target, application, command));
    assert(_wcsicmp(std::filesystem::path(application).filename().c_str(), L"cmd.exe") == 0);
    assert(command.find(L" /D /S /C \"\"") != std::wstring::npos);

    auto echoBatch = root / L"echo args.cmd";
    writeFile(echoBatch, "@echo off\r\n> \"%~dp0cmd-args.txt\" echo %*\r\n");
    auto batchShortcut = root / L"echo-cmd.lnk";
    saveShortcut(batchShortcut, echoBatch, L"alpha \"beta gamma\"", root);
    assert(resolveTarget(L"tile-W~" + batchShortcut.wstring(), target));
    assert(buildLaunchCommand(target, application, command));
    assert(run(application, command, root));
    assert(readText(root / L"cmd-args.txt") == "alpha \"beta gamma\"");

    auto psScript = root / L"echo args.ps1";
    writeFile(psScript, "param([string]$one,[string]$two)\r\n");
    auto psShortcut = root / L"echo-ps.lnk";
    saveShortcut(psShortcut, psScript, L"alpha \"beta gamma\"", root);
    assert(resolveTarget(L"tile-W~" + psShortcut.wstring(), target));
    assert(buildLaunchCommand(target, application, command));
    assert(_wcsicmp(std::filesystem::path(application).filename().c_str(), L"powershell.exe") == 0);
    assert(application.find(L"WindowsPowerShell") != std::wstring::npos);
    assert(command.find(L"-NoLogo -NoProfile -File \"") != std::wstring::npos);
    assert(command.find(L"-ExecutionPolicy") == std::wstring::npos);
    std::filesystem::remove_all(root);
}
void testPolicy() {
    auto file = std::filesystem::current_path() / L"build" /
                (L"admin-policy-" + std::to_wstring(GetCurrentProcessId()) + L".bin");
    std::filesystem::remove(file);
    PolicyStore store(file);
    assert(store.load());
    UserPolicy policy;
    policy.sid = L"S-1-5-21-1-2-3-1001";
    policy.trayPath = L"C:\\Apps\\WinStartPlus.exe";
    policy.trayHash = std::wstring(64, L'a');
    assert(store.enroll(policy));
    PolicyStore reload(file);
    assert(reload.load() && reload.size() == 1 && reload.find(policy.sid));
    const auto* loaded = reload.find(policy.sid);
    assert(loaded->trayPath == policy.trayPath && loaded->trayHash == policy.trayHash);
    assert(reload.remove(policy.sid) && reload.empty());

    std::vector<uint8_t> legacy;
    put(legacy, uint32_t(0x57535050));
    put(legacy, uint32_t(1));
    put(legacy, uint32_t(1));
    putText(legacy, policy.sid);
    putText(legacy, policy.trayPath);
    putText(legacy, policy.trayHash);
    put(legacy, uint32_t(1));
    const std::wstring fields[] = {L"tile-W~C:\\Apps\\Example.exe",
                                   L"C:\\Apps\\Example.exe",
                                   L"",
                                   L"C:\\Apps",
                                   L"",
                                   std::wstring(64, L'b'),
                                   L""};
    for (const auto& field : fields)
        putText(legacy, field);
    put(legacy, uint32_t(1));
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(legacy.data()), std::streamsize(legacy.size()));
    }
    PolicyStore migrated(file);
    assert(migrated.load() && migrated.size() == 1 && migrated.find(policy.sid));
    assert(migrated.enroll(policy));
    PolicyStore rewritten(file);
    assert(rewritten.load() && rewritten.size() == 1);
    std::filesystem::remove(file);
}
void testAccount() {
    Account account;
    assert(accountFromProcess(GetCurrentProcessId(), account));
    assert(!account.sid.empty() && account.sid == currentSid());
    assert(account.processSession == account.session);
    assert(account.created != 0);
}
void testUpdateBinding() {
    UpdateBinding update;
    const auto pid = GetCurrentProcessId();
    update.pid = pid;
    update.process.reset(OpenProcess(SYNCHRONIZE, FALSE, pid));
    assert(accountFromProcess(pid, update.installer));
    update.installer.elevated = true;
    const std::wstring oldHash(64, L'a'), newHash(64, L'b');
    update.original = {update.installer.sid, update.installer.image, oldHash};
    update.nextHash = newHash;
    auto policy = update.original;
    auto caller = update.installer;
    caller.image = LR"(V:\$Extend\$Deleted\123-1)";
    assert(update.permits(pid, caller, policy, newHash));
    assert(!update.permits(pid + 1, caller, policy, newHash));
    assert(!update.permits(pid, caller, policy, oldHash));
    assert(!update.permits(pid, caller, policy, std::wstring(64, L'c')));
    auto reject = [&](Account other) { assert(!update.permits(pid, other, policy, newHash)); };
    auto other = caller;
    other.elevated = false;
    reject(other);
    other = caller;
    ++other.created;
    reject(other);
    other = caller;
    ++other.logonId.LowPart;
    reject(other);
    other = caller;
    other.processSession = ++other.session;
    reject(other);
    other = caller;
    other.sid += L"-1";
    reject(other);
    policy.trayPath += L".other";
    assert(!update.permits(pid, caller, policy, newHash));
    policy = update.original;
    update.applied = true;
    assert(!update.permits(pid, caller, policy, oldHash));
    policy.trayHash = newHash;
    assert(!update.permits(pid, caller, policy, newHash));
    assert(update.permits(pid, caller, policy, oldHash));
    update.process.reset();
    assert(!update.permits(pid, caller, policy, oldHash));
}
// 使用独立管道，不连接已安装的服务，不操作真实窗口。
void testMoveTransport() {
    auto name = L"\\\\.\\pipe\\WinStartPlus.Test.Move." + std::to_wstring(GetCurrentProcessId());
    assert(connectBrokerPipe(name.c_str(), 1000, false) == INVALID_HANDLE_VALUE);
    assert(connectBrokerPipe(name.c_str(), 10, true) == INVALID_HANDLE_VALUE);
    Request move;
    move.kind = Kind::MoveWindow;
    move.id = 13;
    move.hwnd = 1;
    move.monitor = 2;
    move.peerPid = 3;
    for (int scenario = 0; scenario < 4; ++scenario) {
        std::thread server([&] {
            HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                           PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                           4096, 4096, 0, nullptr);
            assert(pipe != INVALID_HANDLE_VALUE);
            assert(ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED);
            std::vector<uint8_t> bytes;
            assert(readMessage(pipe, bytes));
            auto received = decodeRequest(bytes.data(), bytes.size());
            assert(received.kind == Kind::MoveWindow && received.id == move.id);
            if (scenario != 3) {
                Response response;
                response.id = scenario == 2 ? move.id + 1 : move.id;
                response.status = scenario == 0 ? Status::Ok : Status::Disabled;
                assert(writeMessage(pipe, encodeResponse(response)));
                FlushFileBuffers(pipe);
            }
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
        });
        HANDLE client = connectBrokerPipe(name.c_str(), 1000, true);
        assert(client != INVALID_HANDLE_VALUE);
        auto reply = exchangeBrokerRequest(client, move);
        CloseHandle(client);
        server.join();
        assert(reply.id == move.id);
        assert(reply.status == (scenario == 0 ? Status::Ok
                               : scenario == 1 ? Status::Disabled
                                               : Status::OutcomeUnknown));
    }
}

void testPersistentPipe() {
    auto name = L"\\\\.\\pipe\\WinStartPlus.Test.Persistent." + std::to_wstring(GetCurrentProcessId());
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    assert(stop);
    std::thread server([&] {
        bool retired = serveBrokerPipe(name.c_str(), nullptr, stop, [](HANDLE pipe, DWORD pid) {
            assert(pid == GetCurrentProcessId());
            std::vector<uint8_t> bytes;
            if (!readMessage(pipe, bytes))
                return false;
            auto request = decodeRequest(bytes.data(), bytes.size());
            Response response;
            response.id = request.id;
            response.status = request.kind == Kind::Query ? Status::Active : Status::Ok;
            assert(writeMessage(pipe, encodeResponse(response)));
            FlushFileBuffers(pipe);
            return request.kind == Kind::Disable;
        });
        assert(retired);
    });
    auto connect = [&] {
        HANDLE client = connectBrokerPipe(name.c_str(), 1000, true);
        assert(client != INVALID_HANDLE_VALUE);
        return client;
    };
    // 空连接和截断请求不能污染下一个客户端。
    CloseHandle(connect());
    HANDLE partial = connect();
    uint32_t size = 100;
    assert(writeAll(partial, &size, sizeof(size)));
    CloseHandle(partial);
    for (unsigned i = 0; i <= 200; ++i) {
        HANDLE client = connect();
        Request request;
        request.id = i + 1;
        request.kind = i == 200 ? Kind::Disable : i % 2 ? Kind::MoveWindow : Kind::Query;
        auto reply = exchangeBrokerRequest(client, request);
        CloseHandle(client);
        assert(reply.id == request.id);
        assert(reply.status == (request.kind == Kind::Query ? Status::Active : Status::Ok));
    }
    server.join();
    assert(connectBrokerPipe(name.c_str(), 100, false) == INVALID_HANDLE_VALUE);
    std::thread idle([&] {
        assert(!serveBrokerPipe(name.c_str(), nullptr, stop, [](HANDLE, DWORD) { return false; }));
    });
    CloseHandle(connect());
    SetEvent(stop);
    while (WaitForSingleObject(idle.native_handle(), 50) == WAIT_TIMEOUT)
        CancelSynchronousIo(idle.native_handle());
    idle.join();
    CloseHandle(stop);
}

void testClientWithoutService() {
    auto mode = queryMode();
    assert(mode.status != Status::Ok && mode.status != Status::Active);
    DWORD pid{};
    assert(launchApproved(L"bad", pid) != Status::Ok);
}
} // namespace

int main() {
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    testProtocol();
    testTargets();
    testPolicy();
    testAccount();
    testUpdateBinding();
    testMoveTransport();
    testPersistentPipe();
    testClientWithoutService();
    CoUninitialize();
    std::cout << "Administrator protocol, target binding, policy and fallback tests passed\n";
}
