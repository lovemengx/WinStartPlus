#pragma once
#include "../identity.h"
#include "../mark.h"
#undef GetCurrentTime
#include <ocidl.h>
#include <xamlom.h>
#include <shlobj.h>
#undef GetObject
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/Windows.UI.Xaml.Markup.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <functional>
#include <memory>
#include <thread>
#include <cmath>
#include "../core/grid.h"
#include <filesystem>

namespace plusmenu::ui {
using namespace winrt;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Xaml::Controls;
using namespace Windows::UI::Xaml::Controls::Primitives;
using namespace Windows::UI::Xaml::Media;
using namespace Windows::UI::Xaml::Input;
using namespace Windows::UI::Xaml::Automation;
using namespace Windows::UI::Core;
using Windows::ApplicationModel::DataTransfer::DataPackageOperation;
using Inspectable = Windows::Foundation::IInspectable;
using FE = FrameworkElement;
using Point = Windows::Foundation::Point;
inline HMODULE module{};
inline const wchar_t* tr(const wchar_t* zh, const wchar_t* en) {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE ? zh : en;
}
inline FE find(const DependencyObject& obj, std::wstring_view name, int depth = 32) {
    if (!obj || !depth)
        return nullptr;
    if (auto e = obj.try_as<FE>(); e && e.Name() == name)
        return e;
    for (int i = 0; i < VisualTreeHelper::GetChildrenCount(obj); i++)
        if (auto e = find(VisualTreeHelper::GetChild(obj, i), name, depth - 1))
            return e;
    return nullptr;
}
inline FE parent(const DependencyObject& child) {
    return VisualTreeHelper::GetParent(child).try_as<FE>();
}
inline Point origin(const FE& e, const FE& relative) {
    return e.TransformToVisual(relative).TransformPoint({0, 0});
}
inline void removeChild(const Panel& p, const UIElement& e) {
    unsigned i = 0;
    if (p && e && p.Children().IndexOf(e, i))
        p.Children().RemoveAt(i);
}
inline auto clearBrush() {
    return SolidColorBrush(Windows::UI::Colors::Transparent());
}
inline void span(const FE& e) {
    Grid::SetColumnSpan(e, 100);
    Grid::SetRowSpan(e, 100);
}
// 记录控件原值，退出时仅回滚本次会话仍拥有的属性。
struct Changes {
    struct Change {
        DependencyObject obj;
        DependencyProperty prop;
        Inspectable before, value;
    };
    std::vector<Change> changes;
    std::vector<std::pair<Panel, UIElement>> additions;
    void append(const Panel& host, const UIElement& child) {
        additions.emplace_back(host, child);
        host.Children().Append(child);
    }
    void put(const DependencyObject& e, const DependencyProperty& p, const Inspectable& v) {
        if (!e)
            return;
        if (std::none_of(changes.begin(), changes.end(), [&](auto& a) { return a.obj == e && a.prop == p; }))
            changes.push_back({e, p, e.ReadLocalValue(p), e.GetValue(p)});
        e.SetValue(p, v);
    }
    void w(const FE& e, double n) {
        if (e && e.Width() != n)
            put(e, FE::WidthProperty(), box_value(n));
    }
    void h(const FE& e, double n) {
        if (e && e.Height() != n)
            put(e, FE::HeightProperty(), box_value(n));
    }
    void hide(const FE& e) {
        if (e && e.Visibility() != Visibility::Collapsed)
            put(e, UIElement::VisibilityProperty(), box_value(Visibility::Collapsed));
    }
    void restore() noexcept {
        for (auto& [host, child] : additions)
            try {
                removeChild(host, child);
            } catch (...) {
            }
        additions.clear();
        for (auto i = changes.rbegin(); i != changes.rend(); ++i)
            try {
                if (i->before == DependencyProperty::UnsetValue())
                    i->obj.ClearValue(i->prop);
                else
                    i->obj.SetValue(i->prop, i->before);
            } catch (...) {
                try {
                    i->obj.SetValue(i->prop, i->value);
                } catch (...) {
                }
            }
        changes.clear();
    }
};

} // namespace plusmenu::ui
