#pragma once
#include "../identity.h"
#include <optional>

namespace plusmenu::hostStatus {
inline constexpr wchar_t pending[] = L"WinStartPlus.PendingStatus.b27e96dc";

// XAML 在初始枚举中也可能同步发现列表，调用方使用手动重置事件保留这次通知。
inline HRESULT waitForList(HANDLE ready, HANDLE controller) {
    HANDLE signals[]{ready, controller};
    auto result = WaitForMultipleObjects(2, signals, FALSE, INFINITE);
    if (result == WAIT_FAILED)
        return HRESULT_FROM_WIN32(GetLastError());
    return result == WAIT_OBJECT_0 ? S_OK : S_FALSE;
}

// 普通权限的开始菜单无法向管理员窗口发消息时，在宿主自己的窗口暂存结果。
// 高 32 位标识接收进程，低 32 位保留 HRESULT（包括值为零的成功状态）。
inline void store(HWND source, DWORD receiver, HRESULT result) {
    SetPropW(source, pending, reinterpret_cast<HANDLE>((UINT_PTR(receiver) << 32) | DWORD(result)));
}
inline std::optional<HRESULT> take(HWND source) {
    if (!GetPropW(source, pending))
        return {};
    auto value = reinterpret_cast<UINT_PTR>(RemovePropW(source, pending));
    if ((value >> 32) != GetCurrentProcessId())
        return {};
    return HRESULT(DWORD(value));
}
inline void send(HWND controller, HRESULT result) {
    DWORD receiver{};
    if (!controller || !GetWindowThreadProcessId(controller, &receiver) ||
        PostMessageW(controller, notifyStatus, GetCurrentProcessId(), result))
        return;
    HWND source = nullptr;
    while ((source = FindWindowExW(nullptr, source, L"Windows.UI.Core.CoreWindow", nullptr))) {
        DWORD pid{};
        if (GetWindowThreadProcessId(source, &pid) && pid == GetCurrentProcessId()) {
            store(source, receiver, result);
            return;
        }
    }
}
} // namespace plusmenu::hostStatus
