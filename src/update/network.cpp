#include "sources.h"
#include <windows.h>
#include <roapi.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <memory>
#include <stdexcept>
#include "../identity.h"

namespace plusmenu::update {
namespace {
using namespace sources;
using Http = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("Update request failed");
}
Response get(Source source, Kind kind, std::wstring url, size_t limit, const Progress& progress = {},
             std::stop_token stop = {}) {
    require(!stop.stop_requested());
    const bool package = kind == Kind::Package;
    const bool head = kind == Kind::Size;
    Http session(WinHttpOpen(L"WinStartPlus/" WSP_WIDE(WSP_VERSION_TEXT), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                             nullptr, nullptr, 0),
                 WinHttpCloseHandle);
    require(session && WinHttpSetTimeouts(session.get(), 3000, 4000, 5000, package ? 15000 : 6000));
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    require(WinHttpSetOption(session.get(), WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) != 0);
    auto start = GetTickCount64();
    for (int hop = 0; hop < 4; ++hop) {
        require(!stop.stop_requested() && url.starts_with(L"https://"));
        auto slash = url.find(L'/', 8);
        require(slash != std::wstring::npos);
        auto host = url.substr(8, slash - 8);
        require(source.allows(host, package || head));
        Http connection(WinHttpConnect(session.get(), host.c_str(), 443, 0), WinHttpCloseHandle);
        require(bool(connection));
        Http request(WinHttpOpenRequest(connection.get(), head ? L"HEAD" : L"GET", url.c_str() + slash,
                                        nullptr, nullptr, nullptr,
                                        WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE |
                                            (package ? 0 : WINHTTP_FLAG_REFRESH)),
                     WinHttpCloseHandle);
        require(request && !stop.stop_requested() &&
                WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) && !stop.stop_requested() &&
                WinHttpReceiveResponse(request.get(), nullptr) && !stop.stop_requested());
        DWORD status = 0, len = sizeof(status);
        require(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    nullptr, &status, &len, nullptr) != 0);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            wchar_t location[8192]{};
            len = sizeof(location);
            require(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_LOCATION, nullptr, location, &len,
                                        nullptr) != 0);
            url = location;
            continue;
        }
        require(status == 200);
        if (head) {
            DWORD length{};
            len = sizeof(length);
            require(WinHttpQueryHeaders(request.get(),
                                        WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                                        &length, &len, nullptr) != 0);
            require(length && length <= 64 * 1024 * 1024);
            return {{}, length};
        }
        std::string bytes;
        int prior = -1;
        for (;;) {
            char block[32768];
            DWORD n{};
            require(!stop.stop_requested() && GetTickCount64() - start < (package ? 180000u : 15000u) &&
                    WinHttpReadData(request.get(), block, sizeof(block), &n));
            if (!n)
                return {std::move(bytes)};
            require(bytes.size() + n <= limit);
            bytes.append(block, n);
            if (progress) {
                int percent = int(bytes.size() * 100 / limit);
                if (prior != percent)
                    progress(footerUpdate::downloading + percent);
                prior = percent;
            }
        }
    }
    throw std::runtime_error("Redirect limit");
}
} // namespace

Releases check(Version current, std::stop_token cancel) {
    return sources::checkFrom(
        current,
        [](auto source, auto kind, const auto& url, size_t limit, std::stop_token stop) {
            return get(source, kind, url, limit, {}, stop);
        },
        cancel);
}

std::wstring sha256(std::string_view data) {
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("SHA-256");
    UCHAR digest[32];
    auto rc = BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                         ULONG(data.size()), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (rc < 0)
        throw std::runtime_error("SHA-256");
    std::wstring result = L"sha256:";
    for (auto b : digest) {
        constexpr wchar_t hex[] = L"0123456789abcdef";
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}

std::string download(const Release& r, const Progress& progress) {
    // 下载线程（包括管理员辅助进程）也可能需要解析官方标签的 JSON。
    struct Apartment {
        HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
        ~Apartment() {
            if (SUCCEEDED(hr))
                RoUninitialize();
        }
    } apartment;
    return sources::downloadFrom(r, [&](auto source, auto kind, const auto& url, size_t limit) {
        if (kind != sources::Kind::Package)
            return get(source, kind, url, limit);
        if (progress)
            progress(footerUpdate::downloading);
        auto result = get(source, kind, url, limit, progress);
        if (progress)
            progress(footerUpdate::checking);
        return result;
    });
}
} // namespace plusmenu::update
