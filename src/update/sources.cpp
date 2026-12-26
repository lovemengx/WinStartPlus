#include "sources.h"
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <winrt/base.h>

namespace plusmenu::update::sources {
namespace {
constexpr size_t maxPage = 8 * 1024 * 1024;
std::wstring prefix(Source source) {
    return source.proxy() ? L"https://" + std::wstring(source.host) + L"/" : L"";
}

// 每次切换来源都从第一页重新读取，避免混合不同时间的发布列表。
Releases read(Source source, Version current, const CheckFetch& fetch, std::stop_token stop) {
    Releases all;
    for (int page = 1; page <= 20; ++page) {
        if (stop.stop_requested())
            break;
        auto url = source.api() + L"?per_page=100&page=" + std::to_wstring(page);
        auto response = fetch(source, Kind::Metadata, url, maxPage, stop);
        if (stop.stop_requested())
            break;
        if (parsePage(response.bytes, {}, all, source.gitee()) >= 100)
            continue;
        if (all.empty())
            throw std::runtime_error("No valid releases");
        all.erase(all.lower_bound(current), all.end());
        if (!source.host.empty())
            for (auto& item : all)
                item.second.source = source.host;
        if (!all.empty()) {
            auto& latest = all.begin()->second;
            if (source.gitee() && !latest.digest.empty() && !stop.stop_requested()) {
                // Gitee 列表不含附件大小。即使 CDN 暂时不可用也保留版本提醒，禁止未校验安装。
                try {
                    latest.size = fetch(source, Kind::Size, source.asset(latest.tag), 0, stop).length;
                } catch (...) {
                    latest.size = 0;
                }
            }
            if (source.proxy() && !latest.installable())
                throw std::runtime_error("Incomplete proxy response");
        }
        return all;
    }
    throw std::runtime_error("Incomplete release list");
}

// 公共代理不能同时决定可执行文件及其校验值。独立核实指定标签，不更换用户确认的版本。
bool confirmed(const Release& r, const Fetch& fetch) {
    for (Source origin : {github, gitee}) {
        try {
            auto response = fetch(origin, Kind::Metadata, origin.api() + L"/tags/" + r.tag, maxPage);
            Releases one;
            parsePage("[" + response.bytes + "]", {}, one, origin.gitee());
            if (one.size() != 1 || one.begin()->second.tag != r.tag)
                continue;
            const auto& asset = one.begin()->second;
            if (!asset.digest.empty())
                return asset.digest == r.digest && (origin.gitee() || asset.size == r.size);
        } catch (...) {
        }
    }
    return false;
}
} // namespace

std::wstring Source::api() const {
    if (gitee())
        return L"https://gitee.com/api/v5/repos/lovemengx/WinStartPlus/releases";
    return prefix(*this) + L"https://api.github.com/repos/lovemengx/WinStartPlus/releases";
}
std::wstring Source::asset(const std::wstring& tag) const {
    if (!parseVersion(tag))
        throw std::runtime_error("Invalid release tag");
    return prefix(*this) + (gitee() ? L"https://gitee.com/" : L"https://github.com/") +
           L"lovemengx/WinStartPlus/releases/download/" + tag + L"/WinStartPlus.exe";
}
bool Source::allows(std::wstring_view domain, bool package) const {
    if (gitee())
        return domain == host || (package && domain == L"foruda.gitee.com");
    if (proxy())
        return domain == host;
    return package ? (domain == L"github.com" || domain == L"release-assets.githubusercontent.com" ||
                      domain == L"objects.githubusercontent.com")
                   : domain == L"api.github.com";
}

Releases checkFrom(Version current, const CheckFetch& fetch, std::stop_token cancel) {
    struct Race {
        std::mutex mutex;
        std::condition_variable_any changed;
        size_t pending = std::size(order);
        std::optional<Releases> best;
        std::stop_source stop;

        static auto priority(const Releases& releases) {
            if (releases.empty())
                return std::pair{Version{}, false};
            const auto& [version, release] = *releases.begin();
            return std::pair{version, release.installable()};
        }

        void finish(std::optional<Releases> result) {
            std::lock_guard lock(mutex);
            if (stop.stop_requested())
                return;
            --pending;
            // 同版本保留先到的完整结果。不同版本不混合说明，避免缓存落后的线路抢先报旧版。
            if (result && (!best || priority(*result) > priority(*best)))
                best = std::move(result);
            changed.notify_one();
        }
    };
    auto race = std::make_shared<Race>();
    std::stop_callback cancelled(cancel, [race] { race->stop.request_stop(); });
    for (Source source : order) {
        if (cancel.stop_requested())
            break;
        try {
            std::thread([race, current, source, fetch] {
                try {
                    winrt::init_apartment();
                    struct Apartment {
                        ~Apartment() {
                            winrt::uninit_apartment();
                        }
                    } apartment;
                    race->finish(read(source, current, fetch, race->stop.get_token()));
                } catch (...) {
                    race->finish(std::nullopt);
                }
            }).detach();
        } catch (...) {
            race->finish(std::nullopt);
        }
    }
    std::unique_lock lock(race->mutex);
    race->changed.wait(lock, cancel, [&] { return race->best || !race->pending; });
    if (!race->best)
        throw std::runtime_error("No release source");
    race->changed.wait_for(lock, cancel, std::chrono::milliseconds(300), [&] { return !race->pending; });
    if (cancel.stop_requested())
        throw std::runtime_error("Cancelled");
    auto result = std::move(*race->best);
    race->best.reset();
    lock.unlock();
    race->stop.request_stop();
    return result;
}

std::string downloadFrom(const Release& r, const Fetch& fetch) {
    if (!r.installable() || !parseVersion(r.tag))
        throw std::runtime_error("Invalid release");
    bool skipProxies = false;
    for (Source source : order) {
        if (source.proxy() && skipProxies)
            continue;
        try {
            auto response = fetch(source, Kind::Package, source.asset(r.tag), r.size);
            if (response.bytes.size() != r.size || sha256(response.bytes) != r.digest)
                continue;
            if (source.proxy() && !confirmed(r, fetch)) {
                skipProxies = true;
                continue;
            }
            return std::move(response.bytes);
        } catch (...) {
            if (source.gitee())
                throw;
        }
    }
    throw std::runtime_error("Package verification failed");
}
} // namespace plusmenu::update::sources
