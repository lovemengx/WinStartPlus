#pragma once
#include "authorization.h"
#include "../identity.h"
#include <sddl.h>
#include <vector>

namespace plusmenu {
// 消息仅作唤醒。通过本机管道取得内核记录的发送进程，不能信任消息中自报的 PID。
class TileRequest {
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    struct Descriptor {
        PSECURITY_DESCRIPTOR value{};
        ~Descriptor() {
            if (value)
                LocalFree(value);
        }
    };
    Handle server{nullptr, CloseHandle};
    static constexpr DWORD capacity = 32768 * sizeof(wchar_t);

    static std::wstring name(DWORD pid) {
        return L"\\\\.\\pipe\\WinStartPlus.Tile." + std::to_wstring(pid);
    }

    static Handle checked(HANDLE handle) {
        return Handle(handle == INVALID_HANDLE_VALUE ? nullptr : handle, CloseHandle);
    }
    static bool currentUserSid(std::wstring& sid) {
        HANDLE token{};
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return false;
        DWORD size{};
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        if (!size) {
            CloseHandle(token);
            return false;
        }
        std::vector<BYTE> buffer(size);
        bool ok = GetTokenInformation(token, TokenUser, buffer.data(), size, &size) != FALSE;
        CloseHandle(token);
        if (!ok)
            return false;
        LPWSTR text{};
        if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &text) || !text)
            return false;
        sid = text;
        LocalFree(text);
        return true;
    }

  public:
    bool listen() {
        Descriptor descriptor;
#ifdef WSP_TEST_PIPE
        // 受限令牌的测试进程还需要 Everyone ACE 才能打开自己创建的管道。
        auto sddl = std::wstring(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;IU)(A;;GA;;;WD)");
#else
        std::wstring sid;
        if (!currentUserSid(sid))
            return false;
        // 当前用户、交互用户和 All Application Packages 只获得管道读写；
        // 真正来源由内核记录的客户端 PID 与开始菜单宿主校验。
        auto sddl = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;" + sid + L")(A;;GRGW;;;IU)(A;;GRGW;;;AC)";
#endif
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
                                                                  &descriptor.value, nullptr))
            return false;
        SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor.value, FALSE};
        server = checked(CreateNamedPipeW(
            name(GetCurrentProcessId()).c_str(), PIPE_ACCESS_INBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 0,
            capacity, 0, &attributes));
        if (!server)
            return false;
        if (!ConnectNamedPipe(server.get(), nullptr)) {
            const DWORD error = GetLastError();
            if (error != ERROR_PIPE_LISTENING && error != ERROR_PIPE_CONNECTED && error != ERROR_NO_DATA) {
                server.reset();
                return false;
            }
        }
        return true;
    }

    static Handle send(DWORD tray, const std::wstring& key) {
        Handle client(nullptr, CloseHandle);
        if (!tray || !Authorization::validTile(key))
            return client;
        client = checked(CreateFileW(name(tray).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                     SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        DWORD pid{}, written{};
        DWORD bytes = DWORD(key.size() * sizeof(wchar_t));
        if (!client || !GetNamedPipeServerProcessId(client.get(), &pid) || pid != tray ||
            !WriteFile(client.get(), key.data(), bytes, &written, nullptr) || written != bytes)
            client.reset();
        return client;
    }

    std::wstring receive(DWORD host) {
        if (!server)
            return {};
        DWORD pid{}, bytes{};
        wchar_t key[capacity / sizeof(wchar_t)]{};
        bool ok = host && GetNamedPipeClientProcessId(server.get(), &pid) && pid == host &&
                  ReadFile(server.get(), key, capacity, &bytes, nullptr);
        DisconnectNamedPipe(server.get());
        ConnectNamedPipe(server.get(), nullptr); // PIPE_NOWAIT，立即重新监听。
        if (!ok || bytes % sizeof(wchar_t))
            return {};
        std::wstring result(key, bytes / sizeof(wchar_t));
        return Authorization::validTile(result) ? result : std::wstring{};
    }
};
} // namespace plusmenu
