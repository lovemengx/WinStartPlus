#pragma once
#include "protocol.h"
#include <windows.h>
#include <string>
#include <vector>

namespace plusmenu::admin {
struct ModeInfo {
    Status status{Status::Disabled};
    uint32_t detail{};
};
ModeInfo queryMode();
Response sendRequest(const Request& request, DWORD timeoutMs = 5000);
bool disableApproved();
Status launchApproved(const std::wstring& key, DWORD& childPid);
Status moveApproved(HWND hwnd, DWORD pid, HMONITOR monitor);
Status installUpdateApproved(const std::wstring& channel, const std::wstring& tag, const std::wstring& digest,
                             uint64_t size, DWORD& childPid);
bool prepareRebind(DWORD trayPid, const std::wstring& digest);
bool rebindApproved(const std::wstring& trayHash);
int serviceMain();
int enableHelperMain(const wchar_t* args);
} // namespace plusmenu::admin
