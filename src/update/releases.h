#pragma once
#include <array>
#include <stop_token>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <optional>

namespace plusmenu::update {
using Version = std::array<unsigned, 3>;
struct Release {
    std::wstring name, notes, tag, digest;
    size_t size = 0;
    std::wstring source = L"github.com";
    bool installable() const;
};
using Releases = std::map<Version, Release, std::greater<>>;
std::optional<Version> parseVersion(std::wstring_view text);
size_t parsePage(std::string_view json, Version current, Releases& releases, bool gitee = false);
Releases check(Version current, std::stop_token stop = {});
using Progress = std::function<void(int)>;
std::string download(const Release& release, const Progress& progress);
std::wstring sha256(std::string_view data);
} // namespace plusmenu::update
