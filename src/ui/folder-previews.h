#pragma once
#include "xaml.h"
namespace plusmenu::ui {
class FolderPreviews {
    struct FolderPreview {
        Grid host;
        FE items;
        Canvas grid;
    };
    std::vector<FolderPreview> previews;

  public:
    const auto& views() const {
        return previews;
    }
    void attach(const Layout& state, const Grid& host, const FE& items) {
        auto grid = makePreview(state);
        previews.push_back({host, items, grid});
        host.Children().Append(grid);
    }
    static Canvas snapshot(const Layout& state, const FE& items) {
        auto grid = makePreview(state);
        syncPreview(items, grid);
        return grid;
    }
    void refresh() const {
        for (const auto& view : previews)
            syncPreview(view.items, view.grid);
    }
    void clearPreviews() noexcept {
        for (auto& view : previews)
            try {
                removeChild(view.host, view.grid);
            } catch (...) {
            }
        previews.clear();
    }

  private:
    static Canvas makePreview(const Layout& state) {
        Canvas grid;
        grid.IsHitTestVisible(false);
        grid.Width(state.tile());
        grid.Height(state.tile());
        span(grid);
        for (int i = 0; i < Layout::folderCapacity; ++i) {
            auto b = state.folderSlot(i);
            Image image;
            image.Width(b.width);
            image.Height(b.height);
            Canvas::SetLeft(image, b.left);
            Canvas::SetTop(image, b.top);
            grid.Children().Append(image);
        }
        return grid;
    }
    static void syncPreview(const FE& items, const Canvas& grid) {
        auto control = items.try_as<ItemsControl>();
        if (!control)
            return;
        // 移出应用后旧容器可能仍在可视树里。只读取当前成员，空槽必须清除旧图。
        auto sourceOf = [](auto&& self, const DependencyObject& node) -> ImageSource {
            if (auto image = node.try_as<Image>())
                return image.Source();
            int count = VisualTreeHelper::GetChildrenCount(node);
            for (int j = 0; j < count; ++j)
                if (auto source = self(self, VisualTreeHelper::GetChild(node, j)))
                    return source;
            return nullptr;
        };
        auto members = control.Items();
        for (unsigned i = 0; i < Layout::folderCapacity; ++i) {
            ImageSource source{nullptr};
            if (i < members.Size()) {
                auto container = control.ContainerFromIndex(i);
                if (container && control.ItemFromContainer(container) == members.GetAt(i))
                    source = sourceOf(sourceOf, container);
            }
            auto image = grid.Children().GetAt(i).as<Image>();
            if (image.Source() != source)
                image.Source(source);
        }
    }
};
} // namespace plusmenu::ui
