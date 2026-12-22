#pragma once
#include "xaml.h"
namespace plusmenu::ui {
struct PinSnapshot {
    std::vector<Key> keys;
    std::vector<FE> realized;
    std::map<Key, Inspectable> liveFolders;
    // 优先复用仍然存活的文件夹模型，再匹配保存的文件夹序号。
    bool collect(const GridView& list, const std::map<Key, Inspectable>& folderModels,
                 const std::vector<Key>& folderOrder) {
        size_t ordinal = 0;
        for (unsigned i = 0; i < list.Items().Size(); ++i) {
            auto item = list.ContainerFromIndex(i).try_as<FE>();
            if (!item)
                return false;
            realized.push_back(item);
            Key key(AutomationProperties::GetAutomationId(item));
            if (key.empty()) {
                auto model = list.Items().GetAt(i);
                if (get_class_name(model) != L"StartMenu.PinnedListFolderViewModel")
                    return false;
                for (auto& [id, previous] : folderModels)
                    if (previous == model)
                        key = id;
                if (key.empty() && ordinal < folderOrder.size()) {
                    auto& prior = folderOrder[ordinal];
                    bool stillPresent = false;
                    unsigned index{};
                    if (folderModels.contains(prior))
                        stillPresent = list.Items().IndexOf(folderModels.at(prior), index);
                    if (!stillPresent && !liveFolders.contains(prior))
                        key = prior;
                }
                for (int n = 1; key.empty(); ++n) {
                    auto id = L"folder@" + std::to_wstring(n);
                    if (!liveFolders.contains(id) &&
                        std::find(folderOrder.begin(), folderOrder.end(), id) == folderOrder.end())
                        key = id;
                }
                ++ordinal;
                liveFolders[key] = model;
            }
            if (key.empty())
                return false;
            if (std::find(keys.begin(), keys.end(), key) != keys.end())
                key += L"#" + std::to_wstring(i);
            keys.push_back(key);
        }
        return true;
    }
};
} // namespace plusmenu::ui
