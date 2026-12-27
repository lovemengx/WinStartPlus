#pragma once
#include "protocol.h"
#include <filesystem>
#include <string>
#include <vector>

namespace plusmenu::admin {
std::wstring protectedDirectory();
std::wstring serviceExecutable();
std::filesystem::path policyFile();
bool ensureProtectedDirectory(const std::wstring& path);

struct UserPolicy {
    std::wstring sid, trayPath, trayHash;
};
class PolicyStore {
    std::filesystem::path file;
    std::vector<UserPolicy> users;
    bool loadFromDisk();
    bool saveToDisk() const;

  public:
    explicit PolicyStore(std::filesystem::path path = policyFile());
    bool load();
    bool enroll(const UserPolicy& policy);
    bool remove(const std::wstring& sid);
    const UserPolicy* find(const std::wstring& sid) const;
    bool empty() const {
        return users.empty();
    }
    size_t size() const {
        return users.size();
    }
};
} // namespace plusmenu::admin
