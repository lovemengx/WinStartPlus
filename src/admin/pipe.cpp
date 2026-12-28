#include "pipe.h"
#include <algorithm>
#include <memory>

namespace plusmenu::admin {
// 复用服务端实例，不复用客户端身份。每个连接只处理一帧，返回 true 表示撤销最后一份授权。
bool serveBrokerPipe(const wchar_t* name, SECURITY_ATTRIBUTES* attributes, HANDLE stop, ServeClient serve) {
    std::unique_ptr<void, decltype(&CloseHandle)> pipe(nullptr, CloseHandle);
    while (WaitForSingleObject(stop, 0) == WAIT_TIMEOUT) {
        if (!pipe) {
            HANDLE raw =
                CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                 1, maxMessage + 4, maxMessage + 4, 0, attributes);
            if (raw == INVALID_HANDLE_VALUE) {
                WaitForSingleObject(stop, 50);
                continue;
            }
            pipe.reset(raw);
        }
        const DWORD error = ConnectNamedPipe(pipe.get(), nullptr) ? ERROR_SUCCESS : GetLastError();
        if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT)
            break;
        if (error != ERROR_SUCCESS && error != ERROR_PIPE_CONNECTED && error != ERROR_NO_DATA) {
            pipe.reset();
            WaitForSingleObject(stop, 20);
            continue;
        }
        DWORD clientPid{};
        // 客户端可能在 ConnectNamedPipe 前就已断开，或在读取时中断。仍必须断开旧连接。
        bool retire = error != ERROR_NO_DATA && GetNamedPipeClientProcessId(pipe.get(), &clientPid) &&
                      clientPid && serve(pipe.get(), clientPid);
        if (!DisconnectNamedPipe(pipe.get()))
            pipe.reset();
        if (retire)
            return true;
    }
    return false;
}

HANDLE connectBrokerPipe(const wchar_t* name, DWORD timeoutMs, bool retryRecreation) {
    const auto deadline = GetTickCount64() + timeoutMs;
    for (unsigned attempt = 0;; ++attempt) {
        const auto now = GetTickCount64();
        if (attempt && now >= deadline)
            return INVALID_HANDLE_VALUE;
        if (WaitNamedPipeW(name, now < deadline ? DWORD(deadline - now) : 0)) {
            HANDLE pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                      SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
            if (pipe != INVALID_HANDLE_VALUE)
                return pipe;
        }
        // 没有管道实例时 WaitNamedPipe 会立即失败。只在连接阶段重试，最多额外等约 100 ms。
        const auto error = GetLastError();
        if (attempt >= 5 || (error != ERROR_PIPE_BUSY && !(retryRecreation && error == ERROR_FILE_NOT_FOUND)))
            return INVALID_HANDLE_VALUE;
        const auto failedAt = GetTickCount64();
        if (failedAt >= deadline)
            return INVALID_HANDLE_VALUE;
        Sleep(DWORD(std::min<ULONGLONG>(20, deadline - failedAt)));
    }
}

Response exchangeBrokerRequest(HANDLE pipe, const Request& request) {
    // 从开始写入起，无法确定代理是否已经移动窗口，禁止再交给 runas 重做。
    const bool moving = request.kind == Kind::MoveWindow;
    Response failure;
    failure.id = request.id;
    failure.status = moving ? Status::OutcomeUnknown : Status::Unavailable;
    if (!writeMessage(pipe, encodeRequest(request)))
        return failure;
    std::vector<uint8_t> bytes;
    if (!readMessage(pipe, bytes))
        return failure;
    try {
        auto response = decodeResponse(bytes.data(), bytes.size());
        if (moving && response.id != request.id)
            return failure;
        return response;
    } catch (...) {
        return failure;
    }
}

bool writeAll(HANDLE pipe, const void* data, DWORD size) {
    auto p = static_cast<const uint8_t*>(data);
    while (size) {
        DWORD wrote{};
        if (!WriteFile(pipe, p, size, &wrote, nullptr) || !wrote)
            return false;
        p += wrote;
        size -= wrote;
    }
    return true;
}
bool readAll(HANDLE pipe, void* data, DWORD size) {
    auto p = static_cast<uint8_t*>(data);
    while (size) {
        DWORD got{};
        if (!ReadFile(pipe, p, size, &got, nullptr) || !got)
            return false;
        p += got;
        size -= got;
    }
    return true;
}
bool writeMessage(HANDLE pipe, const std::vector<uint8_t>& bytes) {
    if (bytes.empty() || bytes.size() > maxMessage)
        return false;
    uint32_t size = uint32_t(bytes.size());
    return writeAll(pipe, &size, sizeof(size)) && writeAll(pipe, bytes.data(), size);
}
bool readMessage(HANDLE pipe, std::vector<uint8_t>& bytes) {
    uint32_t size{};
    if (!readAll(pipe, &size, sizeof(size)) || !size || size > maxMessage)
        return false;
    bytes.resize(size);
    return readAll(pipe, bytes.data(), size);
}
} // namespace plusmenu::admin
