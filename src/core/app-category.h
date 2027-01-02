#pragma once
#include <windows.h>
#include <string_view>
#include <initializer_list>

namespace plusmenu::category {
using Text = std::wstring_view;
inline bool equal(Text a, Text b) {
    return a.size() == b.size() && (a.empty() || CompareStringOrdinal(a.data(), int(a.size()), b.data(),
                                                                      int(b.size()), TRUE) == CSTR_EQUAL);
}
inline bool oneOf(Text value, std::initializer_list<Text> values) {
    for (auto item : values)
        if (equal(value, item))
            return true;
    return false;
}
inline bool strip(Text& value, Text prefix) {
    if (!equal(value.substr(0, prefix.size()), prefix))
        return false;
    value.remove_prefix(prefix.size());
    return true;
}

// 只接受独立于显示名称的系统证据。升级时的部署记录可能包含迁移软件。
struct PackageEvidence {
    bool system, provisioned, deployed, machine, store;
    bool builtIn() const {
        return system || provisioned || (deployed && (machine || store));
    }
};
inline bool templateMatch(bool sameTarget, bool sameArguments, bool protectedTemplate, bool protectedTarget) {
    return sameTarget && sameArguments && (protectedTemplate || protectedTarget);
}
inline bool under(Text path, Text root) {
    return !root.empty() && path.size() > root.size() && path[root.size()] == L'\\' &&
           equal(path.substr(0, root.size()), root) && path.find(L"\\..\\") == Text::npos;
}
// 默认登录项是系统随附证据，单独的目录、签名或安装时间都不足以判定。
inline bool profileCandidate(Text path, Text args, Text localData, Text roamingData) {
    return args.empty() && path.size() > 4 && equal(path.substr(path.size() - 4), L".exe") &&
           (under(path, localData) || under(path, roamingData));
}
} // namespace plusmenu::category
