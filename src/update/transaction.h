#pragma once
#include "installer.h"
#include <windows.h>
#include <memory>

namespace plusmenu::update {
// 每次更新仅有一个写入者（普通托盘进程或提权安装进程）。
// 备份独占到提交或恢复完成，未确认的备份即使进程意外退出也不主动删除。
class Transaction {
    std::unique_ptr<void, decltype(&CloseHandle)> backup{nullptr, CloseHandle};
    std::unique_ptr<void, decltype(&CloseHandle)> retired{nullptr, CloseHandle};
    fs::path target, path;
    std::wstring originalDigest, installedDigest;

  public:
    bool apply(const fs::path& file, const Release& release, std::string_view bytes,
               std::wstring_view expectedOriginal = {});
    HANDLE takeRetiredImage() {
        return retired.release();
    }
    HANDLE retiredImage() const {
        return retired.get();
    }
    bool rollback() noexcept;
    void commit() noexcept;
    const fs::path& backupPath() const {
        return path;
    }
};
Transaction& transaction();
bool isStageName(const fs::path& name);
void cleanCommitted();
void cleanUpdateFiles(const fs::path& installation, const fs::path& temporary);
} // namespace plusmenu::update
