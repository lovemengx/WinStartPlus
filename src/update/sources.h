#pragma once
#include "releases.h"

namespace plusmenu::update::sources {
// 空前缀表示直连。代理只拼接固定的 GitHub 地址，不使用响应中提供的下载链接。
struct Source {
    std::wstring_view host;
    bool proxy() const {
        return !host.empty() && !gitee();
    }
    bool gitee() const {
        return host == L"gitee.com";
    }
    std::wstring api() const;
    std::wstring asset(const std::wstring& tag) const;
    bool allows(std::wstring_view domain, bool package) const;
};
inline constexpr Source github{L""}, gitee{L"gitee.com"};
inline constexpr Source order[]{
    github, {L"gh-proxy.com"}, {L"gh-proxy.org"}, {L"v4.gh-proxy.org"}, {L"cdn.gh-proxy.org"}, gitee};
enum class Kind {
    Metadata,
    Size,
    Package
};
struct Response {
    std::string bytes;
    size_t length = 0;
};
using Fetch = std::function<Response(Source, Kind, const std::wstring&, size_t)>;
using CheckFetch = std::function<Response(Source, Kind, const std::wstring&, size_t, std::stop_token)>;
// 检测会并发复制调用 fetch，慢请求可能在返回后结束，捕获的数据须自持有。
Releases checkFrom(Version current, const CheckFetch& fetch, std::stop_token cancel = {});
std::string downloadFrom(const Release& release, const Fetch& fetch);
} // namespace plusmenu::update::sources
