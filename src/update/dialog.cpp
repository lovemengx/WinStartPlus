#include "dialog.h"
#include "../identity.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <richedit.h>
#include <algorithm>
#undef GetCurrentTime
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace plusmenu::update {
namespace {
constexpr wchar_t github[] = L"https://github.com/lovemengx/WinStartPlus";
constexpr wchar_t gitee[] = L"https://gitee.com/lovemengx/WinStartPlus";
struct Dialog {
    const Releases& releases;
    HWND owner;
    ReviewPoll pollReview;
    bool about = false;
    std::optional<Confirmation> action{};
    bool zh = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    BOOL dark = FALSE;
    COLORREF background{}, card{}, border{}, text{}, secondary{}, accent{}, accentText{};
    HBRUSH brush{}, cardBrush{};
    HFONT title{}, regular{}, link{};
    UINT dpi{};
    RECT panel{};
    ~Dialog() {
        DeleteObject(brush);
        DeleteObject(cardBrush);
        DeleteObject(link);
        DeleteObject(title);
        DeleteObject(regular);
    }
    int px(int value) const {
        return MulDiv(value, dpi, 96);
    }
    void theme(HWND w) {
        using namespace winrt::Windows::UI::ViewManagement;
        UISettings settings;
        auto fg = settings.GetColorValue(UIColorType::Foreground);
        dark = fg.R > 128;
        auto tint = settings.GetColorValue(dark ? UIColorType::AccentLight2 : UIColorType::AccentDark1);
        accent = RGB(tint.R, tint.G, tint.B);
        accentText = dark ? RGB(20, 20, 20) : RGB(255, 255, 255);
        background = dark ? RGB(33, 33, 35) : RGB(243, 245, 248);
        card = dark ? RGB(45, 45, 48) : RGB(255, 255, 255);
        border = dark ? RGB(65, 65, 69) : RGB(221, 225, 230);
        text = dark ? RGB(250, 250, 250) : RGB(26, 29, 33);
        secondary = dark ? RGB(200, 200, 205) : RGB(87, 94, 104);
        brush = CreateSolidBrush(background);
        if (about || action)
            cardBrush = CreateSolidBrush(card);
        DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
        DwmSetWindowAttribute(w, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(w, DWMWA_CAPTION_COLOR, &background, sizeof(background));
    }
    void layout(HWND w) {
        dpi = GetDpiForWindow(w);
        const bool enableAdmin = action && *action == Confirmation::EnableAdmin;
        MONITORINFO m{sizeof(m)};
        GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &m);
        auto work = m.rcWork;
        int width = std::min(px(action && !enableAdmin ? 464 : 572), int(work.right - work.left) - px(32));
        int height = std::min(px(enableAdmin ? 412 : action ? 272 : about ? 412 : 528),
                              int(work.bottom - work.top) - px(32));
        SetWindowPos(w, nullptr, (work.right + work.left - width) / 2, (work.top + work.bottom - height) / 2,
                     width, height, SWP_NOZORDER);
        RECT r{};
        GetClientRect(w, &r);
        auto move = [&](int id, int x, int y, int width, int height) {
            MoveWindow(GetDlgItem(w, id), x, y, width, height, FALSE);
        };
        int pad = px(22);
        move(202, px(78), px(action && !enableAdmin ? 26 : 16), r.right - px(94), px(30));
        if (!action || enableAdmin)
            move(204, px(79), px(48), r.right - px(94), px(22));
        panel = {pad, px(enableAdmin ? 86 : action ? 82 : about ? 86 : 108), r.right - pad, r.bottom - px(78)};
        int inset = px(16);
        int left = panel.left + inset, inside = panel.right - panel.left - 2 * inset;
        if (about) {
            move(211, left, panel.top + inset, inside, panel.bottom - panel.top - px(124));
            move(212, left, panel.bottom - px(100), inside, px(22));
            move(213, left, panel.bottom - px(74), inside, px(28));
            move(214, left, panel.bottom - px(44), inside, px(28));
            move(IDOK, r.right - pad - px(116), r.bottom - px(58), px(116), px(36));
        } else if (enableAdmin) {
            move(211, left, panel.top + inset, inside, panel.bottom - panel.top - 2 * inset);
            int accept = px(zh ? 148 : 184), cancel = px(96);
            move(IDOK, r.right - pad - accept, r.bottom - px(58), accept, px(36));
            move(IDCANCEL, r.right - pad - accept - px(10) - cancel, r.bottom - px(58), cancel, px(36));
        } else {
            if (action)
                move(211, left, panel.top + inset, inside, panel.bottom - panel.top - 2 * inset);
            else {
                move(205, px(79), px(71), r.right - px(94), px(22));
                move(203, left, panel.top + inset, inside, panel.bottom - panel.top - 2 * inset);
            }
            int half = (r.right - 2 * pad - px(10)) / 2;
            move(IDCANCEL, pad, r.bottom - px(58), half, px(36));
            move(IDOK, r.right - pad - half, r.bottom - px(58), half, px(36));
        }
        auto font = [&](int size, int weight) {
            return CreateFontW(-px(size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                               0, zh ? L"Microsoft YaHei UI" : L"Segoe UI");
        };
        title = font(21, FW_SEMIBOLD);
        regular = font(14, FW_NORMAL);
        SendDlgItemMessageW(w, 202, WM_SETFONT, WPARAM(title), FALSE);
        if (action && !enableAdmin) {
            SendDlgItemMessageW(w, 211, WM_SETFONT, WPARAM(regular), FALSE);
            return;
        }
        SendDlgItemMessageW(w, 204, WM_SETFONT, WPARAM(regular), FALSE);
        if (about) {
            LOGFONTW lf{};
            GetObjectW(regular, sizeof(lf), &lf);
            lf.lfUnderline = TRUE;
            link = CreateFontIndirectW(&lf);
            for (int id : {211, 212, 213, 214})
                SendDlgItemMessageW(w, id, WM_SETFONT, WPARAM(regular), FALSE);
        } else if (enableAdmin)
            SendDlgItemMessageW(w, 211, WM_SETFONT, WPARAM(regular), FALSE);
        else
            SendDlgItemMessageW(w, 205, WM_SETFONT, WPARAM(regular), FALSE);
    }
    void fillConfirmation(HWND w) {
        if (*action == Confirmation::EnableAdmin) {
            SetWindowTextW(w, zh ? L"WinStartPlus - 管理员增强模式"
                                 : L"WinStartPlus - Administrator enhanced mode");
            SetDlgItemTextW(w, 202, zh ? L"开启管理员增强模式" : L"Turn on administrator enhanced mode");
            ShowWindow(GetDlgItem(w, 204), SW_SHOW);
            SetDlgItemTextW(w, 204, zh ? L"一次授权  ·  重启后继续生效  ·  可随时关闭"
                                         : L"One approval  ·  Survives restart  ·  Can be turned off anytime");
            SetDlgItemTextW(
                w, 211,
                zh ? L"开启后，WinStartPlus 将统一管理以下操作。\r\n\r\n"
                     L"• 以管理员身份启动应用（含支持的脚本快捷方式）\r\n"
                     L"• 跨显示器移动管理员窗口\r\n"
                     L"• 安装需要管理员权限的 WinStartPlus 更新\r\n\r\n"
                     L"此设置将在重启电脑后继续生效。你可以随时在托盘菜单中关闭。"
                   : L"WinStartPlus will manage these operations.\r\n\r\n"
                     L"• Launch apps as administrator (including supported script shortcuts)\r\n"
                     L"• Move elevated windows between displays\r\n"
                     L"• Install WinStartPlus updates that need administrator rights\r\n\r\n"
                     L"This setting will remain in effect after restarting your PC. You can turn it off from "
                     L"the tray at any time.");
            SetDlgItemTextW(w, IDOK, zh ? L"开启增强模式" : L"Turn on enhanced mode");
            SetDlgItemTextW(w, IDCANCEL, zh ? L"取消" : L"Cancel");
            SendMessageW(w, DM_SETDEFID, IDOK, 0);
            return;
        }
        ShowWindow(GetDlgItem(w, 204), SW_HIDE);
        if (*action == Confirmation::DisableStartup) {
            SetWindowTextW(w, zh ? L"WinStartPlus - 登录时启动" : L"WinStartPlus - Start at login");
            SetDlgItemTextW(w, 202, zh ? L"关闭“登录时启动”？" : L"Turn off Start at login?");
            SetDlgItemTextW(w, 211,
                            zh ? L"下次登录 Windows 时，WinStartPlus 将不再自动启动。\r\n本次运行不受影响。"
                               : L"WinStartPlus will keep running now, but won't start automatically the "
                                 L"next time you sign in.");
            SetDlgItemTextW(w, IDOK, zh ? L"关闭自动启动" : L"Turn off");
        } else {
            SetWindowTextW(w, zh ? L"WinStartPlus - 退出并清理" : L"WinStartPlus - Exit and clean up");
            SetDlgItemTextW(w, 202, zh ? L"退出并清理组件？" : L"Exit and clean up?");
            SetDlgItemTextW(
                w, 211,
                zh ? L"清理组件时，开始菜单可能会短暂重启。\r\n管理员增强模式将被关闭，授权和代理服务会被移除。\r\n你的分组、布局和登录启动设置都会保留。"
                   : L"Start may restart briefly during cleanup. Administrator enhanced mode will turn off, "
                     L"and its authorization and broker service will be removed. Your groups, layout and login "
                     L"settings will be kept.");
            SetDlgItemTextW(w, IDOK, zh ? L"退出并清理" : L"Exit and clean up");
        }
        SetDlgItemTextW(w, IDCANCEL, zh ? L"取消" : L"Cancel");
        SendMessageW(w, DM_SETDEFID, IDCANCEL, 0);
    }
    void fillAbout(HWND w) {
        SetWindowTextW(w, zh ? L"关于此软件" : L"About WinStartPlus");
        SetDlgItemTextW(w, 202, L"WinStartPlus");
        SetDlgItemTextW(w, 204, L"v" WSP_WIDE(WSP_VERSION_TEXT) L"   ·   Windows 11 x64");
        SetDlgItemTextW(w, 211,
                        zh ? L"WinStartPlus 为 Windows 11 "
                             L"开始菜单添加磁贴分组。你可以拖动磁贴整理常用应用，调整菜单和图标大小，或隐藏应"
                             L"用名称。搜索、账户和电源按钮仍由 Windows 提供。"
                           : L"Organize pinned apps in the Windows 11 Start menu with tile groups. Drag "
                             L"tiles, resize the menu and icons, or hide app names. Windows still handles "
                             L"search, account and power controls.");
        SetDlgItemTextW(w, 212, zh ? L"项目仓库" : L"Project repositories");
        SetDlgItemTextW(w, 213, github);
        SetDlgItemTextW(w, 214, gitee);
        SetDlgItemTextW(w, IDOK, zh ? L"关闭" : L"Close");
    }
    void fill(HWND w) {
        SetWindowTextW(w, zh ? L"WinStartPlus 软件更新" : L"WinStartPlus update");
        auto heading = (zh ? L"发现新版本 " : L"New version ") + releases.begin()->second.tag;
        auto current = std::wstring(zh ? L"当前版本  " : L"Current version  ") + brand;
        SetDlgItemTextW(w, 202, heading.c_str());
        SetDlgItemTextW(w, 204, current.c_str());
        SetDlgItemTextW(w, IDCANCEL, zh ? L"取消更新" : L"Cancel");
        auto edit = GetDlgItem(w, 203);
        SetWindowTextW(edit, L"");
        SendMessageW(edit, EM_SETBKGNDCOLOR, 0, card);
        SendMessageW(edit, EM_EXLIMITTEXT, 0, 8 * 1024 * 1024);
        auto append = [&](const std::wstring& line, bool header) {
            CHARFORMAT2W style{};
            style.cbSize = sizeof(style);
            style.dwMask = CFM_BOLD | CFM_SIZE | CFM_COLOR | CFM_FACE;
            style.dwEffects = header ? CFE_BOLD : 0;
            style.yHeight = header ? 235 : 205;
            style.crTextColor = text;
            wcscpy_s(style.szFaceName, zh ? L"Microsoft YaHei UI" : L"Segoe UI");
            SendMessageW(edit, EM_SETCHARFORMAT, SCF_SELECTION, LPARAM(&style));
            PARAFORMAT2 p{};
            p.cbSize = sizeof(p);
            p.dwMask = PFM_SPACEAFTER | PFM_LINESPACING;
            p.dySpaceAfter = header ? 75 : 45;
            p.bLineSpacingRule = 5;
            p.dyLineSpacing = 21;
            SendMessageW(edit, EM_SETPARAFORMAT, 0, LPARAM(&p));
            SendMessageW(edit, EM_REPLACESEL, FALSE, LPARAM(line.c_str()));
        };
        for (auto& [version, r] : releases) {
            append(r.name + L"\r", true);
            append(r.notes + L"\r", false);
        }
        SendMessageW(edit, EM_SETSEL, 0, 0);
        SendMessageW(edit, WM_VSCROLL, SB_TOP, 0);
    }
    void status(HWND w, Refresh state) {
        bool busy = state == Refresh::Pending;
        auto button = GetDlgItem(w, IDOK);
        EnableWindow(button, !busy && state != Refresh::Withdrawn);
        SetWindowTextW(button, busy ? (zh ? L"检查新版本" : L"Checking for updates")
                                    : (zh ? L"立即更新" : L"Update now"));
        InvalidateRect(button, nullptr, TRUE);
        if (!releases.empty() &&
            (state == Refresh::Pending || state == Refresh::Newer || state == Refresh::Unchanged)) {
            const auto& host = releases.begin()->second.source;
            auto label = std::wstring(zh ? L"数据来源  " : L"Source  ");
            if (host == L"github.com")
                label += L"GitHub";
            else if (host == L"gitee.com")
                label += L"Gitee";
            else
                label += (zh ? L"GitHub（经 " + host + L" 代理）" : L"GitHub via " + host);
            SetDlgItemTextW(w, 205, label.c_str());
        }
        if (state == Refresh::Newer)
            fill(w);
        else if (state == Refresh::Failed)
            SetDlgItemTextW(w, 204,
                            zh ? L"检查失败，继续更新将使用上次查到的版本。"
                               : L"Check failed. Updating will use the previously listed version.");
        else if (state == Refresh::Withdrawn)
            SetDlgItemTextW(w, 204,
                            zh ? L"该版本已撤回，请关闭窗口后重新检查。"
                               : L"This release was withdrawn. Close and check again.");
    }
    void rounded(HDC dc, RECT r, COLORREF fill, COLORREF edge, int radius) {
        auto b = SelectObject(dc, GetStockObject(DC_BRUSH));
        auto p = SelectObject(dc, GetStockObject(DC_PEN));
        SetDCBrushColor(dc, fill);
        SetDCPenColor(dc, edge);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, px(radius * 2), px(radius * 2));
        SelectObject(dc, b);
        SelectObject(dc, p);
    }
    void paint(HWND w) {
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(w, &ps);
        FillRect(dc, &ps.rcPaint, brush);
        rounded(dc, panel, card, border, 9);
        int size = px(42);
        auto icon = HICON(
            LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_SHARED));
        DrawIconEx(dc, px(23), px(21), icon, size, size, 0, nullptr, DI_NORMAL);
        EndPaint(w, &ps);
    }
    void button(const DRAWITEMSTRUCT& item) {
        auto dc = item.hDC;
        int old = SaveDC(dc);
        auto r = item.rcItem;
        if (item.CtlID == 213 || item.CtlID == 214) {
            FillRect(dc, &r, cardBrush);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, item.itemState & ODS_SELECTED ? text : accent);
            SelectObject(dc, link);
            DrawTextW(dc, item.CtlID == 213 ? github : gitee, -1, &r,
                      DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS)
                DrawFocusRect(dc, &r);
            RestoreDC(dc, old);
            return;
        }
        bool primary = item.CtlID == IDOK && !(item.itemState & ODS_DISABLED);
        FillRect(dc, &r, brush);
        if (item.itemState & ODS_SELECTED)
            InflateRect(&r, -1, -1);
        rounded(dc, r, primary ? accent : card, primary ? accent : border, 5);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, primary ? accentText : text);
        SelectObject(dc, regular);
        wchar_t name[64]{};
        GetWindowTextW(item.hwndItem, name, 64);
        DrawTextW(dc, name, -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
            InflateRect(&r, -4, -4);
            DrawFocusRect(dc, &r);
        }
        RestoreDC(dc, old);
    }
};

INT_PTR CALLBACK procedure(HWND w, UINT msg, WPARAM wp, LPARAM lp) noexcept try {
    auto d = reinterpret_cast<Dialog*>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        d = reinterpret_cast<Dialog*>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        d->theme(w);
        d->layout(w);
        if (d->action)
            d->fillConfirmation(w);
        else if (d->about)
            d->fillAbout(w);
        else {
            d->fill(w);
            d->status(w, d->pollReview ? Refresh::Pending : Refresh::Unchanged);
            if (d->pollReview && !SetTimer(w, 1, 100, nullptr)) {
                d->pollReview = nullptr;
                d->status(w, Refresh::Failed);
            }
        }
        ShowWindow(w, SW_SHOW);
        SetForegroundWindow(w);
        const bool positive = d->about || (d->action && *d->action == Confirmation::EnableAdmin);
        SetFocus(GetDlgItem(w, positive ? IDOK : IDCANCEL));
        return FALSE;
    }
    if (!d)
        return FALSE;
    switch (msg) {
    case WM_TIMER:
        if (wp == 1 && d->pollReview) {
            auto state = d->pollReview(d->owner);
            if (state != Refresh::Pending) {
                KillTimer(w, 1);
                d->pollReview = nullptr;
                d->status(w, state);
            }
            return TRUE;
        }
        return FALSE;
    case WM_CTLCOLORSTATIC: {
        auto dc = HDC(wp);
        auto id = GetDlgCtrlID(HWND(lp));
        SetTextColor(dc, id == 202 || id == 211 ? d->text : d->secondary);
        if (id == 211 || id == 212) {
            SetBkColor(dc, d->card);
            return INT_PTR(d->cardBrush);
        }
        SetBkColor(dc, d->background);
        return INT_PTR(d->brush);
    }
    case WM_PAINT:
        d->paint(w);
        return TRUE;
    case WM_DRAWITEM:
        d->button(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_SETCURSOR:
        if (d->about && (GetDlgCtrlID(HWND(wp)) == 213 || GetDlgCtrlID(HWND(wp)) == 214)) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        return FALSE;
    case WM_COMMAND:
        if (d->about && (LOWORD(wp) == 213 || LOWORD(wp) == 214) && HIWORD(wp) == BN_CLICKED) {
            EndDialog(w, LOWORD(wp));
            return TRUE;
        }
        if (LOWORD(wp) != IDOK && LOWORD(wp) != IDCANCEL)
            return FALSE;
        if (LOWORD(wp) == IDOK && !IsWindowEnabled(GetDlgItem(w, IDOK)))
            return TRUE;
        EndDialog(w, LOWORD(wp));
        return TRUE;
    case WM_CLOSE:
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
} catch (...) {
    EndDialog(w, IDCANCEL);
    return TRUE;
}
} // namespace

bool confirm(HWND owner, Confirmation action) {
    const Releases empty;
    Dialog d{empty, owner, nullptr, false, action};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(220), owner, procedure, LPARAM(&d)) ==
           IDOK;
}

void showAbout(HWND owner) {
    const Releases empty;
    Dialog d{empty, owner, nullptr, true};
    auto result =
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(210), owner, procedure, LPARAM(&d));
    if (result != 213 && result != 214)
        return;
    auto url = result == 213 ? github : gitee;
    if (INT_PTR(ShellExecuteW(owner, L"open", url, nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        MessageBoxW(owner, url, d.zh ? L"无法打开仓库，请手动访问" : L"Could not open repository",
                    MB_ICONWARNING);
}

INT_PTR showDialog(HWND owner, const Releases& releases, ReviewPoll pollReview) {
    static auto rich = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!rich)
        return IDCANCEL;
    Dialog d{releases, owner, pollReview};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201), owner, procedure, LPARAM(&d));
}
} // namespace plusmenu::update
