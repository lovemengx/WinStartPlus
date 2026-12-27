#pragma once
#include <windows.h>
#include <string>

namespace plusmenu::admin {
struct Account {
    std::wstring sid, image;
    DWORD session{};
    DWORD processSession{};
    LUID logonId{};
    ULONGLONG created{};
    bool elevated{}, system{};
};
bool accountFromToken(HANDLE token, Account& out);
bool accountFromProcess(DWORD pid, Account& out);
bool processImage(DWORD pid, std::wstring& out);
std::wstring currentSid();
bool isSystemSid(const std::wstring& sid);
bool enablePrivilege(const wchar_t* name);
bool validSidText(const std::wstring& sid);
} // namespace plusmenu::admin
