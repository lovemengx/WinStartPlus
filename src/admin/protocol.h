#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace plusmenu::admin {
inline constexpr wchar_t serviceName[] = L"WinStartPlusAdminBroker";
inline constexpr wchar_t pipeName[] = L"\\\\.\\pipe\\WinStartPlus.Admin.v1";
inline constexpr uint32_t protocolVersion = 1;
inline constexpr uint32_t requestMagic = 0x57535041;
inline constexpr uint32_t responseMagic = 0x57535052;
inline constexpr size_t maxText = 32768;
enum class Kind : uint32_t {
    Query = 1,
    Enroll = 2,
    Disable = 3,
    LaunchTile = 4,
    MoveWindow = 5,
    InstallUpdate = 6,
    Rebind = 7,
    PrepareRebind = 8
};
enum class Status : uint32_t {
    Ok = 0,
    Active = 1,
    Disabled = 2,
    NotAuthorized = 3,
    OutcomeUnknown = 4,
    Cancelled = 5,
    InvalidRequest = 6,
    AccessDenied = 7,
    Unavailable = 8,
    ExecutionFailed = 9
};
struct Enrollment {
    std::wstring sid, trayPath, trayHash;
};
struct Request {
    Kind kind{};
    uint64_t id{};
    std::wstring key;
    uint64_t hwnd{};
    uint64_t monitor{};
    uint32_t peerPid{};
    std::wstring tag, digest;
    uint64_t size{};
    Enrollment enrollment;
};
struct Response {
    Status status{Status::Unavailable};
    uint64_t id{};
    uint32_t pid{};
    uint32_t detail{};
};

inline bool validFileHash(std::wstring_view hash) {
    if (hash.size() != 64)
        return false;
    for (wchar_t c : hash)
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F')))
            return false;
    return true;
}
// Release::digest carries the "sha256:" prefix; Rebind carries a raw file hash.
inline bool validReleaseDigest(std::wstring_view digest) {
    if (!digest.starts_with(L"sha256:") || digest.size() != 71)
        return false;
    for (wchar_t c : digest.substr(7))
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f')))
            return false;
    return true;
}
inline bool validVersionTag(const std::wstring& tag) {
    if (tag.size() < 6 || tag.size() > 32 || tag.front() != L'v')
        return false;
    int dots = 0, digits = 0;
    for (size_t i = 1; i < tag.size(); ++i) {
        if (tag[i] == L'.') {
            if (!digits)
                return false;
            ++dots;
            digits = 0;
        } else if (tag[i] >= L'0' && tag[i] <= L'9')
            ++digits;
        else
            return false;
    }
    return dots == 2 && digits > 0;
}

class Encoder {
    std::vector<uint8_t> out;
    template <class T> void pod(T value) {
        auto p = reinterpret_cast<const uint8_t*>(&value);
        out.insert(out.end(), p, p + sizeof(value));
    }
    void text(const std::wstring& value) {
        if (value.size() > maxText)
            throw std::length_error("admin text");
        pod(uint32_t(value.size()));
        if (!value.empty()) {
            auto p = reinterpret_cast<const uint8_t*>(value.data());
            out.insert(out.end(), p, p + value.size() * sizeof(wchar_t));
        }
    }

  public:
    explicit Encoder(Kind kind, uint64_t id) {
        pod(requestMagic);
        pod(protocolVersion);
        pod(uint32_t(kind));
        pod(id);
    }
    Encoder& scalar(uint64_t value) {
        pod(value);
        return *this;
    }
    Encoder& number(uint32_t value) {
        pod(value);
        return *this;
    }
    Encoder& string(const std::wstring& value) {
        text(value);
        return *this;
    }
    Encoder& enrollment(const Enrollment& e) {
        text(e.sid);
        text(e.trayPath);
        text(e.trayHash);
        return *this;
    }
    std::vector<uint8_t> take() {
        return std::move(out);
    }
};

class Decoder {
    const uint8_t* begin;
    const uint8_t* end;
    uint32_t magic{}, version{}, rawKind{};
    uint64_t id{};
    template <class T> T pod() {
        if (size_t(end - begin) < sizeof(T))
            throw std::runtime_error("admin short");
        T value{};
        memcpy(&value, begin, sizeof(T));
        begin += sizeof(T);
        return value;
    }
    std::wstring text() {
        auto n = pod<uint32_t>();
        if (n > maxText || size_t(end - begin) < size_t(n) * sizeof(wchar_t))
            throw std::runtime_error("admin text");
        std::wstring value(reinterpret_cast<const wchar_t*>(begin), n);
        begin += size_t(n) * sizeof(wchar_t);
        if (value.find(L'\0') != value.npos)
            throw std::runtime_error("admin nul");
        return value;
    }
    Enrollment enrollment() {
        Enrollment e;
        e.sid = text();
        e.trayPath = text();
        e.trayHash = text();
        return e;
    }

  public:
    Decoder(const uint8_t* data, size_t size) : begin(data), end(data + size) {
        magic = pod<uint32_t>();
        version = pod<uint32_t>();
        rawKind = pod<uint32_t>();
        id = pod<uint64_t>();
        if (magic != requestMagic || version != protocolVersion)
            throw std::runtime_error("admin header");
    }
    Kind requestKind() const {
        if (rawKind < uint32_t(Kind::Query) || rawKind > uint32_t(Kind::PrepareRebind))
            throw std::runtime_error("admin kind");
        return Kind(rawKind);
    }
    uint64_t requestId() const {
        return id;
    }
    uint64_t scalar() {
        return pod<uint64_t>();
    }
    uint32_t number() {
        return pod<uint32_t>();
    }
    std::wstring string() {
        return text();
    }
    Enrollment enroll() {
        return enrollment();
    }
    bool empty() const {
        return begin == end;
    }
};

inline std::vector<uint8_t> encodeRequest(const Request& r) {
    Encoder e(r.kind, r.id);
    switch (r.kind) {
    case Kind::Query:
    case Kind::Disable:
        break;
    case Kind::Enroll:
        e.enrollment(r.enrollment);
        break;
    case Kind::LaunchTile:
        e.string(r.key);
        break;
    case Kind::MoveWindow:
        e.scalar(r.hwnd).scalar(r.monitor).number(r.peerPid);
        break;
    case Kind::InstallUpdate:
        e.string(r.key).number(r.peerPid).string(r.tag).string(r.digest).scalar(r.size);
        break;
    case Kind::PrepareRebind:
        e.number(r.peerPid).string(r.digest);
        break;
    case Kind::Rebind:
        e.string(r.digest);
        break;
    }
    return e.take();
}
inline Request decodeRequest(const uint8_t* data, size_t size) {
    Decoder d(data, size);
    Request r;
    r.kind = d.requestKind();
    r.id = d.requestId();
    switch (r.kind) {
    case Kind::Query:
    case Kind::Disable:
        break;
    case Kind::Enroll:
        r.enrollment = d.enroll();
        break;
    case Kind::LaunchTile:
        r.key = d.string();
        break;
    case Kind::MoveWindow:
        r.hwnd = d.scalar();
        r.monitor = d.scalar();
        r.peerPid = d.number();
        break;
    case Kind::InstallUpdate:
        r.key = d.string();
        r.peerPid = d.number();
        r.tag = d.string();
        r.digest = d.string();
        r.size = d.scalar();
        break;
    case Kind::PrepareRebind:
        r.peerPid = d.number();
        r.digest = d.string();
        break;
    case Kind::Rebind:
        r.digest = d.string();
        break;
    }
    if (!d.empty())
        throw std::runtime_error("admin trailing");
    return r;
}
inline std::vector<uint8_t> encodeResponse(const Response& r) {
    std::vector<uint8_t> out(sizeof(uint32_t) * 5 + sizeof(uint64_t));
    uint32_t magic = responseMagic, version = protocolVersion;
    size_t at = 0;
    auto put = [&](auto v) {
        memcpy(out.data() + at, &v, sizeof(v));
        at += sizeof(v);
    };
    put(magic);
    put(version);
    put(r.id);
    put(uint32_t(r.status));
    put(r.pid);
    put(r.detail);
    return out;
}
inline Response decodeResponse(const uint8_t* data, size_t size) {
    if (size != sizeof(uint32_t) * 5 + sizeof(uint64_t))
        throw std::runtime_error("admin response");
    Response r;
    uint32_t magic{}, ver{};
    size_t at = 0;
    auto get = [&](auto& v) {
        memcpy(&v, data + at, sizeof(v));
        at += sizeof(v);
    };
    get(magic);
    get(ver);
    get(r.id);
    uint32_t st{};
    get(st);
    get(r.pid);
    get(r.detail);
    if (magic != responseMagic || ver != protocolVersion)
        throw std::runtime_error("admin response header");
    r.status = Status(st);
    return r;
}
} // namespace plusmenu::admin
