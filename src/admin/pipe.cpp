#include "pipe.h"
#include <algorithm>

namespace plusmenu::admin {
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
