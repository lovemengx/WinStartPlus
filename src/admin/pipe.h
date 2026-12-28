#pragma once
#include "protocol.h"
#include <windows.h>
#include <cstdint>
#include <vector>

namespace plusmenu::admin {
inline constexpr DWORD maxMessage = 2 * 1024 * 1024;
using ServeClient = bool (*)(HANDLE pipe, DWORD clientPid);
bool serveBrokerPipe(const wchar_t* name, SECURITY_ATTRIBUTES* attributes, HANDLE stop, ServeClient serve);
HANDLE connectBrokerPipe(const wchar_t* name, DWORD timeoutMs, bool retryRecreation);
Response exchangeBrokerRequest(HANDLE pipe, const Request& request);
bool writeAll(HANDLE pipe, const void* data, DWORD size);
bool readAll(HANDLE pipe, void* data, DWORD size);
bool writeMessage(HANDLE pipe, const std::vector<uint8_t>& bytes);
bool readMessage(HANDLE pipe, std::vector<uint8_t>& bytes);
} // namespace plusmenu::admin
