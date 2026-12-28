#include "session-helper.h"
#include "account.h"
#include "pipe.h"
#include "protocol.h"
#include "target.h"
#include <dwmapi.h>
#include <objbase.h>
#include <algorithm>
#include <memory>

namespace plusmenu::admin {
namespace {
bool launch(const Request& job, Response& response) {
    // 增强模式开启本身即授权这类操作；这里只核实本次实际解析并锁定的目标，和受保护托盘请求绑定。
    Target actual;
    if (!resolveTarget(job.key, actual))
        return false;
    FileFingerprint locked;
    HANDLE targetFile = INVALID_HANDLE_VALUE;
    if (!lockTarget(actual, locked, targetFile))
        return false;
    struct Close {
        HANDLE h;
        ~Close() {
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
        }
    } close{targetFile};
    std::wstring application, command;
    if (!buildLaunchCommand(actual, application, command))
        return false;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(0);
    if (!CreateProcessW(application.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        actual.cwd.c_str(), &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    response.pid = process.dwProcessId;
    return true;
}
bool sameIdentity(const Account& a, const Account& b) {
    return a.sid == b.sid && a.session == b.session && a.processSession == b.processSession && a.session != 0;
}
RECT relocated(RECT normal, const MONITORINFO& from, const MONITORINFO& to, bool tool) {
    auto axis = [](LONG& lo, LONG& hi, LONG origin, LONG destination, LONG space) {
        LONG length = std::min(hi - lo, space);
        lo = destination + std::clamp(lo - origin, 0L, space - length);
        hi = lo + length;
    };
    auto& source = tool ? from.rcWork : from.rcMonitor;
    auto& target = tool ? to.rcWork : to.rcMonitor;
    axis(normal.left, normal.right, source.left, target.left, to.rcWork.right - to.rcWork.left);
    axis(normal.top, normal.bottom, source.top, target.top, to.rcWork.bottom - to.rcWork.top);
    return normal;
}
bool move(const Request& job, Response& response) {
    HWND hwnd = reinterpret_cast<HWND>(UINT_PTR(job.hwnd));
    HMONITOR monitor = reinterpret_cast<HMONITOR>(UINT_PTR(job.monitor));
    DWORD pid{};
    if (!hwnd)
        return false;
    if (!GetWindowThreadProcessId(hwnd, &pid) || pid != job.peerPid || !pid ||
        GetAncestor(hwnd, GA_ROOT) != hwnd || !IsWindowVisible(hwnd))
        return false;
    DWORD cloaked{};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return false;
    Account self{}, target{};
    if (!accountFromToken(GetCurrentProcessToken(), self) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &self.processSession) ||
        !accountFromProcess(pid, target) || !sameIdentity(self, target) || !target.elevated)
        return false;
    if (pid == GetCurrentProcessId())
        return false;
    auto source = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO from{sizeof(from)}, to{sizeof(to)};
    if (!monitor || source == monitor || !GetMonitorInfoW(source, &from) || !GetMonitorInfoW(monitor, &to))
        return false;
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(hwnd, &placement) || IsRectEmpty(&placement.rcNormalPosition))
        return false;
    bool maximize = placement.showCmd == SW_SHOWMAXIMIZED || (placement.flags & WPF_RESTORETOMAXIMIZED);
    placement.rcNormalPosition = relocated(placement.rcNormalPosition, from, to,
                                           (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0);
    placement.ptMaxPosition = {-1, -1};
    placement.flags = WPF_ASYNCWINDOWPLACEMENT;
    placement.showCmd = SW_SHOWNORMAL;
    if (!SetWindowPlacement(hwnd, &placement))
        return false;
    if (maximize)
        ShowWindowAsync(hwnd, SW_MAXIMIZE);
    for (int i = 0; i < 80; ++i) {
        if (!IsIconic(hwnd) && MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL) == monitor)
            break;
        if (i == 12)
            ShowWindowAsync(hwnd, SW_RESTORE);
        Sleep(25);
    }
    if (IsIconic(hwnd) || MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL) != monitor)
        return false;
    DWORD own = GetCurrentThreadId(),
          foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    bool attached =
        foregroundThread && foregroundThread != own && AttachThreadInput(own, foregroundThread, TRUE);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    if (attached)
        AttachThreadInput(own, foregroundThread, FALSE);
    response.pid = pid;
    // 移动结果已由上方的显示器和最小化状态确认。跨线程切换前台可能稍后才完成。
    return true;
}
} // namespace

int sessionHelperMain(const wchar_t* args) {
    unsigned long long rvalue{}, wvalue{};
    wchar_t extra{};
    if (swscanf_s(args, L"%llu %llu%c", &rvalue, &wvalue, &extra, 1u) != 2 || !rvalue || !wvalue)
        return 1;
    HANDLE input = reinterpret_cast<HANDLE>(UINT_PTR(rvalue));
    HANDLE output = reinterpret_cast<HANDLE>(UINT_PTR(wvalue));
    DWORD flags{};
    if (!GetHandleInformation(input, &flags) || !(flags & HANDLE_FLAG_INHERIT) ||
        !GetHandleInformation(output, &flags) || !(flags & HANDLE_FLAG_INHERIT))
        return 1;
    SetHandleInformation(input, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(output, HANDLE_FLAG_INHERIT, 0);
    std::vector<uint8_t> inputBytes;
    if (!readMessage(input, inputBytes))
        return 2;
    Response response{};
    try {
        auto job = decodeRequest(inputBytes.data(), inputBytes.size());
        response.id = job.id;
        response.status = Status::InvalidRequest;
        if (job.kind == Kind::LaunchTile) {
            if (CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED) != S_OK) {
                response.status = Status::ExecutionFailed;
            } else {
                bool ok = launch(job, response);
                response.status = ok ? Status::Ok : Status::NotAuthorized;
                CoUninitialize();
            }
        } else if (job.kind == Kind::MoveWindow) {
            bool ok = move(job, response);
            response.status =
                ok ? Status::Ok
                   : (IsWindow(reinterpret_cast<HWND>(UINT_PTR(job.hwnd))) ? Status::ExecutionFailed
                                                                           : Status::InvalidRequest);
        }
    } catch (...) {
        response.status = Status::InvalidRequest;
    }
    writeMessage(output, encodeResponse(response));
    CloseHandle(input);
    CloseHandle(output);
    return response.status == Status::Ok ? 0 : 1;
}
} // namespace plusmenu::admin
