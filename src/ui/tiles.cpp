#include "session.h"
#include <winrt/Windows.Devices.Input.h>

namespace plusmenu::ui {

// 不依赖原生标题是否完成排版或发生截断。移到另一块磁贴时重新计时。
void Session::watchTileName(const FE& cell, bool inFolder) {
    auto& changes = inFolder ? folder : cells;
    for (auto node : {cell, find(cell, L"DroppedFlickerWorkaroundWrapper"), find(cell, L"Root"),
                      find(cell, L"DisplayName")})
        if (node && ToolTipService::GetToolTip(node))
            changes.put(node, ToolTipService::ToolTipProperty(), nullptr);
    auto enter = cell.PointerEntered(
        auto_revoke, handler([](Session& s, const Inspectable& sender, PointerRoutedEventArgs e) {
            if (e.Pointer().PointerDeviceType() != Windows::Devices::Input::PointerDeviceType::Mouse ||
                e.Pointer().IsInContact() || s.hoverCell == sender)
                return;
            s.hideTileName();
            s.hoverCell = sender.as<FE>();
            s.hoverTimer.Start();
        }));
    auto cancel = handler([](Session& s, const Inspectable& sender, auto) {
        if (s.hoverCell == sender)
            s.hideTileName();
    });
    (inFolder ? folderHovers : tileHovers)
        .push_back({std::move(enter), cell.PointerExited(auto_revoke, cancel),
                    cell.PointerPressed(auto_revoke, cancel)});
}

void Session::hideTileName() {
    if (!hoverCell)
        return;
    hoverTimer.Stop();
    hoverCell = nullptr;
    if (auto tip = std::exchange(tileTip, Popup{nullptr}))
        tip.IsOpen(false);
}

void Session::showTileName() try {
    hoverTimer.Stop();
    if (!hoverCell || !hoverCell.IsLoaded() || side || dragGroup >= 0 || !drag.empty() ||
        (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000))
        return;
    auto text = find(hoverCell, L"DisplayName").try_as<TextBlock>();
    auto name = text ? text.Text() : hstring{};
    if (name.empty())
        name = AutomationProperties::GetName(hoverCell);
    if (name.empty())
        return;
    auto root = hoverCell.XamlRoot();
    if (!root)
        return;
    auto size = root.Size();
    const bool dark = main.ActualTheme() == ElementTheme::Dark;
    TextBlock label;
    label.Text(name);
    label.FontSize(12);
    label.TextWrapping(TextWrapping::Wrap);
    label.Foreground(SolidColorBrush(dark ? Windows::UI::Colors::White() : Windows::UI::Colors::Black()));
    Border bubble;
    bubble.Child(label);
    bubble.IsHitTestVisible(false);
    bubble.CornerRadius({5, 5, 5, 5});
    bubble.Padding({9, 5, 9, 5});
    bubble.Background(
        SolidColorBrush(dark ? Windows::UI::Color{255, 43, 43, 43} : Windows::UI::Color{255, 249, 249, 249}));
    bubble.BorderBrush(
        SolidColorBrush(dark ? Windows::UI::Color{65, 255, 255, 255} : Windows::UI::Color{55, 0, 0, 0}));
    bubble.BorderThickness({1, 1, 1, 1});
    bubble.MaxWidth(std::min(380.f, size.Width));
    bubble.Measure(size);
    auto desired = bubble.DesiredSize();
    auto point = origin(hoverCell, nullptr);
    double x = point.X + (hoverCell.ActualWidth() - desired.Width) / 2;
    double y = point.Y - desired.Height - 5;
    if (y < 0)
        y = point.Y + hoverCell.ActualHeight() + 5;
    tileTip = Popup();
    tileTip.XamlRoot(root);
    tileTip.IsHitTestVisible(false);
    tileTip.Child(bubble);
    tileTip.HorizontalOffset(std::clamp(x, 0., std::max(0., double(size.Width - desired.Width))));
    tileTip.VerticalOffset(std::clamp(y, 0., std::max(0., double(size.Height - desired.Height))));
    tileTip.IsOpen(true);
} catch (...) {
    // 系统可能正在回收磁贴或关闭 XAML 窗口，提示失败不影响菜单。
    hideTileName();
}

// 异步读取完成时磁贴可能已重建，必须核对会话代次。
fire_and_forget Session::sharpen(std::weak_ptr<Session> weak, weak_ref<Image> dest, Key key, unsigned token,
                                 int pixels) {
    try {
        if (key.size() < 8 || !key.starts_with(L"tile-") || key[6] != L'~')
            co_return;
        auto id = key.substr(7);
        auto path = (id.size() > 2 && id[1] == L':') ? id : L"shell:AppsFolder\\" + id;
        apartment_context ui;
        co_await resume_background();
        com_ptr<IShellItemImageFactory> factory;
        check_hresult(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.put())));
        HBITMAP raw = nullptr;
        if (FAILED(factory->GetImage({pixels, pixels}, SIIGBF_ICONONLY, &raw)) || !raw)
            co_return;
        std::unique_ptr<std::remove_pointer_t<HBITMAP>, decltype(&DeleteObject)> bitmap(raw, DeleteObject);
        BITMAP bm{};
        if (!GetObjectW(raw, sizeof(bm), &bm) || (token && bm.bmWidth < pixels) ||
            bm.bmHeight != bm.bmWidth || bm.bmWidth > 512)
            co_return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = bm.bmWidth;
        info.bmiHeader.biHeight = -bm.bmHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        std::vector<DWORD> data(size_t(bm.bmWidth) * bm.bmHeight);
        HDC dc = CreateCompatibleDC(nullptr);
        auto lines = GetDIBits(dc, raw, 0, bm.bmHeight, data.data(), &info, DIB_RGB_COLORS);
        DeleteDC(dc);
        if (lines != bm.bmHeight || !std::any_of(data.begin(), data.end(), [](DWORD v) { return v >> 24; }))
            co_return;
        co_await ui;
        auto s = weak.lock();
        auto image = dest.get();
        if (!s || !s->active || (token && s->generation != token) || !image)
            co_return;
        Imaging::WriteableBitmap result(bm.bmWidth, bm.bmHeight);
        auto buf = result.PixelBuffer();
        if (buf.Capacity() < data.size() * 4)
            co_return;
        memcpy(buf.data(), data.data(), data.size() * 4);
        result.Invalidate();
        if (token)
            s->cells.put(image, Image::SourceProperty(), result);
        else
            image.Source(result);
    } catch (...) {
    }
}

void Session::sizeItem(const FE& item, Changes& c) {
    if (auto text = find(item, L"DisplayName").try_as<TextBlock>()) {
        c.put(text, FE::MaxWidthProperty(), box_value(double(state.pitch() - 6)));
        c.put(text, TextBlock::TextTrimmingProperty(), box_value(TextTrimming::CharacterEllipsis));
    }
    auto icon = find(item, L"LogoContainer");
    auto img = find(item, L"Logo");
    if (icon) {
        c.w(icon, state.iconSize());
        c.h(icon, state.iconSize());
    }
    if (img) {
        c.w(img, state.iconSize());
        c.h(img, state.iconSize());
    }
    if (auto wrapper = find(item, L"DroppedFlickerWorkaroundWrapper")) {
        c.w(wrapper, state.pitch());
        c.h(wrapper, state.row());
    }
}

void Session::styleTile(const FE& item) {
    const double extent = state.tile();
    sizeItem(item, cells);
    auto square = [&](const FE& node) {
        if (!node)
            return;
        cells.w(node, extent);
        cells.h(node, extent);
        cells.put(node, FE::MinWidthProperty(), box_value(0.));
        cells.put(node, FE::MinHeightProperty(), box_value(0.));
    };
    square(item);
    auto wrapper = find(item, L"DroppedFlickerWorkaroundWrapper");
    if (wrapper) {
        square(wrapper);
        cells.put(wrapper, Panel::BackgroundProperty(), tileBrush);
    }
    for (auto name : {L"ContentBorder", L"BackgroundBorder", L"HighContrastBorder"})
        if (auto border = find(item, name).try_as<Border>())
            cells.put(border, Border::CornerRadiusProperty(), box_value(CornerRadius{}));
    auto root = find(item, L"Root");
    if (!root)
        return;
    // Remove the original two-line launcher template's padding at every content level.
    for (auto node = root; node && node != wrapper && node != item; node = parent(node)) {
        square(node);
        cells.put(node, FE::MarginProperty(), box_value(Thickness{}));
        if (auto grid = node.try_as<Grid>())
            cells.put(grid, Grid::PaddingProperty(), box_value(Thickness{}));
        if (auto control = node.try_as<Control>())
            cells.put(control, Control::PaddingProperty(), box_value(Thickness{}));
    }
    auto place = [&](const FE& node, VerticalAlignment vertical, Thickness inset) {
        if (!node)
            return;
        cells.put(node, Grid::RowProperty(), box_value(0));
        cells.put(node, Grid::RowSpanProperty(), box_value(100));
        cells.put(node, FE::MarginProperty(), box_value(inset));
        cells.put(node, FE::VerticalAlignmentProperty(), box_value(vertical));
    };
    place(find(root, L"LogoContainer"), VerticalAlignment::Center, {});
    if (auto hint = find(root, L"FolderHintPlate")) {
        double n = state.iconSize();
        place(hint, VerticalAlignment::Top, {0, double(state.iconTop()), 0, 0});
        cells.put(hint, FE::MaxWidthProperty(), box_value(n));
        cells.put(hint, FE::MaxHeightProperty(), box_value(n));
        cells.w(hint, n);
        cells.h(hint, n);
    }
    auto logos = find(root, L"LogosContainer").try_as<Grid>();
    if (logos) {
        place(logos, VerticalAlignment::Center, {});
        square(logos);
        cells.put(logos, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Center));
        if (auto items = find(logos, L"LogosItemsControl")) {
            // 保留已有文件夹的点击区域，用自绘预览替换系统底板。
            cells.put(logos, Panel::BackgroundProperty(), clearBrush());
            if (auto plate = find(logos, L"FolderPlate")) {
                cells.put(plate, UIElement::OpacityProperty(), box_value(0.));
                cells.put(plate, UIElement::IsHitTestVisibleProperty(), box_value(true));
            }
            // 显示第三行缩略图，点击仍由文件夹接收。
            cells.put(items, UIElement::OpacityProperty(), box_value(0.));
            cells.put(items, UIElement::IsHitTestVisibleProperty(), box_value(false));
            cells.w(items, 60);
            cells.h(items, 60);
            folders.attach(state, logos, items);
        }
    }
    double inset = state.labelInset();
    Thickness margin{inset, 0, inset, double(state.labelBottom())};
    auto caption = find(root, L"DisplayNameAndDownloadIconContainer");
    if (caption) {
        place(caption, VerticalAlignment::Bottom, margin);
        if (!state.showLabels)
            cells.hide(caption);
        cells.put(caption, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Left));
        cells.w(caption, extent - 2 * inset);
    }
    if (auto text = find(root, L"DisplayName").try_as<TextBlock>()) {
        cells.put(text, FE::MarginProperty(), box_value(Thickness{}));
        if (logos) {
            place(text, VerticalAlignment::Bottom, margin);
            if (!state.showLabels)
                cells.hide(text);
        }
        cells.put(text, FE::HorizontalAlignmentProperty(), box_value(HorizontalAlignment::Stretch));
        cells.put(text, FE::MaxWidthProperty(), box_value(extent - 2 * inset));
        cells.put(text, TextBlock::TextAlignmentProperty(), box_value(TextAlignment::Center));
        cells.put(text, TextBlock::TextWrappingProperty(), box_value(TextWrapping::NoWrap));
        cells.put(text, TextBlock::MaxLinesProperty(), box_value(1));
        cells.put(text, TextBlock::FontSizeProperty(), box_value(state.compactLabel() ? 9.5 : 11.5));
    }
}

} // namespace plusmenu::ui
