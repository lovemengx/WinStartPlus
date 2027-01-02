#pragma once
#include "../core/app-category.h"
#include <shlobj.h>
#include <string>
#include <set>
#include <vector>

namespace plusmenu::catalog {
// 仅由托盘侧的目录枚举线程持有，一次扫描使用同一份快照。
class AppClassifier {
    struct Less {
        bool operator()(const std::wstring& a, const std::wstring& b) const {
            return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
        }
    };
    using Keys = std::set<std::wstring, Less>;
    Keys packages, external, profileProducts;
    std::wstring localData, roamingData;
    std::vector<std::wstring> installed;
    std::wstring programs, defaults, common, programFiles, programFiles32;
    PROPERTYKEY shortcut{};
    bool desktop(IShellItem2* item) const;

  public:
    AppClassifier() noexcept;
    bool builtIn(IShellItem2* item, const std::wstring& id) const noexcept;
};
} // namespace plusmenu::catalog
