#include "dialog.h"
#include "../identity.h"
#include <dwmapi.h>
#include <richedit.h>
#include <algorithm>
#undef GetCurrentTime
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace plusmenu::update {
namespace {
struct Dialog {
    const Releases& releases;
    HWND owner;
    ReviewPoll pollReview;
    bool zh = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    BOOL dark = FALSE;
    COLORREF background{}, card{}, border{}, text{}, secondary{}, accent{}, accentText{};
    HBRUSH brush{};
    HFONT title{}, regular{};
    UINT dpi{};
    RECT panel{};
    ~Dialog() {
        DeleteObject(brush);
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
        DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
        DwmSetWindowAttribute(w, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(w, DWMWA_CAPTION_COLOR, &background, sizeof(background));
    }
    void layout(HWND w) {
        dpi = GetDpiForWindow(w);
        MONITORINFO m{sizeof(m)};
        GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &m);
        auto work = m.rcWork;
        int width = std::min(px(572), int(work.right - work.left) - px(32));
        int height = std::min(px(528), int(work.bottom - work.top) - px(32));
        SetWindowPos(w, nullptr, (work.right + work.left - width) / 2, (work.top + work.bottom - height) / 2,
                     width, height, SWP_NOZORDER);
        RECT r{};
        GetClientRect(w, &r);
        auto move = [&](int id, int x, int y, int width, int height) {
            MoveWindow(GetDlgItem(w, id), x, y, width, height, FALSE);
        };
        int pad = px(22);
        move(202, px(78), px(16), r.right - px(94), px(30));
        move(204, px(79), px(48), r.right - px(94), px(22));
        move(205, px(79), px(71), r.right - px(94), px(22));
        panel = {pad, px(108), r.right - pad, r.bottom - px(78)};
        int inset = px(16);
        move(203, panel.left + inset, panel.top + inset, panel.right - panel.left - 2 * inset,
             panel.bottom - panel.top - 2 * inset);
        int half = (r.right - 2 * pad - px(10)) / 2;
        move(IDCANCEL, pad, r.bottom - px(58), half, px(36));
        move(IDOK, r.right - pad - half, r.bottom - px(58), half, px(36));
        auto font = [&](int size, int weight) {
            return CreateFontW(-px(size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                               0, zh ? L"Microsoft YaHei UI" : L"Segoe UI");
        };
        title = font(21, FW_SEMIBOLD);
        regular = font(14, FW_NORMAL);
        SendDlgItemMessageW(w, 202, WM_SETFONT, WPARAM(title), FALSE);
        SendDlgItemMessageW(w, 204, WM_SETFONT, WPARAM(regular), FALSE);
        SendDlgItemMessageW(w, 205, WM_SETFONT, WPARAM(regular), FALSE);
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
        d->fill(w);
        d->status(w, d->pollReview ? Refresh::Pending : Refresh::Unchanged);
        if (d->pollReview && !SetTimer(w, 1, 100, nullptr)) {
            d->pollReview = nullptr;
            d->status(w, Refresh::Failed);
        }
        ShowWindow(w, SW_SHOW);
        SetForegroundWindow(w);
        SetFocus(GetDlgItem(w, IDCANCEL));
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
        SetTextColor(dc, GetDlgCtrlID(HWND(lp)) == 202 ? d->text : d->secondary);
        SetBkColor(dc, d->background);
        return INT_PTR(d->brush);
    }
    case WM_PAINT:
        d->paint(w);
        return TRUE;
    case WM_DRAWITEM:
        d->button(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_COMMAND:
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

INT_PTR showDialog(HWND owner, const Releases& releases, ReviewPoll pollReview) {
    static auto rich = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!rich)
        return IDCANCEL;
    Dialog d{releases, owner, pollReview};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201), owner, procedure, LPARAM(&d));
}
} // namespace plusmenu::update
