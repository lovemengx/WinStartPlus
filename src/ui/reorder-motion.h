#pragma once
#include "xaml.h"
namespace plusmenu::ui {
// 只保存本次移动涉及的变换，取消时按原坐标恢复。
class ReorderMotion {
    Border placeholder{nullptr};
    DispatcherTimer motion;
    struct Slide {
        TranslateTransform transform;
        double x, y, dx, dy;
    };
    std::vector<Slide> slides;
    ULONGLONG motionStart = 0;
    int motionGroup = -1, motionGap = -1;

  public:
    void onTick(const Windows::Foundation::EventHandler<Inspectable>& callback) {
        motion.Interval(std::chrono::milliseconds(16));
        motion.Tick(callback);
    }
    bool active() const {
        return motionGroup >= 0;
    }
    bool matches(size_t group, size_t gap) const {
        return motionGroup == int(group) && motionGap == int(gap);
    }
    bool isMarker(const Border& border) const {
        return border == placeholder;
    }

    void mount(const Canvas& overlay, int size) {
        placeholder = Border();
        placeholder.Width(size);
        placeholder.Height(size);
        placeholder.IsHitTestVisible(false);
        auto accent = Windows::UI::ViewManagement::UISettings().GetColorValue(
            Windows::UI::ViewManagement::UIColorType::Accent);
        placeholder.BorderBrush(SolidColorBrush(accent));
        placeholder.BorderThickness({2, 2, 2, 2});
        accent.A = 42;
        placeholder.Background(SolidColorBrush(accent));
        placeholder.Visibility(Visibility::Collapsed);
        overlay.Children().Append(placeholder);
    }

    void show(size_t group, size_t gap, const GridPlan::Preview& projection,
              const std::map<Key, TranslateTransform>& dragOffsets, const std::map<Key, Point>& slots) {
        const auto& marker = projection.marker;
        if (!marker.width)
            return;
        motionGroup = int(group);
        motionGap = int(gap);
        placeholder.Width(marker.width);
        placeholder.Height(marker.height);
        Canvas::SetLeft(placeholder, marker.left);
        Canvas::SetTop(placeholder, marker.top);
        for (const auto& [key, slot] : projection.neighbors) {
            if (!dragOffsets.contains(key) || !slots.contains(key))
                continue;
            auto delta = dragOffsets.at(key);
            auto old = slots.at(key);
            if (slot.left != old.X || slot.top != old.Y)
                slides.push_back({delta, delta.X(), delta.Y(), slot.left - old.X, slot.top - old.Y});
        }
        play();
    }

    void stopMotion(bool restore = true) {
        if (motionGroup < 0)
            return;
        motion.Stop();
        if (restore) {
            for (auto& a : slides) {
                a.transform.X(a.x);
                a.transform.Y(a.y);
            }
        }
        slides.clear();
        placeholder.Visibility(Visibility::Collapsed);
        motionGroup = motionGap = -1;
    }
    void animate() {
        if (motionGroup < 0)
            return;
        double t = std::min(1., double(GetTickCount64() - motionStart) / 160.);
        double f = 1. - (1. - t) * (1. - t) * (1. - t);
        for (auto& a : slides) {
            a.transform.X(a.x + f * a.dx);
            a.transform.Y(a.y + f * a.dy);
        }
        placeholder.Opacity(.25 + .75 * f);
        if (t >= 1.)
            motion.Stop();
    }

  private:
    void play() {
        placeholder.Visibility(Visibility::Visible);
        motionStart = GetTickCount64();
        if (Windows::UI::ViewManagement::UISettings().AnimationsEnabled())
            motion.Start();
        else
            motionStart -= 160;
        animate();
    }
};
} // namespace plusmenu::ui
