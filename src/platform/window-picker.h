#pragma once
#include "open-apps.h"
#include <windowsx.h>
#include <algorithm>

namespace plusmenu {
// 在托盘进程创建顶层窗口，避免开始菜单收起时系统同时隐藏选择器，DWM 负责合成预览，无需截图或轮询像素。
class WindowPicker {
    static constexpr wchar_t className[] = L"WinStartPlus.WindowPicker.b27e96dc";
    HINSTANCE instance{};
    HWND popup{};
    HMONITOR origin{};
    using DeniedHandler = void (*)(AppWindow, HMONITOR);
    DeniedHandler onDenied{};
    std::vector<AppWindow> windows;
    std::vector<HTHUMBNAIL> previews;
    int selected{}, first{}, columns{}, capacity{}, width{}, height{}, header{}, dpi{};
    int wheel{}, dragOffset{-1};
    bool dark{}, acrylic{};
    const wchar_t* caption{};

    int px(int value) const {
        return MulDiv(value, dpi, 96);
    }

    RECT cell(int index) const {
        int offset = index - first;
        int x = px(10) + offset % columns * width;
        int y = header + offset / columns * height;
        return {x, y, x + width, y + height};
    }

    void release() {
        for (auto handle : previews)
            if (handle)
                DwmUnregisterThumbnail(handle);
        previews.clear();
    }

    void bind() {
        release();
        int count = std::min(capacity, int(windows.size()) - first);
        previews.resize(count);
        for (int i = 0; i < count; ++i) {
            auto app = windows[first + i];
            if (!app.valid())
                continue;
            HTHUMBNAIL handle{};
            if (FAILED(DwmRegisterThumbnail(popup, app.hwnd, &handle)))
                continue;
            SIZE size{};
            if (SUCCEEDED(DwmQueryThumbnailSourceSize(handle, &size)) && size.cx > 0 && size.cy > 0) {
                auto r = cell(first + i);
                r.top += px(32);
                r.bottom -= px(10);
                double scale = std::min(double(width - px(20)) / size.cx, double(r.bottom - r.top) / size.cy);
                int w = int(scale * size.cx), h = int(scale * size.cy);
                int x = r.left + (width - w) / 2, y = (r.top + r.bottom - h) / 2;
                DWM_THUMBNAIL_PROPERTIES props{};
                props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE;
                props.rcDestination = {x, y, x + w, y + h};
                props.fVisible = TRUE;
                if (SUCCEEDED(DwmUpdateThumbnailProperties(handle, &props))) {
                    previews[i] = handle;
                    continue;
                }
            }
            DwmUnregisterThumbnail(handle);
        }
    }

    int lastRow() const {
        return (int(windows.size()) - capacity + columns - 1) / columns;
    }

    RECT thumb() const {
        int track = height * (capacity / columns);
        int length = std::max(px(30), MulDiv(track, capacity / columns, lastRow() + capacity / columns));
        int y = header + MulDiv(track - length, first / columns, lastRow());
        int x = px(10) + columns * width + px(3);
        return {x, y, x + px(4), y + length};
    }

    void paint() const {
        PAINTSTRUCT ps{};
        HDC output = BeginPaint(popup, &ps);
        RECT bounds{};
        GetClientRect(popup, &bounds);
        ScopeExit end([&] { EndPaint(popup, &ps); });
        // GDI 绘制文字后补充 alpha，空白像素透出与系统浮层一致的亚克力背景。
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = bounds.right;
        info.bmiHeader.biHeight = -bounds.bottom;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        DWORD* pixels{};
        auto bitmap =
            CreateDIBSection(output, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0);
        HDC dc = CreateCompatibleDC(output);
        ScopeExit cleanup([&] {
            DeleteDC(dc);
            DeleteObject(bitmap);
        });
        if (!bitmap || !dc)
            return;
        SelectObject(dc, bitmap);
        auto brush = GetStockObject(DC_BRUSH);
        auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        SelectObject(dc, brush);
        auto rounded = [&](RECT rect, COLORREF color, int radius) {
            SetDCBrushColor(dc, color);
            RoundRect(dc, rect.left, rect.top, rect.right + 1, rect.bottom + 1, px(radius * 2),
                      px(radius * 2));
        };
        auto base = dark ? RGB(41, 41, 41) : RGB(243, 243, 243);
        SetDCBrushColor(dc, base);
        FillRect(dc, &bounds, HBRUSH(brush));
        HFONT font = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                 CLEARTYPE_QUALITY, 0, L"Segoe UI");
        auto old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, dark ? RGB(245, 245, 245) : RGB(28, 30, 34));
        constexpr UINT flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX;

        auto bold = CreateFontW(-px(14), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                CLEARTYPE_QUALITY, 0, L"Segoe UI");
        if (lastRow())
            rounded(thumb(), dark ? RGB(170, 170, 170) : RGB(125, 125, 125), 2);
        for (int i = 0; i < int(previews.size()); ++i) {
            int index = first + i;
            auto r = cell(index);
            InflateRect(&r, -px(2), -px(2));
            if (selected == index) {
                rounded(r, dark ? RGB(67, 67, 67) : RGB(255, 255, 255), 6);
                RECT line{r.left, r.top + px(6), r.left + px(3), r.top + px(22)};
                rounded(line, dark ? RGB(96, 205, 255) : RGB(0, 103, 192), 2);
            }
            r = cell(index);
            r.left += px(10);
            r.right -= px(10);
            r.bottom = r.top + px(32);
            // 使用完整列表中的位置，滚动或重新注册缩略图时序号不变。
            wchar_t number[16]{};
            int digits = swprintf_s(number, L"%d", index + 1);
            SelectObject(dc, bold);
            SIZE extent{};
            GetTextExtentPoint32W(dc, number, digits, &extent);
            int badgeWidth = std::max(px(22), int(extent.cx) + px(10));
            RECT badge{r.left, r.top + px(5), r.left + badgeWidth, r.bottom - px(5)};
            rounded(badge, dark ? RGB(66, 84, 102) : RGB(216, 232, 249), 5);
            auto color = SetTextColor(dc, dark ? RGB(203, 233, 255) : RGB(0, 79, 144));
            DrawTextW(dc, number, digits, &badge, flags | DT_CENTER);
            SetTextColor(dc, color);
            SelectObject(dc, font);
            r.left = badge.right + px(7);
            wchar_t text[512]{};
            auto app = windows[index];
            bool titled = app.valid() && GetWindowTextW(app.hwnd, text, ARRAYSIZE(text));
            DrawTextW(dc, titled ? text : caption, -1, &r, flags);
        }
        DeleteObject(bold);
        SelectObject(dc, old);
        DeleteObject(font);
        SelectObject(dc, oldPen);
        GdiFlush();
        // 预乘透明度的浅色或深色底，让系统背景材质透出。
        DWORD tint = dark ? 0xb0181818u : 0xccbdc4ccu;
        for (auto p = pixels; p != pixels + size_t(bounds.right) * bounds.bottom; ++p)
            *p = acrylic && *p == base ? tint : (*p | 0xff000000);
        BitBlt(output, 0, 0, bounds.right, bounds.bottom, dc, 0, 0, SRCCOPY);
    }

    void scroll(int row) {
        int next = std::clamp(row, 0, lastRow()) * columns;
        if (next == first)
            return;
        first = next;
        selected = std::clamp(selected, first, std::min(first + capacity, int(windows.size())) - 1);
        bind();
        InvalidateRect(popup, nullptr, FALSE);
    }

    void select(int index) {
        index = std::clamp(index, 0, int(windows.size()) - 1);
        if (index == selected)
            return;
        selected = index;
        if (index < first)
            scroll(index / columns);
        else if (index >= first + capacity)
            scroll(index / columns - capacity / columns + 1);
        InvalidateRect(popup, nullptr, FALSE);
    }
    bool hover(POINT point) {
        for (int i = first; i < first + int(previews.size()); ++i) {
            auto r = cell(i);
            if (PtInRect(&r, point)) {
                select(i);
                return true;
            }
        }
        return false;
    }

    void choose() {
        auto app = windows[selected];
        if (!app.activate(origin) && onDenied)
            onDenied(app, origin);
        close();
    }

    void page(int delta) {
        select(selected + delta * capacity);
    }

    LRESULT message(HWND h, UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
        case WM_PAINT:
            paint();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(w) == WA_INACTIVE)
                PostMessageW(h, WM_CLOSE, 0, 0);
            break;
        case WM_MOUSEWHEEL: {
            wheel += GET_WHEEL_DELTA_WPARAM(w);
            scroll(first / columns - wheel / WHEEL_DELTA);
            wheel %= WHEEL_DELTA;
            POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (ScreenToClient(h, &point))
                hover(point);
            return 0;
        }
        case WM_CAPTURECHANGED:
            dragOffset = -1;
            return 0;
        case WM_LBUTTONDOWN:
        case WM_MOUSEMOVE:
        case WM_LBUTTONUP: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (dragOffset >= 0) {
                auto bar = thumb();
                int travel = height * (capacity / columns) - (bar.bottom - bar.top);
                scroll(MulDiv(p.y - header - dragOffset, lastRow(), travel));
                if (msg == WM_LBUTTONUP)
                    ReleaseCapture();
                return 0;
            }
            if (p.y < header)
                return 0;
            if (msg == WM_LBUTTONDOWN) {
                if (lastRow() && p.x >= px(10) + columns * width) {
                    auto bar = thumb();
                    if (p.y >= bar.top && p.y < bar.bottom) {
                        dragOffset = p.y - bar.top;
                        SetCapture(h);
                    } else {
                        scroll(first / columns + (p.y < bar.top ? -1 : 1) * capacity / columns);
                    }
                }
                return 0;
            }
            if (hover(p) && msg == WM_LBUTTONUP)
                choose();
            return 0;
        }
        case WM_KEYDOWN:
            switch (w) {
            case VK_ESCAPE:
                close();
                break;
            case VK_RETURN:
                choose();
                break;
            case VK_RIGHT:
                select(selected + 1);
                break;
            case VK_LEFT:
                select(selected - 1);
                break;
            case VK_UP:
                select(selected - columns);
                break;
            case VK_DOWN:
                select(selected + columns);
                break;
            case VK_HOME:
                select(0);
                break;
            case VK_END:
                select(int(windows.size()) - 1);
                break;
            case VK_NEXT:
                page(1);
                break;
            case VK_PRIOR:
                page(-1);
                break;
            }
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            release();
            windows.clear();
            popup = nullptr;
            break;
        }
        return DefWindowProcW(h, msg, w, l);
    }

    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) noexcept {
        auto self = reinterpret_cast<WindowPicker*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<WindowPicker*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->popup = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(self));
        }
        if (!self)
            return DefWindowProcW(h, msg, w, l);
        try {
            return self->message(h, msg, w, l);
        } catch (...) {
            PostMessageW(h, WM_CLOSE, 0, 0);
            return 0;
        }
    }

  public:
    WindowPicker() = default;
    WindowPicker(const WindowPicker&) = delete;
    WindowPicker& operator=(const WindowPicker&) = delete;

    HWND handle() const {
        return popup;
    }

    size_t liveCount() const {
        return std::count_if(previews.begin(), previews.end(), [](auto handle) { return handle != nullptr; });
    }

    void close() {
        if (popup)
            DestroyWindow(popup);
    }
    ~WindowPicker() {
        close();
        if (instance)
            UnregisterClassW(className, instance);
    }

    void show(HINSTANCE module, std::vector<AppWindow> apps, bool night, const wchar_t* label,
              HMONITOR destination = nullptr, HWND owner = nullptr, DeniedHandler denied = nullptr) {
        onDenied = denied;
        close();
        std::erase_if(apps, [](const auto& app) { return !app.valid(); });
        if (apps.empty())
            return;
        if (apps.size() == 1) {
            if (!apps.front().activate(destination) && onDenied)
                onDenied(apps.front(), destination);
            return;
        }
        if (!instance) {
            WNDCLASSW wc{};
            wc.hInstance = module;
            wc.lpszClassName = className;
            wc.lpfnWndProc = proc;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            if (!RegisterClassW(&wc))
                return;
            instance = module;
        }
        windows = std::move(apps);
        selected = first = wheel = 0;
        dragOffset = -1;
        dark = night;
        caption = label;
        if (!destination) {
            POINT cursor{};
            GetCursorPos(&cursor);
            destination = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
        }
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(destination, &mi))
            return;
        auto work = mi.rcWork;
        // 与“关于此软件”使用相同的系统标题栏，关闭按钮由 Windows 绘制和处理。
        origin = destination;
        constexpr DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
        constexpr DWORD exStyle = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST;
        if (!CreateWindowExW(exStyle, className, caption, style, work.left, work.top, 1, 1, owner, nullptr,
                             module, this))
            return;
        dpi = GetDpiForWindow(popup);
        RECT frame{};
        AdjustWindowRectExForDpi(&frame, style, FALSE, exStyle, dpi);
        int frameW = frame.right - frame.left, frameH = frame.bottom - frame.top;
        header = px(10);
        int availableW = work.right - work.left - px(50) - frameW;
        int availableH = work.bottom - work.top - header - px(50) - frameH;
        width = std::min(px(333) + px(20), availableW);
        height = std::min(px(195) + px(32) + px(10), availableH);
        if (width < px(100) || height < px(80)) {
            close();
            return;
        }
        columns = std::min({3, int(windows.size()), availableW / width});
        int rows = std::min((int(windows.size()) + columns - 1) / columns, availableH / height);
        capacity = rows * columns;
        int w = width * columns + px(lastRow() ? 30 : 20), h = height * rows + header + px(10);
        w += frameW;
        h += frameH;
        BOOL nightMode = dark;
        COLORREF background = dark ? RGB(33, 33, 35) : RGB(243, 245, 248);
        DwmSetWindowAttribute(popup, DWMWA_CAPTION_COLOR, &background, sizeof(background));
        DwmSetWindowAttribute(popup, DWMWA_USE_IMMERSIVE_DARK_MODE, &nightMode, sizeof(nightMode));
        DWM_SYSTEMBACKDROP_TYPE backdrop = DWMSBT_TRANSIENTWINDOW;
        MARGINS margins{-1, -1, -1, -1};
        acrylic =
            SUCCEEDED(DwmSetWindowAttribute(popup, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop))) &&
            SUCCEEDED(DwmExtendFrameIntoClientArea(popup, &margins));
        DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        DwmSetWindowAttribute(popup, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        SetWindowPos(popup, HWND_TOPMOST, (work.left + work.right - w) / 2, (work.top + work.bottom - h) / 2,
                     w, h, SWP_NOACTIVATE);
        try {
            bind();
        } catch (...) {
            close();
            throw;
        }
        ShowWindow(popup, SW_SHOW);
        SetForegroundWindow(popup);
    }
};
} // namespace plusmenu
