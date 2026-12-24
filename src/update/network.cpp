#include "releases.h"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <memory>
#include <stdexcept>
#include "../identity.h"

namespace plusmenu::update {
namespace {
using Http = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("GitHub request failed");
}
std::string get(std::wstring url, size_t limit, const Progress& progress = {}) {
    Http session(WinHttpOpen(L"WinStartPlus/" WSP_WIDE(WSP_VERSION_TEXT), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                             nullptr, nullptr, 0),
                 WinHttpCloseHandle);
    require(session && WinHttpSetTimeouts(session.get(), 5000, 8000, 10000, 15000));
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    require(WinHttpSetOption(session.get(), WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) != 0);
    auto start = GetTickCount64();
    for (int hop = 0; hop < 4; ++hop) {
        require(url.starts_with(L"https://"));
        auto slash = url.find(L'/', 8);
        require(slash != std::wstring::npos);
        auto host = url.substr(8, slash - 8);
        require(progress ? (host == L"github.com" || host == L"release-assets.githubusercontent.com" ||
                            host == L"objects.githubusercontent.com")
                         : host == L"api.github.com");
        Http connection(WinHttpConnect(session.get(), host.c_str(), 443, 0), WinHttpCloseHandle);
        require(bool(connection));
        Http request(WinHttpOpenRequest(connection.get(), L"GET", url.c_str() + slash, nullptr, nullptr,
                                        nullptr,
                                        WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE |
                                            (progress ? 0 : WINHTTP_FLAG_REFRESH)),
                     WinHttpCloseHandle);
        require(request && WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) &&
                WinHttpReceiveResponse(request.get(), nullptr));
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
        std::string bytes;
        int prior = -1;
        for (;;) {
            char block[32768];
            DWORD n{};
            require(GetTickCount64() - start < 180000 &&
                    WinHttpReadData(request.get(), block, sizeof(block), &n));
            if (!n)
                return bytes;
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

Releases check(Version current) {
    Releases versions;
    for (int page = 1; page <= 20; ++page) {
        auto bytes = get(L"https://api.github.com/repos/lovemengx/WinStartPlus/releases?per_page=100&page=" +
                             std::to_wstring(page),
                         8 * 1024 * 1024);
        if (parsePage(bytes, current, versions) < 100)
            return versions;
    }
    throw std::runtime_error("Incomplete release list");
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
    require(r.installable() && parseVersion(r.tag).has_value());
    auto data =
        get(L"https://github.com/lovemengx/WinStartPlus/releases/download/" + r.tag + L"/WinStartPlus.exe",
            r.size, progress);
    progress(footerUpdate::checking);
    if (data.size() != r.size || sha256(data) != r.digest)
        throw std::runtime_error("SHA-256");
    return data;
}
} // namespace plusmenu::update
