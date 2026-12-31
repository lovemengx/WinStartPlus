#pragma once
#include "../core/pin-sync.h"
#include "../core/drag-scroll.h"
#include "../core/window-dots.h"
#include "folder-previews.h"
#include "../storage/layout-writer.h"
#include "../platform/window-targets.h"
#include "reorder-motion.h"
#include <winrt/Windows.UI.Xaml.Shapes.h>
namespace plusmenu::ui {
std::filesystem::path pinTarget(const Key& key);
fire_and_forget launchAdmin(HWND controller, Key key, bool inFolder);
// 由宿主 UI 线程持有。对外只开放启动入口，事件通过弱引用回到会话。
class Session : public std::enable_shared_from_this<Session> {
  public:
    void begin(GridView grid);

  private:
    // 会话生命周期与持久化
    HWND controller = FindWindowW(controllerClass, nullptr);
    DispatcherTimer timer;
    event_token tick{};
    Layout state;
    std::unique_ptr<LayoutWriter> writer;
    ULONGLONG catalogRevision{};
    void checkLocalApps();
    static fire_and_forget validateLocal(std::weak_ptr<Session> owner, std::map<Key, LocalApp> apps,
                                         ULONGLONG revision);
    std::filesystem::path path;
    std::vector<std::function<void()>> clean;
    int phase = 0;
    int warmupTicks = 0;
    bool zonesEnabled = false;
    bool firstRun = false;
    bool active = false, preview = false, dirty = true;

    struct Shelf;
    std::shared_ptr<Shelf> shelf;
    struct LocalView {
        Changes nativeVisibility;
        Grid root;
        Image icon;
        TextBlock caption;
        TranslateTransform shift;
        int pixels{};
        Key target;
    };
    Canvas localHost{nullptr};
    std::map<Key, LocalView> shortcutsByKey;
    struct PointerMove {
        FE owner{nullptr};
        Key key;
        LocalApp app;
        ImageSource source{nullptr};
        Point start{}, last{};
        unsigned pointer{};
        Image ghost{nullptr};
        int hover = -1, expanded = -1;
        ULONGLONG since{};
        DragScroll scroll;
    } gesture;
    bool catalogChanged = false;
    void showShelf();
    void dismissShelf(bool discard);
    void refreshShelf();
    void shelfTick(bool visible);
    void drawShortcuts(bool reuse);
    void wirePointer(const FE& source, Key key, LocalApp app, Image icon);
    void movePointer(Point p, bool onTimer = false);
    void finishPointer(bool commit);
    void placeApp(Key key, LocalApp app, ImageSource source, DropTarget dest);
    void launchShortcut(Key key);
    void shortcutCommands(Key key, Point point);
    void placeMenu(MenuFlyout menu, Point point);
    std::vector<Key> folderApps();
    void updateAliases();
    void paintMark(const Grid& host, const Key& target, const Key& layoutKey, bool inFolder, FE cell);
    bool decorateMenu(Windows::Foundation::Collections::IVector<MenuFlyoutItemBase> source, Key key,
                      Key target, bool inFolder);
    // 原生控件和可回滚的属性
    GridView list{nullptr};
    Grid frame{nullptr}, main{nullptr}, headers{nullptr}, panel{nullptr};
    FE pinned{nullptr}, enforcer{nullptr}, morePins{nullptr};
    Grid footer{nullptr}, animation{nullptr};
    StackPanel branding{nullptr}, shortcuts{nullptr};
    int footerWidth = -1, footerLeft = 0, footerRight = 0;
    bool powerOnLeft = false;
    void measureFooter();
    FE versionMark{nullptr};
    TextBlock versionLabel{nullptr}, updateLink{nullptr}, updatePercent{nullptr};
    ProgressBar updateBar{nullptr};
    UINT_PTR footerState = 0;
    int footerSpace = -1;
    void refreshVersion();
    Changes dimensions, cells, general, folder, compact;
    Flyout options{nullptr};
    TextBlock iconReadout{nullptr}, tileReadout{nullptr};
    weak_ref<MenuFlyoutPresenter> lastPopup;
    Key context;
    struct HoverEvents {
        UIElement::PointerEntered_revoker enter;
        UIElement::PointerExited_revoker leave;
        UIElement::PointerPressed_revoker press;
    };
    std::vector<HoverEvents> tileHovers, folderHovers;
    DispatcherTimer hoverTimer;
    FE hoverCell{nullptr};
    Popup tileTip{nullptr};
    void watchTileName(const FE& cell, bool inFolder);
    void hideTileName();
    void showTileName();

    struct AppEvents {
        UIElement::PointerPressed_revoker press;
        UIElement::Tapped_revoker tap;
    };
    std::vector<AppEvents> appClicks, folderClicks;
    void watchAppClicks(const GridView& grid, const FE& cell);
    bool releasePending = false;
    GridView mutedGrid{nullptr};
    Key adminPress;
    struct RunningMark {
        Shapes::Path shape;
        int count = 0;
    };
    std::map<Key, RunningMark> marks, folderMarks;
    void updateMark(const Key& key, RunningMark& mark);
    WindowTargets targets;
    std::map<Key, std::vector<AppWindow>> running;
    static fire_and_forget switchRunning(std::weak_ptr<Session> weak, Key key, WindowTarget target);
    ULONGLONG nextScan = 0;
    std::weak_ptr<WindowTargets> scanning;
    void refreshRunning();
    static fire_and_forget scanWindows(std::weak_ptr<Session> weak, std::shared_ptr<WindowTargets> pins,
                                       bool changed);
    void restoreClick();
    FE adminBadge() const;

    // 系统固定项与本地布局的对应关系
    std::vector<FE> containers;
    std::vector<Key> ids;
    PinSync pinSync;
    std::map<Key, Inspectable> folderModels;

    // 分组标题和整组移动
    std::vector<TextBox> editors;
    TextBox editBox{nullptr};
    int editIndex = -1, pendingEdit = -1;
    int groupGap = -1;
    Point groupPress{};
    Border groupBadge{nullptr}, groupGrip{nullptr};
    unsigned groupPointer = 0;
    std::map<Key, double> offsetBase;
    std::vector<Grid> rows;
    Grid indicator{nullptr};
    int dragGroup = -1;

    // 磁贴排版和渲染
    Canvas overlay{nullptr};
    int columns = 1;
    GridPlan plan;
    std::map<Key, Point> slots;
    std::map<Key, TranslateTransform> offsets;
    ElementTheme tileTheme = ElementTheme::Default;
    SolidColorBrush tileBrush{nullptr};
    unsigned generation = 0;
    FolderPreviews folders;

    // 拖放快照与文件夹过渡
    Key pressed;
    POINT firstPoint{};
    bool dragging = false;
    Key drag;
    Canvas dragSurface{nullptr};
    bool reorderPending = false;
    FolderTransition transition;
    ULONGLONG revealAt = 0;
    struct FolderGrid {
        GridView grid;
        event_token start, stop;
    };
    std::vector<FolderGrid> folderGrids;
    Changes dragVisibility;
    std::map<Key, TranslateTransform> dragOffsets;
    std::map<Key, Canvas> dragTiles;
    ReorderMotion reorder;
    FE activeFolder{nullptr};

    // 窗口尺寸与显示器
    std::vector<Border> edges;
    Key device;
    int side = 0;
    bool resizeChanged = false;
    double dpi = 1;
    Bounds initial{}, screen{};
    ResizeGuard resizeGuard;
    int listInset = 0;
    bool resizingSurface = false;
    POINT cursor{};
    double originalWidth = 0, originalHeight = 0;
    bool narrow = false;

    // 弱引用避免控件与会话互相持有，退出后不再响应旧事件。
    template <class F> auto handler(F action) {
        return [weak = weak_from_this(), action](auto const& sender, auto const& args) noexcept {
            if (auto self = weak.lock(); self && self->active)
                try {
                    action(*self, sender, args);
                } catch (...) {
                    self->fail(to_hresult());
                }
        };
    }

    // 生命周期和配置读写（session.cpp）
    void report(HRESULT hr);
    void saveState();
    void teardown() noexcept;
    void end() noexcept;
    void fail(HRESULT hr) noexcept;
    double menuWidth();
    void setup();

    // 同步系统固定项与控件状态（synchronization.cpp）
    void update();
    bool synchronizePins();

    // 分组标题、命名与整组拖动（groups.cpp）
    void closeEditor(bool commit = false);
    void editor(size_t index);
    void inlineTitle(const Grid& row, size_t index, const std::wstring& title, const TextBlock& text);
    Grid insertionHint();
    void indicate(int y, int h);
    int groupTarget(const PointerRoutedEventArgs& e);
    void previewGroup(const PointerRoutedEventArgs& e);
    void projectGroup(int gap);
    void finishGroup(bool accept);
    void heading(size_t index, int y);

    // 尺寸滑块、文字开关和底栏（appearance.cpp）
    void footerVersion();
    void sizeReadouts();
    void commitSizes();
    void buildOptions();
    void showOptions(ContextRequestedEventArgs e);
    void blankMenu(const Border& zone);

    // 拖放区域与松手处理（drop.cpp）
    void newGroupZone(int x, int y, int width, int height, size_t gap, bool blank = false);
    void newGroup(Key key, size_t gap);
    void dropZone(int x, int y, int w, int h, size_t g, size_t gap, bool blank = false);
    void installDrag();
    void trackDrop();

    // 拖动快照、排序和已有文件夹移出（drag-surface.cpp）
    void previewMove(size_t group, size_t gap);
    void commitDrop();
    void settleFolder();
    void clearDragSurface();
    void beginDragSurface(bool snapshot = false);
    void toggleZones(bool on);
    void followDrag();

    // 窗口边界与紧凑布局（resize.cpp）
    void locate();
    Bounds visible();
    void compactChrome(int width);
    void resize(Bounds b);
    void resizeTiles(int width);
    void dragEdge();
    void addEdge(int mask);

    // 原生文件夹事件与菜单命令（folders.cpp）
    void unwatchFolders();
    void menuCommands();
    void checkFolder();

    // 磁贴样式与图标加载（tiles.cpp）
    static fire_and_forget sharpen(std::weak_ptr<Session> weak, weak_ref<Image> dest, Key key, unsigned token,
                                   int pixels);
    void sizeItem(const FE& item, Changes& c);
    void styleTile(const FE& item);

    // 将网格坐标应用到原生控件（render.cpp）
    void layout(bool localPlacement = false);
    void position();
};
} // namespace plusmenu::ui
