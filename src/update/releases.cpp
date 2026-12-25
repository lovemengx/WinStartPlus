#include "releases.h"
#include <windows.h>
#undef GetCurrentTime
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <sstream>

namespace plusmenu::update {
std::optional<Version> parseVersion(std::wstring_view text) {
    if (text.starts_with(L"v"))
        text.remove_prefix(1);
    Version v{};
    for (size_t i = 0; i < v.size(); ++i) {
        if (i && !text.empty() && text.front() == L'.')
            text.remove_prefix(1);
        else if (i)
            return {};
        if (text.empty() || text.front() < L'0' || text.front() > L'9')
            return {};
        while (!text.empty() && text.front() >= L'0' && text.front() <= L'9') {
            v[i] = v[i] * 10 + (text.front() - L'0');
            if (v[i] > 65535)
                return {};
            text.remove_prefix(1);
        }
    }
    if (!text.empty())
        return {};
    return v;
}

bool Release::installable() const {
    return size > 0 && size <= 64 * 1024 * 1024 && digest.size() == 71 && digest.starts_with(L"sha256:") &&
           digest.find_first_not_of(L"0123456789abcdef", 7) == std::wstring::npos;
}

static std::wstring changes(const std::wstring& body) {
    std::wistringstream input(body);
    std::wstring line, result, bullets;
    bool section = false;
    while (std::getline(input, line)) {
        if (line.ends_with(L'\r'))
            line.pop_back();
        if (line.empty())
            continue;
        if (line.front() == L'#') {
            if (section)
                break;
            auto pos = line.find_first_not_of(L"# ");
            if (pos == std::wstring::npos)
                continue;
            line.erase(0, pos);
            if (line.starts_with(L"本次更新") || line == L"更新内容" || line == L"What's Changed") {
                section = true;
                result.clear();
                continue;
            }
            if (line.find(L"下载") != std::wstring::npos || line.find(L"使用与升级") != std::wstring::npos ||
                line.find(L"SHA-256") != std::wstring::npos)
                break;
            continue;
        }
        if (line.starts_with(L"SHA-256") || line.starts_with(L"适用于 Windows"))
            break;
        if (line.starts_with(L"下载下方") || line.front() == L'[')
            continue;
        bool bullet = line.starts_with(L"- ") || line.starts_with(L"* ");
        if (bullet)
            line.replace(0, 2, L"• ");
        result += line + L"\r\n";
        if (bullet)
            bullets += line + L"\r\n";
    }
    if (!section && !bullets.empty())
        return bullets;
    return result.empty() ? L"此版本未提供更新说明。\r\n" : result;
}

// Gitee 的附件没有 digest。只接受项目发布说明中独立的 SHA-256 校验段。
static std::wstring giteeDigest(const std::wstring& body) {
    std::wistringstream lines(body);
    std::wstring line;
    while (std::getline(lines, line)) {
        auto end = line.find_last_not_of(L" \t\r");
        if (end == std::wstring::npos)
            continue;
        line.resize(end + 1);
        if (line != L"## WinStartPlus.exe SHA-256" && line != L"SHA-256")
            continue;
        std::wstring hash;
        if (!(lines >> hash) || hash.size() != 64 ||
            hash.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos)
            return {};
        for (auto& c : hash)
            if (c >= L'A' && c <= L'F')
                c += L'a' - L'A';
        return L"sha256:" + hash;
    }
    return {};
}

size_t parsePage(std::string_view json, Version current, Releases& releases, bool gitee) {
    using namespace winrt::Windows::Data::Json;
    auto page = JsonArray::Parse(winrt::to_hstring(json));
    for (auto const& item : page) {
        auto entry = item.GetObject();
        if (entry.GetNamedBoolean(L"draft", false))
            continue;
        Release r;
        r.tag = entry.GetNamedString(L"tag_name", L"");
        auto v = parseVersion(r.tag);
        if (!v || *v <= current)
            continue;
        r.name = entry.GetNamedString(L"name", L"");
        if (r.name.empty())
            r.name = L"WinStartPlus " + r.tag;
        std::wstring body(entry.GetNamedString(L"body", L""));
        r.notes = changes(body);
        for (auto const& file : entry.GetNamedArray(L"assets", JsonArray())) {
            auto asset = file.GetObject();
            if (asset.GetNamedString(L"name", L"") != L"WinStartPlus.exe")
                continue;
            if (gitee) {
                r.digest = giteeDigest(body);
                break;
            }
            if (asset.GetNamedString(L"state", L"") != L"uploaded")
                continue;
            auto size = asset.GetNamedNumber(L"size", 0);
            if (size > 0 && size <= 64 * 1024 * 1024)
                r.size = size_t(size);
            r.digest = asset.GetNamedString(L"digest", L"");
            break;
        }
        releases.try_emplace(*v, std::move(r));
    }
    return page.Size();
}
} // namespace plusmenu::update
