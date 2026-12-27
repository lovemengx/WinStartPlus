#pragma once
#include "account.h"
#include "policy.h"
#include <memory>

namespace plusmenu::admin {
// 只在替换前核实安装进程映像路径。替换后 NTFS 可能把它报告为已删除的文件。
struct UpdateBinding {
    std::unique_ptr<void, decltype(&CloseHandle)> process{nullptr, CloseHandle};
    DWORD pid{};
    Account installer;
    UserPolicy original;
    std::wstring nextHash;
    bool applied{};

    bool alive() const {
        return process && WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT;
    }

    bool permits(DWORD sender, const Account& caller, const UserPolicy& policy,
                 const std::wstring& requested) const {
        return alive() && sender == pid && caller.created == installer.created && caller.elevated &&
               caller.sid == original.sid && caller.session == installer.session &&
               caller.processSession == caller.session && caller.logonId.HighPart == installer.logonId.HighPart &&
               caller.logonId.LowPart == installer.logonId.LowPart && policy.sid == original.sid &&
               policy.trayPath == original.trayPath &&
               policy.trayHash == (applied ? nextHash : original.trayHash) &&
               requested == (applied ? original.trayHash : nextHash);
    }
};
} // namespace plusmenu::admin
