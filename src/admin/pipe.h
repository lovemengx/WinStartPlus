#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>

namespace plusmenu::admin {
inline constexpr DWORD maxMessage = 2 * 1024 * 1024;
bool writeAll(HANDLE pipe, const void* data, DWORD size);
bool readAll(HANDLE pipe, void* data, DWORD size);
bool writeMessage(HANDLE pipe, const std::vector<uint8_t>& bytes);
bool readMessage(HANDLE pipe, std::vector<uint8_t>& bytes);
} // namespace plusmenu::admin
