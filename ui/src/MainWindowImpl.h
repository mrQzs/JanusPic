#pragma once

#include "janus/ui/MainWindow.h"
#include "ProgressDialog.h"
#include "janus/core/ApngDecoder.h"
#include "janus/core/DisplayColor.h"
#include "janus/core/EditorSession.h"
#include "janus/core/ImageMetadata.h"
#include "janus/plugin/ThemeTypes.h"
#include "janus/ui/DailyToolbarLayout.h"
#include "janus/ui/UsageModes.h"

#include <QColor>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QMetaObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QScopedValueRollback>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

class QAbstractButton;
class QAction;
class QComboBox;
class QDialog;
class QDockWidget;
class QFileInfo;
#include "UpdateInstaller.h"

class QFileSystemWatcher;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListView;
class QMenu;
class QPushButton;
class QSlider;
class QStyledItemDelegate;
class QTimer;
class QToolBar;
class QToolButton;
class QWidget;
class QWindow;

namespace janus::core   { class IDocumentSession; struct EditRecord; struct EditStep; struct RawDevelopParams; class RecentFiles; }
namespace janus::plugin { class IThemeService; }

namespace janus::ui {

class AnimPlaybackController;
class BookInfoCard;
class BrandBadge;
class CanvasBanner;
class CanvasToast;
class CommandPalette;
class CompareBar;
class CompareWindow;
class CullStore;
class DockToggleHandle;
class DualPageWindow;
class DuplicateCleanerWindow;
class ScreenshotLibraryWindow;
class EditHistory;
class EditHistoryPanel;
class FindBar;
class FloatToolbar;
class FullScreenBar;
class GestureMap;
class GpuGradingPreviewService;
class ImageEditUiService;
class ImageView;
class JanusStatusBar;
class MetalBarDecor;
class NavEdgeArrow;
class PagePill;
struct PaletteCommand;
class PixelResidencyController;
class PlaybackBar;
class PluginHubWindow;
class RatingStars;
class SegmentedControl;
class SlideshowWindow;
class StateView;
class TaskCard;
class ThumbSizeSelector;
class ThumbnailModel;
class ThumbnailStripUiService;
struct ToolbarEditorSpec;
class UpdateChecker;
class UpdateDialog;
class UpdateInstaller;
struct UpdateRelease;
class UrlImageFetcher;
class UrlOpenDialog;
class ViewerTabBar;
class ViewerTabModel;
class WindowControls;
class WindowTitleDragController;
class WindowsFileExplorerController;
struct WindowsFileExplorerResult;
class WindowsLockScreenController;
struct WindowsLockScreenResult;
class WindowsShareController;
enum class WallpaperStyle : int;

namespace mw_detail {

constexpr int kWindowStateVersion = 1;
constexpr auto kWindowGeometryKey = "ui/windowGeometry";
constexpr auto kWindowGeometryPolicyKey = "ui/windowGeometryPolicy";
constexpr auto kWindowStateKey = "ui/windowState";
constexpr auto kLastDocumentKey = "session/lastDocument";
constexpr auto kLastZoomKey = "session/lastZoom";
constexpr auto kLastRotationKey = "session/lastRotation";
constexpr auto kLastFlipHKey = "session/lastFlipH";
constexpr auto kLastFlipVKey = "session/lastFlipV";
constexpr auto kOpenTabsKey  = "session/openTabs";
constexpr int kThumbSizeDefault = 96;
constexpr int kThumbSizeMin     = 32;
constexpr int kThumbSizeMax     = 256;
constexpr auto kThumbSizeKey    = "ui/thumbnailSize";
constexpr auto kHudEnabledKey   = "ui/hudEnabled";
constexpr int  kRecentMenuMax   = 12;   // 最近文件子菜单最多直显条数（更多见浏览历史）

template<class Work>
auto restorePixelLease(QWidget* window, const QString& fileName, Work work)
    -> std::optional<decltype(work(static_cast<const std::atomic_bool*>(nullptr)))> {
    using Result = decltype(work(static_cast<const std::atomic_bool*>(nullptr)));
    const QPointer<QWidget> owner(window);
    const auto canceled = std::make_shared<std::atomic_bool>(false);
    QEventLoop loop;
    QFutureWatcher<Result> watcher; // No parent: destroying the window must not delete stack objects.
    // B3-15:没有字节级进度来源 → 不确定型;正文只写文件名(设计的用途说明不放,规则 6)。
    QPointer<janus::ui::ProgressDialog> progress = new janus::ui::ProgressDialog(
        qtTrId("恢复完整像素"), qtTrId("正在恢复完整像素"), window);
    progress->setObjectName(QStringLiteral("exactPixelRestoreProgress"));
    progress->setSub(fileName);
    progress->setMinimumDuration(150);
    QObject::connect(progress, &janus::ui::ProgressDialog::canceled, &loop, [&] {
        canceled->store(true, std::memory_order_relaxed);
        loop.quit();
    });
    QObject::connect(window, &QObject::destroyed, &loop, [&] {
        canceled->store(true, std::memory_order_relaxed);
        loop.quit();
    });
    QObject::connect(&watcher, &QFutureWatcher<Result>::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run([work = std::move(work), canceled] {
        return work(canceled.get());
    }));
    // Dispatch completion through the event loop, even for a tiny file; queued
    // close/cancel/navigation events can invalidate the operation before commit.
    loop.exec();
    if (progress) delete progress.data();
    if (!owner || canceled->load(std::memory_order_relaxed) || !watcher.isFinished()) {
        canceled->store(true, std::memory_order_relaxed);
        return std::nullopt;
    }
    try { return watcher.result(); }
    catch (...) { return std::nullopt; }
}

QList<QRect> availableScreenGeometries();
QSize documentPixelSize(janus::core::IDocumentSession* document);

struct QuickEditTool {
    const char* commandId;
    const char* pluginId;
    const char* title;
    const char* icon;
    int         group = -1;   // B6-01:修图与创作模式的分组(-1 = 不分组)
};
constexpr QuickEditTool kQuickEditTools[] = {
    {"com.janus.geometry.crop-rotate", "com.janus.geometry", QT_TRID_NOOP("裁剪…"), "crop"},
    {"com.janus.resize.dialog", "com.janus.resize", QT_TRID_NOOP("调整尺寸…"), "resize"},
    {"com.janus.annotation.workbench", "com.janus.annotation", QT_TRID_NOOP("标注…"), "annotate"},
    {"com.janus.mosaic.workbench", "com.janus.mosaic", QT_TRID_NOOP("马赛克…"), "mosaic"},
    {"com.janus.ocr.extract", "com.janus.ocr", QT_TRID_NOOP("提取文字（OCR）…"), "type"},
};
// B6-01 / M4「修图与创作」:编辑菜单展开为三组(基础调整 · 效果与叠加 · AI 修图)。
constexpr QuickEditTool kCreateEditTools[] = {
    {"com.janus.geometry.crop-rotate", "com.janus.geometry", QT_TRID_NOOP("裁剪 / 旋转…"), "crop", 0},
    {"com.janus.resize.dialog", "com.janus.resize", QT_TRID_NOOP("调整尺寸…"), "resize", 0},
    {"com.janus.color-adjust.dialog", "com.janus.color-adjust", QT_TRID_NOOP("调色…"), "adjust", 0},
    {"com.janus.auto-enhance.retinex", "com.janus.auto-enhance", QT_TRID_NOOP("自动增强"), "enhance", 0},
    {"com.janus.filters.dialog", "com.janus.filters", QT_TRID_NOOP("滤镜库…"), "filter", 0},
    {"com.janus.redeye.fix", "com.janus.redeye", QT_TRID_NOOP("红眼消除…"), "redeye", 0},
    {"com.janus.annotation.workbench", "com.janus.annotation", QT_TRID_NOOP("标注…"), "annotate", 1},
    {"com.janus.mosaic.workbench", "com.janus.mosaic", QT_TRID_NOOP("马赛克…"), "mosaic", 1},
    {"com.janus.watermark.dialog", "com.janus.watermark", QT_TRID_NOOP("添加水印…"), "watermark", 1},
    {"com.janus.frame.dialog", "com.janus.frame", QT_TRID_NOOP("加边框…"), "border", 1},
    {"com.janus.collage.create", "com.janus.collage", QT_TRID_NOOP("图片拼接…"), "collage", 1},
    {"com.janus.palette.extract", "com.janus.palette", QT_TRID_NOOP("调色板提取…"), "palette", 1},
    {"com.janus.ai-matting.remove-background", "com.janus.ai-matting", QT_TRID_NOOP("抠图 / 移除背景…"), "ai", 2},
    {"com.janus.ai-upscale.dialog", "com.janus.ai-upscale", QT_TRID_NOOP("AI 超分辨率…"), "ai", 2},
    {"com.janus.ai-inpaint.dialog", "com.janus.ai-inpaint", QT_TRID_NOOP("AI 消除…"), "ai", 2},
};
struct QuickEditGroup { const char* title; const char* icon; };
constexpr QuickEditGroup kCreateEditGroups[] = {
    {QT_TRID_NOOP("基础调整"), "adjust"},
    {QT_TRID_NOOP("效果与叠加"), "stack"},
    {QT_TRID_NOOP("AI 修图"), "ai"},
};

inline std::span<const QuickEditTool> quickEditTools(janus::ui::UsageMode mode) {
    if (mode == janus::ui::UsageMode::Create) return kCreateEditTools;
    return kQuickEditTools;
}

QStyledItemDelegate* createThumbnailDelegate(QObject* parent);
void retintThumbnailDelegate(QStyledItemDelegate* delegate, janus::plugin::IThemeService* theme);
void setThumbnailDelegateSize(QStyledItemDelegate* delegate, int px);
int thumbnailDelegateSize(const QStyledItemDelegate* delegate, int fallback);

}  // namespace mw_detail

struct DocumentActionSnapshot {
    bool hasDocument = false;
    bool hasPage = false;
    bool inArchive = false;
    bool losslessMetadata = false;
    bool revealInFlight = false;
    bool lockScreenInFlight = false;

    bool active() const noexcept { return hasDocument && hasPage; }
    bool writableFile() const noexcept { return active() && !inArchive; }
    bool canEditMetadata() const noexcept { return writableFile() && losslessMetadata; }
    bool canRevealInExplorer() const noexcept { return active() && !revealInFlight; }
    bool canSetLockScreen() const noexcept { return active() && !lockScreenInFlight; }
};

struct DocumentActionStateBinder {
    QAction* propertiesAct = nullptr;
    QAction* safeSaveAct = nullptr;
    QAction* metadataPrivacyAct = nullptr;
    QMenu*   quickSaveMenu = nullptr;
    QAction* printAct = nullptr;
    QAction* shareAct = nullptr;
    QAction* openWithAct = nullptr;
    QAction* revealInExplorerAct = nullptr;
    QAction* deleteAct = nullptr;
    QAction* renameAct = nullptr;
    QAction* copyToAct = nullptr;
    QAction* moveToAct = nullptr;
    QAction* copyImageAct = nullptr;
    QAction* copyFileAct = nullptr;
    QMenu*   wallpaperMenu = nullptr;
    QAction* lockScreenAct = nullptr;

    void apply(const DocumentActionSnapshot& snap) const;
};

struct MainWindow::Impl {
    Impl(MainWindow* qPtr,
         janus::core::ICoreContext* ctx,
         janus::plugin::IPluginManager* pluginManager);
    ~Impl();

    void installHostServices();
    void uninstallHostServices();

    MainWindow* q = nullptr;

    // step 为空 = 旧式整图替换,在编辑记录里记成一个名叫「编辑」的像素步骤。
    bool applyEditorImage(const QImage& image, const janus::core::EditorVersion& expected,
                          const janus::core::EditStep* step = nullptr);
    quint64 currentEditorStateId() const;
    // B7-T4 重开时套用上次的编辑;userRequested = 用户点了提示里的「恢复」(不再看自动套用开关)。
    void restoreEditRecord(const janus::core::EditRecord& record, bool userRequested = false);
    void onRawDevelop();   // B7-T5 RAW 显影
    // 按参数做全尺寸显影,换成新底图后把 steps 叠回去;fromRecord = 重开时按记录套用(不再询问)。
    void developDocument(const janus::core::RawDevelopParams& params,
                         const QVector<janus::core::EditStep>& steps, bool fromRecord);
    void refreshRawDevelopAction();
    void noteSavedTo(const QString& path);                           // 写回原图 → 旧编辑记录作废
    // B7-T4 编辑记录面板:显示 / 刷新 / 摆放;对第 index 步的调整、停用、删除、复原到原图。
    void showEditHistoryPanel(bool show);
    void refreshEditHistoryPanel();
    void placeEditHistoryPanel();
    void adjustEditStep(int index);
    void toggleEditStep(int index);
    void deleteEditStep(int index);
    bool confirmDropRasterSteps(const QVector<janus::core::EditStep>& steps, int index);
    void commitEditSteps(const QVector<janus::core::EditStep>& steps);
    QImage editorOriginalImage() const;
    JANUS_UI_API bool confirmLeaveEditedImage(const QString& targetName = {});
    bool saveCurrentCopy();
    bool beginUpdateInstall();
    void finishUpdateInstall(bool launched);
    UpdateDialog* updateDialog();                        // B11-04 在线更新面板(非模态,复用一个)
    void showLaunchModeHint();
    void showUpdateFound(const UpdateRelease& release);
    void startUpdateDownload();
    void startSilentUpdateStage(const UpdateRelease& release);
    void presentSeamlessUpdatePill(const StagedSeamlessUpdate& plan);
    void requestSeamlessUpdateRestart();
    bool moveEditorHistory(bool redo);
    JANUS_UI_API void refreshUndoActions();                   // 片U1:撤销/重做可用态联动
    JANUS_UI_API void configurePixelResidency(qint64 minimumSourceBytes = 64LL * 1024 * 1024,
                                              int idleDelayMs = 600,
                                              qint64 activeResidentBudgetBytes = -1);
    qint64 defaultActiveResidentBudgetBytes() const;
    bool pixelResidencyEligible() const;
    JANUS_UI_API void updatePixelResidency();
    // F18 片3c:APNG 异步解码单槽状态机(设计 §3.1)。世代失效点
    // (opened/loading/closed/error/编辑冻结)自增计数并调 invalidate
    // (取消 active+清 pending);startApngDecode 在 active 在飞时置
    // latest-wins pending,否则起飞;完成回调按世代+文件快照复核后安装。
    // 请求快照在 startApngDecode 时一次捕获(六审中1:pending 若延后到
    // 排水时才捕获 (size,mtime),外部改写文件会使「首帧与动画同版本」失守)。
    struct ApngRequest {
        QString   path;
        qint64    size = -1;
        QDateTime mtime;
        janus::core::EditorVersion version;
    };
    void startApngDecode(const QString& path);
    void launchApngTask(const ApngRequest& req);
    void invalidateApngCandidate();
    void updatePageUi();                         // T8.2:翻页动作启停+状态栏页段
    void refreshBookInfo();                      // B8-04:压缩包停在封面时的书册信息卡
    void refreshLongImageUi();                   // B8-05:长图缩放胶囊 / 位置读数 / 首次提示
    void showLongImageHint(const QString& html);
    void refreshProFormatBar();                  // B3-T2:PSD/PSB 合成预览与 EXR 通道/曝光浮条
    void applyExrPreviewControls();
    void refreshDisplayColorProfile();           // B3-T1:按当前窗口所在屏幕探测 ICC 配置
    void applyDisplayColorConfig();              // B3-T1:读取 ui/display/* 并更新画布与状态栏
    void updateColorStatusSegment();             // B3-T1:状态栏只读色彩/HDR 段
    void openNextSiblingOf(const QString& path); // B8-04:压缩包错误页「跳到下一个」
    // T9.2:目录扫描窗口的多图入口排队(放映/对比/双页/打印)——扫描中
    // 记 pending,scanCompleted/opened(文档有效态)统一执行。
    bool deferIfScanning(std::function<void()> retry);
    void drainPendingScanActions();
    void prefetchNeighbors();                    // T9.2:邻居预读(opened/完成事件两挂点)
    void refreshBeforeAfterAction();             // 片F5:前后对比可用/勾选态联动(并入 refreshUndoActions)
    struct CachedDocMeta {
        qint64 size = -1;
        qint64 mtimeMs = -1;
        janus::core::ImageMetadata meta;
        bool losslessMetadata = false;
    };
    CachedDocMeta resolveDocumentMeta(const QString& path);
    void scheduleConfigSync();
    void flushConfigSync();
    DocumentActionStateBinder documentActionBinder() const;
    DocumentActionSnapshot currentDocumentActionSnapshot(
        bool hasPage, bool inArchive, const QString& path,
        std::optional<bool> knownLossless = std::nullopt) const;
    void applyDocumentActionState(const DocumentActionSnapshot& snap);
    void buildMenus();
    void setupMenuBarChrome();
    void syncMacTitleBarText();
    void createTopLevelMenus();
    void populateSettingsAndEditMenus();
    void populatePluginAnchorMenus();
    void populateFileMenu();
    void populateViewMenu();
    void populateHelpMenu();
    void buildTabBar();                   // F45: compact multi-tab strip below quickBar
    void ensureTabBar();                  // F45: lazy QToolBar + ViewerTabBar on count > 1
    void syncTabBarUi();                  // F45: sync titles/tooltips/visibility/actions
    void captureActiveTabState(bool stashEditor);
    void restoreActiveTabState();
    void activateTab(int index);
    bool closeTabAt(int index);
    bool confirmDiscardBackgroundTab(int index);
    void closeOtherTabs(int keepIndex);
    void closeTabsToRight(int pivotIndex);
    void switchToTabNumber(int oneBased);
    QWidget* buildQuickBar();         // 菜单栏右角高频动作条(对齐设计稿 .qbar）
    QToolBar* createQuickBarShell();
    QMenu* populateQuickBarModeMenu(QToolBar* bar, QString* outActiveCustomId);
    void populateQuickBarCoreItems(QToolBar* bar, bool dailyLayout, const QString& activeCustomId);
    void populateQuickBarEditMenu(QToolBar* bar);
    void populateQuickBarMoreMenu(QToolBar* bar);
    void restoreDailyLayout();
    // 使用模式(设计稿 B2-01 / B2-03 / B2-09):切换只重建主工具栏的专属工具段,
    // 不重开图片、不动编辑会话与后台任务、不改主题与快捷键(文档 03 §6.3)。
    void setUsageMode(UsageMode mode);
    // 用户从模式菜单 / 命令面板主动切换(B2-10):切完在画布底部提示「已切换到…  撤销」。
    void switchUsageMode(UsageMode mode);
    void setCustomUsageMode(const QString& id);
    void switchCustomUsageMode(const QString& id);
    void promptCreateCustomUsageMode();
    void promptRenameCustomUsageMode();
    void retintCanvasToast();
    void retintThumbDelegate();   // B3-09 缩略格配色
    QString currentFileName() const;   // 当前文档文件名(进度窗副行)
    void rebuildQuickBar();
    void buildModeTools(QToolBar* bar);
    void bindModeToolProxy(QAction* p, const char* action, const char* command, bool dynamicText);
    QMenu* buildModeToolMemberMenu(const ModeTool& tool, QWidget* parent);
    void addSingleModeTool(QToolBar* bar, const ModeTool& tool);
    void addGroupModeTool(QToolBar* bar, int position, const QList<const ModeTool*>& members);
    void refreshModeTools();          // 专属工具随目标动作 / 插件命令的有无与启用态同步
    void updateModeToolOverflow();    // 宽度不足时从后往前收进「更多」(编辑、更多不参与)
    void triggerModeTool(QAction* proxy);
    QAction* modeToolTarget(const QAction* proxy) const;
    QList<QAction*> modeContextActions() const;   // 画布右键的模式动作(已注册的才列)
    // 模式专属工具需要的命令(漫画与长图 / 整理与选片,B2 切片 B)。
    void onOpenBook();                // 打开书册:打开对话框默认压缩包过滤
    void toggleReadDirection();       // 双页阅读方向 左→右 / 右→左(dualPage/direction)
    void onGoToPage();                // 跳到第 N 张(文件夹或压缩包内)
    void setCurrentRating(int rating);   // 0 清除,1–5 星(CullStore,压缩包内不可评)
    void refreshReaderActions();      // 方向 / 封面 / 页码 / 评分随文档与配置同步
    void refreshDailyActions();
    void refreshQuickEditActions();   // 右键/工具栏共用的编辑入口及插件可用态
    void openQuickEditToolManager(const QString& pluginId);
    void openDailyToolbarLayoutEditor();
    void applyDailyToolbarLayout(const DailyToolbarLayout& layout);
    void applyModeToolbarLayout(UsageMode mode, const DailyToolbarLayout& layout);
    void applyCustomModeToolbarLayout(const QString& customId, const DailyToolbarLayout& layout);
    ToolbarEditorSpec modeToolbarEditorSpec(UsageMode mode) const;   // B2-06 模式工具栏的编辑范围
    ToolbarEditorSpec customModeToolbarEditorSpec(const CustomUsageMode& custom) const;
    void toggleThemeMode();           // 切换深/浅主题（qbar 主题键）
    enum class ThemeChoice { Mode, Light, Dark, System };
    void setThemeChoice(ThemeChoice choice);   // 视图 ▸ 主题;手选颜色即退出跟随模式 / 系统
    bool themeFollowsUsageMode() const;        // 默认开;手选主题或跟随系统后关
    void applyUsageModeTheme();                // 跟随模式时:看图组绿白,动手组红黑
    void syncThemeMenu();             // 主题子菜单勾选随配置与当前主题
    void retintQuickBar();           // 按当前主题色重渲 qbar 矢量图标
    // 品牌色金属栏(B2-12 / B3-10):按当前主题给标题栏、状态栏、窗控、徽标着色。
    void applyChromeTheme();
    void syncWindowControlsHeight();   // 窗控与菜单项同高(同一中线)
    janus::plugin::ThemeMode chromeThemeMode() const;
    void retintFloatToolbar();        // 按当前主题令牌给悬浮工具栏喂色
    void refreshFloatToolbar();       // 集中显隐:勾选 && 有图 && 非全屏
    void retintDockToggle();          // 片2:坞折叠手柄随主题令牌换肤(+S-MAIN 浏览入口图标)
    void refreshDockToggle();         // 片2:手柄位置/箭头/显隐跟随坞与全屏态
    // 缩略图栏收起后:指针停到手柄上临时浮出(盖在画布上,不挤画布),移开收回。
    void showThumbPeek();
    void hideThumbPeek();
    void placeThumbPeek();
    bool thumbPeekShouldStay() const;
    void updateDockControlsMetrics(); // S-MAIN 复核修正(低2):控制条边距字高派生重算
    void retintNavArrows();           // 边缘导航箭头底盘随主题令牌换肤
    void retintFullScreenBar();       // B2-08 全屏控制条:浮层配色,页码强调色随主题
    void notify(const QString& text);         // B3-10 状态栏临时消息(✓ 加粗,约 2 秒)
    void setStatusInfo(const QString& text);  // B3-10 状态栏常驻信息行
    void shareFile(const QString& path);      // Windows 分享面板(失败弹提示)
    void showPickCard(bool copied);           // B3-04 取色卡片(悬停读数 / 已复制)
    void refreshNavArrows();          // 箭头显隐(有图)+骑 viewport 左右缘居中
    void retintCompareBar();          // 片F6b:按主题令牌给对比控制条面板喂色
    void refreshCompareBar();         // 片F6b:对比激活时显控制条并同步控件(compareChanged 驱动)
    void refreshPlaybackBar();        // F18 片3:playbar 显隐+全量同步(animationChanged 驱动)
    void exportCurrentAnimFrame();    // F18 片3:导出当前帧(暂停取所见,SafeSaver)
    void setupFramelessWindow();      // 无边框 + DWM 阴影(Windows)
    void installCsdEdgeFilters();     // 非 Windows CSD 8px 边缘缩放拦截
    bool isInTitleBar(const QPoint& globalLogical) const;   // NC 命中:是否标题栏可拖区
    void buildPaletteCommands();      // 实时遍历菜单栏 → 填充命令面板
    QList<PaletteCommand> paletteCommands();             // 面板与设置无结果说明共用的命令清单
    QString settingsCommandHint(const QString& query);   // B10-10:设置搜不到时,查询词对应的功能在哪
    void buildFindBar();              // 构建文件名搜索栏（默认隐藏）
    void placeFindBar();              // 查找栏贴到画布顶边(画布移动 / 缩放时跟随)
    void applyNameSearch();           // 把搜索栏内容/模式套到 navigator 过滤
    void updateFindCount();           // 刷新 "N/M" 匹配计数标签
    void wireBusSubscriptions();
    void onTaskProgress(const QVariantMap& payload);   // B2-10:后台任务进度 → 任务卡 / 状态栏
    void wireCommandRegistry();
    void flushPendingCommands();
    QLabel* ensureHudLabel();
    PlaybackBar* ensurePlaybackBar();
    CanvasToast* ensureModeToast();
    TaskCard* ensureTaskCard();
    CanvasToast* ensureEditRecordToast();
    CanvasToast* ensureCaptureToast();
    CanvasToast* ensureEditToast();
    CanvasBanner* ensureSourceBanner();
    PagePill* ensurePagePill();
    BookInfoCard* ensureBookInfo();
    void ensureLongImageUi();
    void trimThumbnailsToViewport();
    // B2:放映指定列表(onSlideshow 与 slideshow.requested 事件共用;
    // 已在放映时关旧开新,尊重新请求的列表)。
    void startSlideshow(const QStringList& paths, int startIndex);
    // setCurrent + openCurrent。五轮确认修正(低):knownDirIntent=调用方
    // 权威声明目标是目录(文件夹选择器)——目录在入口 stat 前消失时意图
    // 不再被误推断为文件。
    void openPath(const QString& path, bool knownDirIntent = false, bool leaveConfirmed = false);
    void openCurrent(bool leaveConfirmed = false); // open navigator()->currentPath()
    // 片F3:拖放/粘贴共用落地入口——目录建浏览上下文开首图,文件直开。
    void openIncomingTarget(const QString& localPath);
    bool pasteImageData(const QImage& image);   // 片F3:剪贴板位图→临时PNG→openPath
    void refreshPasteAction();                  // 片F3:粘贴可用态随剪贴板联动
    // F11:网络 URL 直接打开。校验协议(http/https/file)后惰性起 UrlImageFetcher
    // 下载→fetched 接 openPath、failed 走状态栏。返回是否实际发起抓取。
    // Q_INVOKABLE 供测试经 moc 反射直调(绕开输入框),url 为字符串(先例
    // copyCurrentTo 的 QString 缝,免在头文件引入 QUrl)。
    void setWallpaperWithStyle(WallpaperStyle style);   // 片F4:显示帧→壁纸
    // 片F2b:复制/移动执行体。菜单槽弹目录框后转调;Q_INVOKABLE 供测试经
    // moc 反射直调(绕开原生目录选择对话框)。返回是否已接受操作；
    // 移动遇到短暂文件占用时可在定时重试完成前返回 true。
    void runTransferDialog(bool move);   // B2-11:复制 / 移动对话框(最近目标)
    // 同名冲突解析(P10 语义):返回最终目标路径,空串=取消。选「覆盖」时
    // 置 *overwrite=true,由调用方走「备份让位→执行→成功删备份/失败还原」,
    // 本函数不动盘面(Codex 高危项:预删目标会在后续失败时丢数据)。
    QString resolveTransferTarget(const QString& dirPath, const QFileInfo& srcInfo,
                                  bool move, bool* overwrite);
    bool guardTransferDir(const QString& dirPath, const QFileInfo& srcInfo,
                          const QString& opTitle);   // 目录存在/非源目录守卫
    void updateStatus();
    void refreshZoomReadouts();
    void rebuildRecentMenu();
    void openInfoManager(int initialPage);   // 信息与管理对话框：0=属性 1=历史 2=插件
    void applyMemoryBudgetFromConfig();
    void applyOverlayFromConfig();
    void restoreWindowSession();
    bool restoreLastDocument();
    // P25 界面字号缩放:进程级 QApplication 字体(基准首次记录防累乘)+
    // 驱动主题服务按 config 重生成全局 QSS(其 font-size 否则钉死字号)。
    void applyFontScale(int percent);
    void saveWindowSession();
    void saveCurrentViewState();   // 持久化当前 ImageView 的缩放/旋转/翻转
    void clearThumbnails();
    void syncThumbnails();
    // F14 片6:驻留收敛/恢复(设计 T7 policy:可再生缓存清、用户状态留、
    // 周期活动停;m_resident 幂等护)。enter 由 closeEvent 决策后调,
    // leave 经 leaveResidencyAndShow。
    void enterResidency();
    void applyCacheBudgetFromConfig();   // 恢复 perf 预算(与设置页同口径)
    // F35 片5:鼠标手势装配(设计 T6/T7)。
    void applyGestureConfig();           // 读 ui/gestures/* → view 注入 + inset
    void dispatchGestureAction(const QString& actionId);   // id→槽/守卫映射
    void closeCurrentDocumentGuarded();  // doc open 才关(二审中2)
    void refreshCurrentDocumentGuarded();// invalidate+close+open;archive no-op
    void updateGestureOverlayInset();    // 可见 bar 真实几何(一审中6)
    void setThumbnailSize(int px);   // 32–256; persists to config
    int  thumbnailSize() const noexcept;
    bool addThumbnailControl(const QString& id, QWidget* widget);
    bool removeThumbnailControl(const QString& id);
    void watchCurrentDir();   // 把当前 navigator 所在目录切到 QFileSystemWatcher 里
    void updateHud();         // 刷新 HUD 文字；若 HUD 不可见则无操作
    QString exifSummary() const;  // cameraModel/Make · datetime，无 EXIF 返回空串
    QString statusFileSize();     // 状态栏的文件大小(按路径 + 文档修订缓存;压缩包页不写)
    QMenu* ensureMenuForAnchor(const QString& anchor);


    janus::core::ICoreContext*                m_ctx        = nullptr;
    janus::plugin::IPluginManager*            m_pluginManager = nullptr;
    ImageView*                                m_view       = nullptr;
    JanusStatusBar*                           m_statusBar  = nullptr;   // 定制状态栏(读出/缩放%)
    QLabel*                                   m_pickReadout = nullptr;  // P05 取色画布浮层
    BrandBadge*                               m_brand      = nullptr;   // 菜单栏左角品牌徽标
    WindowControls*                           m_winControls = nullptr;  // 自绘窗口控制(无边框)
    QHash<QToolButton*, QString>              m_quickBtnIcons;          // qbar 按钮→图标 id(重着色用)
    QToolButton*                              m_quickEditButton = nullptr;
    UsageMode                                 m_usageMode = UsageMode::Daily;
    UsageMode                                 m_modeBeforeSwitch = UsageMode::Daily;   // 「撤销」切回的模式
    QString                                   m_customModeId;                          // B11-T4 当前个人模式 id(空 = 内置模式)
    QString                                   m_customModeBeforeSwitch;                // 「撤销」切回的个人模式 id
    CanvasToast*                              m_modeToast = nullptr;   // B2-10 切换后的画布底部提示
    TaskCard*                                 m_taskCard = nullptr;    // B2-10 运行中切换模式时的后台任务卡
    QVariantMap                               m_backgroundTask;        // 正在跑的后台任务(topics::kTaskProgress;空 = 没有)
    QString                                   m_sizePath;              // statusFileSize 的缓存键:路径 + 文档修订
    quint64                                   m_sizeRevision = 0;
    QString                                   m_sizeText;
    CanvasToast*                              m_captureToast = nullptr;   // B4-08 截图保留 / 保存中
    CanvasToast*                              m_editRecordToast = nullptr;   // B7-T4「上次的 N 步编辑仍可调整」
    bool                                      m_editToastRestores = false;   // 提示条按钮 = 恢复(超大图)/ 查看记录
    EditHistoryPanel*                         m_editPanel = nullptr;
    QAction*                                  m_editPanelAct = nullptr;
    QAction*                                  m_rawDevelopAct = nullptr;   // B7-T5
    std::shared_ptr<std::atomic_bool>         m_developCancel;
    EditHistory*                              m_editHistory = nullptr;       // B7-T4 每个像素状态对应的编辑步骤
    std::shared_ptr<std::atomic_bool>         m_editRestoreCancel;
    CanvasToast*                              m_editToast = nullptr;      // B6-09 一键命令反馈(贴顶)
    QString                                   m_editToastCommand;         // 「重新框选」要重跑的命令
    QString                                   m_keptCapturePath;
    CanvasBanner*                             m_sourceBanner = nullptr; // B3-12 源文件已被移除提示条
    PagePill*                                 m_pagePill = nullptr;     // B3-07 多页文档页码胶囊
    BookInfoCard*                             m_bookInfo = nullptr;     // B8-04 书册信息卡
    QString                                   m_bookInfoSig;            // 卡片内容签名(没变就不重填)
    int                                       m_dualPageStart = -1;     // 「从第 N 页继续」的起始页
    QWidget*                                  m_longModes = nullptr;    // B8-05 长图缩放胶囊
    QAbstractButton*                          m_longFitWidth = nullptr;
    QAbstractButton*                          m_longFitWindow = nullptr;
    QAbstractButton*                          m_longActual = nullptr;
    QLabel*                                   m_longHint = nullptr;     // 底部临时键位提示
    QTimer*                                   m_longHintTimer = nullptr;
    bool                                      m_longHintShown = false;  // 键位提示每次启动只出一次
    QFrame*                                   m_proFormatBar = nullptr; // B3-T2 PSD/PSB 合成标识 + EXR 通道/曝光
    QLabel*                                   m_proFormatLabel = nullptr;
    QComboBox*                                m_proChannelCombo = nullptr;
    QSlider*                                  m_proExposureSlider = nullptr;
    QLabel*                                   m_proExposureLabel = nullptr;
    QAbstractButton*                          m_proResetBtn = nullptr;
    QPointer<QWindow>                         m_watchedWindow; // B3-T1: windowHandle()->screenChanged
    bool                                      m_displayProfileOverride = false; // B3-T1: 测试注入屏幕 ICC 时屏蔽自动探测
    janus::core::DisplayProfileInfo           m_displayProfile;
    QString                                   m_lastCopyPath;           // 最近一次「保存副本」写到的位置
    QColor                                    m_pickColor;              // B3-04 取色卡片当前读数
    QPoint                                    m_pickPixel;
    QString                                   m_pickCopied;   // 刚复制的内容(HEX 或 16 位原值),卡片底行写它
    QPoint                                    m_pickViewPos;
    bool                                      m_usageModeResolved = false;   // 首建工具栏时读一次配置
    QPointer<QMenu>                           m_modeMenu;
    QPointer<QMenu>                           m_moreMenu;
    struct ModeToolEntry {
        QPointer<QAction>     holder;    // 工具栏承载控件的 widget action(显隐即收放)
        QPointer<QWidget>     widget;    // 工具按钮,或评分星
        QPointer<QAction>     proxy;     // 按钮默认动作:无快捷键,随目标启用
        QPointer<QMenu>       menu;      // 下拉 / 评分的成员,或工具组菜单(收进「更多」时作子菜单)
        bool                  split = false;   // 分体按钮:单击直接触发主动作,右侧箭头展开下拉
        bool                  group = false;   // 工具组(B2-07):proxy 是当前主按钮成员
        QList<QPointer<QAction>> members;      // 工具组成员,按菜单顺序(最下方的在前)
    };
    QList<ModeToolEntry>                      m_modeTools;
    QList<QPointer<QAction>>                  m_moreFolded;    // 「更多」顶部收进来的工具 + 分隔线
    QHash<QAction*, QMetaObject::Connection>  m_modeToolBindings;   // 代理 → 目标 changed 订阅
    QAction*                                  m_openBookAct = nullptr;
    QAction*                                  m_readDirAct = nullptr;
    QAction*                                  m_coverAloneAct = nullptr;
    QAction*                                  m_goToPageAct = nullptr;
    QList<QAction*>                           m_rateActs;       // 0 清除,1–5 星
    std::unique_ptr<CullStore>                m_cull;           // 与对比选片窗 / 浏览窗同一配置键
    QString                                   m_ratingPath;     // 评分缓存对应的路径(换图才重读)
    int                                       m_ratingValue = 0;
    QPointer<RatingStars>                     m_ratingStars;
    QToolBar*                                 m_dailyToolbar = nullptr;
    QToolBar*                                 m_macTitleBar = nullptr;
    WindowTitleDragController*                m_titleDrag = nullptr;
    QLabel*                                   m_macTitleDoc = nullptr;    // 融合顶栏居中文档标题
    QWidget*                                  m_macTitleRightPad = nullptr; // 标题居中右侧配重
    DailyToolbarLayout                        m_dailyToolbarLayout;
    DailyToolbarLayout                        m_modeToolbarLayout;   // 当前模式(非日常看图)的专属工具布局
    QPointer<QDialog>                         m_dailyToolbarDialog;
    QHash<QString, QAction*>                  m_dailyActions;
    QMenu*                                    m_quickEditMenu = nullptr;
    QHash<QString, QAction*>                  m_quickEditActions;
    QHash<QString, QAction*>                  m_quickEditStatusActions;
    QHash<QString, QAction*>                  m_paletteFixActions;   // B10-01:未加载插件的工具 → 打开插件中心
    MetalBarDecor*                            m_titleBarDecor = nullptr;   // 标题栏金属底色 + 失焦叠层
    QDockWidget*                              m_thumbDock  = nullptr;
    DockToggleHandle*                         m_dockHandle = nullptr;   // 片2:坞折叠手柄
    NavEdgeArrow*                             m_navPrev    = nullptr;   // 显示区左缘 ← 上一张
    NavEdgeArrow*                             m_navNext    = nullptr;   // 显示区右缘 → 下一张
    QWidget*                                  m_thumbHost  = nullptr;
    QFrame*                                   m_thumbPeek  = nullptr;   // 浮出时借走 m_thumbHost
    QTimer*                                   m_peekShowTimer = nullptr;
    QTimer*                                   m_peekHideTimer = nullptr;
    QWidget*                                  m_thumbControls = nullptr;
    QHBoxLayout*                              m_thumbControlsLayout = nullptr;
    ThumbSizeSelector*                        m_thumbSizeSel = nullptr;   // 坞控制条:缩略图大小步进器
    QListView*                                m_thumbView      = nullptr;
    QStyledItemDelegate*                      m_thumbDelegate  = nullptr;
    ThumbnailModel*                           m_thumbModel     = nullptr;
    QPointer<ThumbnailStripUiService>         m_thumbService;
    QPointer<ImageEditUiService>              m_editService;
    QPointer<GpuGradingPreviewService>        m_gpuGradingService;
    QMenu*                                    m_fileMenu   = nullptr;
    QMenu*                                    m_recentMenu = nullptr;
    QMenu*                                    m_editMenu   = nullptr;   // 片U1 编辑菜单(撤销/重做)
    QMenu*                                    m_viewMenu   = nullptr;
    QMenu*                                    m_pluginMenu = nullptr;
    QMenu*                                    m_settingsMenu = nullptr;
    QMenu*                                    m_helpMenu   = nullptr;
    QTimer*                                   m_thumbSizePersistTimer = nullptr;
    QAction*                                  m_overlayAct    = nullptr;
    QAction*                                  m_hudAct        = nullptr;
    QAction*                                  m_pickerAct     = nullptr;
    QAction*                                  m_magnifierAct  = nullptr;   // 片G1 视图 ▸ 画中画放大
    QAction*                                  m_magnifierPinAct  = nullptr;   // F04 片3:P 固定取样点
    QAction*                                  m_magnifierGridAct = nullptr;   // F04 片3:G 像素网格
    QAction*                                  m_propertiesAct = nullptr;
    QAction*                                  m_safeSaveAct   = nullptr;
    QAction*                                  m_metadataPrivacyAct = nullptr; // F30 File ▸ 隐私擦除与 EXIF 编辑…
    QAction*                                  m_printAct      = nullptr;   // File ▸ 打印…（有图时启用）
    QAction*                                  m_shareAct      = nullptr;   // 日常看图 ▸ 分享（Windows）
    QAction*                                  m_openWithAct   = nullptr;   // 文件 ▸ 打开方式（Windows）
    QAction*                                  m_revealInExplorerAct = nullptr; // 文件 ▸ 在资源管理器中显示
    QAction*                                  m_lockScreenAct = nullptr; // 文件 ▸ 设为锁屏背景
    QAction*                                  m_deleteAct     = nullptr;   // A5 File ▸ 删除（有图时启用）
    QAction*                                  m_renameAct     = nullptr;   // 片F2a File ▸ 重命名（有图时启用）
    QAction*                                  m_copyToAct     = nullptr;   // 片F2b File ▸ 复制到文件夹
    QAction*                                  m_moveToAct     = nullptr;   // 片F2b File ▸ 移动到文件夹
    QAction*                                  m_copyImageAct  = nullptr;   // 片F3 编辑 ▸ 复制图像（有图时启用）
    QAction*                                  m_copyFileAct   = nullptr;   // 片F3 编辑 ▸ 复制文件（有图时启用）
    QAction*                                  m_pasteAct      = nullptr;   // 片F3 编辑 ▸ 粘贴（随剪贴板联动）
    QMenu*                                    m_wallpaperMenu = nullptr;   // 片F4 File ▸ 设为壁纸（有图时启用）
    QAction*                                  m_undoAct       = nullptr;   // 片U1 编辑 ▸ 撤销
    QAction*                                  m_redoAct       = nullptr;   // 片U1 编辑 ▸ 重做
    QAction*                                  m_beforeAfterAct = nullptr;  // 片F5 视图 ▸ 前后对比(有编辑历史时启用)
    std::unique_ptr<janus::core::EditorSession> m_editorSession;
    std::unique_ptr<WindowsShareController>     m_windowsShareController;
    QFutureWatcher<WindowsFileExplorerResult>*  m_fileExplorerWatcher = nullptr;
    bool m_revealInExplorerInFlight = false;
    std::unique_ptr<WindowsLockScreenController> m_windowsLockScreenController;
    QFutureWatcher<WindowsLockScreenResult>* m_lockScreenWatcher = nullptr;
    bool m_lockScreenInFlight = false;
    bool m_editorSourceChanging = false; // presentation reentrancy guard, not image state
    PixelResidencyController* m_pixelResidency = nullptr;
    bool m_pixelResidencyRetryQueued = false;
    bool m_pixelResidencyUsesConfigBudget = true;
    bool m_syncingThumbnails = false;
    WId m_framelessChromeWinId = 0;
    bool m_editPromptActive = false;
    bool m_saveInProgress = false;
    bool m_updateExitApproved = false;
    bool m_launchUpdateInstallPending = false;
    // F18 片3c:APNG 异步解码状态(令牌每任务独立,worker 闭包共同持有)。
    QFutureWatcher<janus::core::ApngResult>*  m_apngWatcher    = nullptr;
    std::shared_ptr<std::atomic<bool>>        m_apngCancel;
    ApngRequest                               m_apngPending;       // latest-wins
    QMenu*                                    m_quickSaveMenu = nullptr;   // P10 快速另存为子菜单
    QMenu*                                    m_quickSaveDirMenu = nullptr;   // 命令面板排除的「输出目录」子菜单
    QAction*                                  m_paletteAct    = nullptr;   // 命令面板自身（排除自列）
    CommandPalette*                           m_palette       = nullptr;   // 惰性创建
    StateView*                                m_stateView     = nullptr;   // 看图态 空/加载/错误 覆盖层
    QTimer*                                   m_loadingDelayTimer = nullptr;   // R1/T3.1:150ms 延迟加载指示
    QString                                   m_pendingLoadingPath;            // 定时器触发时要展示的文件
    QTimer*                                   m_zoomSharpenTimer = nullptr;    // R1/T2.5:放大回清晰防抖
    QTimer*                                   m_zoomUiTimer = nullptr;
    QElapsedTimer                             m_zoomUiThrottle;
    FullScreenBar*                            m_fsBar         = nullptr;   // 全屏悬浮控制条(仅全屏可见)
    bool                                      m_dockBeforeFs  = false;     // 进全屏前缩略图坞可见性(退出还原)
    bool                                      m_findBeforeFs  = false;     // 进全屏前查找栏开着(退出还原)
    QString                                   m_hudSizePath;               // B3-01 信息浮层文件大小缓存
    qint64                                    m_hudSizeBytes  = -1;
    bool                                      m_maximizedBeforeFs = false; // 进全屏前是最大化(退出还原)
    FloatToolbar*                             m_floatBar      = nullptr;   // 窗口悬浮工具栏(有图且非全屏)
    CompareBar*                               m_compareBar    = nullptr;   // 片F6b 前后对比悬浮控制条(对比激活时)
    // F18 片3:动图 playbar + 控制器信号重挂连接(经 animationChanged 收敛)。
    PlaybackBar*                              m_playbackBar   = nullptr;
    QMetaObject::Connection                   m_animBarIdxConn;
    QMetaObject::Connection                   m_animBarStateConn;
    // F18 片4:动图键位(空格/,/. 仅动画在场启用;Home/End 留给图导航)。
    QAction*                                  m_animToggleAct   = nullptr;
    QAction*                                  m_animStepBackAct = nullptr;
    QAction*                                  m_animStepFwdAct  = nullptr;
    // F18 联审:HUD 帧率仅延时变化才重建;scrub 33ms 节流合并最新帧。
    QMetaObject::Connection                   m_animHudFpsConn;
    int                                       m_lastHudDelayMs  = -1;
    QElapsedTimer                             m_seekThrottle;
    int                                       m_pendingSeekFrame = 0;
    bool                                      m_seekFlushQueued  = false;
    QPointer<AnimPlaybackController>          m_pendingSeekCtrl;   // 尾巴绑定目标
    int      m_pendingArchiveLocateId = -1;   // F21 片4:工作台定位意图(双凭)
    QString  m_pendingArchiveLocateDp;
    QAction*                                  m_floatBarAct   = nullptr;   // 视图菜单开关(持久化)
    SlideshowWindow*                          m_slideshow     = nullptr;   // 幻灯片放映（惰性，WA_DeleteOnClose）
    CompareWindow*                            m_compare       = nullptr;   // 对比选片（惰性，WA_DeleteOnClose）
    bool                                      m_compareReopenRequested = false; // Coalesced until the previous window is destroyed.
    PluginHubWindow*                          m_pluginHub     = nullptr;   // 插件中心（惰性，WA_DeleteOnClose）
    DualPageWindow*                           m_dualPage      = nullptr;   // 双页阅读（惰性，WA_DeleteOnClose）
    DuplicateCleanerWindow*                   m_duplicateCleaner = nullptr; // F29：重复与相似图片清理（惰性，WA_DeleteOnClose）
    ScreenshotLibraryWindow*                  m_screenshotLibrary = nullptr; // 截屏专栏（惰性，WA_DeleteOnClose）
    // F21(片3复审高3):从 archive 上下文启动的多图窗口(放映/对比/双页)持一份
    // archive 会话 lease(shared_ptr<void>),令临时目录存活至窗口关闭——主 navigator
    // 切走后派生窗口的临时路径不悬空(设计 §3.2/§6.5)。键=窗口对象,destroyed 时移除。
    QHash<QObject*, std::shared_ptr<void>>    m_derivedArchiveLeases;
    bool                                      m_wrapAround   = true;   // P25 循环浏览
    // S-SETTINGS 片2 复核修正(中3):CLI/外呼在事件循环前请求过打开 →
    // 启动三选(restore/blank/folder)统一让位。不能用 document()->isOpen()
    // 间接推断:压缩包/目录 seed 走异步扫描,启动分支跑到时文档还未打开。
    bool                                      m_startupOpenRequested = false;
    // 片2 复核修正(中4):restoreState 恢复期间阻断坞位置回写——windowState
    // 可能陈旧(异常退出未保存),不得污染 ui/thumbStripArea(config 真源)。
    bool                                      m_restoringLayout = false;
    QRect                                     m_pendingWindowGeometry;
    Qt::WindowStates                          m_pendingWindowState;
    QRect                                     m_lastNormalWindowGeometry;
    // 三/四轮确认修正(中/低):目录/压缩包 seed 收口旧文档的待消费计数——
    // closed 处理器每事件消费一次,欢迎屏让位扫描终态且不误吞普通关档;
    // 计数而非布尔:同批多路径(目录→文件→目录)会排入多个 seed closed。
    // 五轮修正(低):登记先于 close()——EventBus 同步派发,插件订阅者若在
    // closed 里嵌套事件循环,主窗 queued closed 会在 close() 返回前被消费。
    int                                       m_seedClosesInFlight = 0;
    QString                                   m_lastOpenPath;              // 「重试」复用的最后尝试路径
    QToolButton*                              m_dockBrowseBtn = nullptr;   // S-MAIN:坞控制条「文件浏览」入口
    UpdateChecker*                            m_launchUpdateChecker = nullptr;   // 片3:启动静默检查
    UpdateInstaller*                          m_launchUpdateInstaller = nullptr; // 启动检查后的签名下载/安装
    UpdateInstaller*                          m_silentStageInstaller = nullptr;  // 无感升级后台静默预下载/校验
    UpdateChecker*                            m_manualUpdateChecker = nullptr;   // B11-04:手动检查
    UpdateDialog*                             m_updateDialog = nullptr;
    QPushButton*                              m_seamlessUpdateBtn = nullptr;     // 状态栏「新版本已就绪 · 重启更新」轻胶囊
    StagedSeamlessUpdate                      m_stagedSeamlessUpdate;
    bool                                      m_seamlessExitArmed = false;
    bool                                      m_seamlessRelaunchRequested = false;
    bool                                      m_allowLocalSilentUpdateForTest = false;
    QFrame*                                   m_launchHint = nullptr;    // B12 / U02 启动模式提示
    QString                                   m_launchHintPath;
    int                                       m_launchHintTries = 0;
    std::unique_ptr<UpdateRelease>            m_pendingRelease;                  // 面板上正在处理的版本
    bool                                      m_updateDownloadCancelled = false;
    UrlImageFetcher*                          m_urlFetcher    = nullptr;   // F11:网络 URL 图片下载(惰性)
    UrlOpenDialog*                            m_urlOpenDialog = nullptr;   // F11 片1:URL 对话框(懒建复用)
    QLabel*                                   m_hudLabel      = nullptr;
    FindBar*                                  m_findBar       = nullptr;   // B2-05 查找文件名栏(浮在画布顶上)
    QLineEdit*                                m_findEdit      = nullptr;
    SegmentedControl*                         m_findModeSeg   = nullptr;   // 查找模式分段控件
    QLabel*                                   m_findCountLabel = nullptr;
    QFileSystemWatcher*                       m_dirWatcher = nullptr;
    QTimer*                                   m_dirRefreshTimer = nullptr;
    QString                                   m_watchedDir;
    QHash<QString, QWidget*>                  m_thumbControlWidgets;
    QHash<QString, QMenu*>                    m_anchorMenus;
    QHash<QMenu*, QAction*>                   m_anchorSlots;   // 插件命令插在该动作之前(无则追加到末尾)
    QMenu*                                    m_themeMenu = nullptr;   // 视图 ▸ 主题(绿白 / 红黑 / 跟随系统)
    QHash<QString, QAction*>                  m_commandActions;   // P08：命令 id → 菜单动作（重绑快捷键用）
    struct PendingCommandEvent {
        bool registerCmd = true;
        QString id;
        QString title;
        QString anchor;
        QString shortcut;
    };
    std::mutex                                m_pendingCommandsMutex;
    std::vector<PendingCommandEvent>          m_pendingCommands;
    bool                                      m_commandFlushQueued = false;
    QString                                   m_lastPastedPath;          // pasteImageData 最近落盘的临时图
    QString                                   m_clipboardFollowUp;       // B11-03:待那张图打开后执行的动作
    QString                                   m_clipboardFollowUpPath;
    std::unique_ptr<janus::core::RecentFiles> m_recent;
    QTimer*                                   m_configSyncTimer = nullptr;
    bool                                      m_recentMenuDirty = false;
    QHash<QString, CachedDocMeta>             m_metaCache;
    QStringList                               m_metaCacheOrder;
    qreal                                     m_zoom       = 1.0;
    bool                                      m_pendingZoomStatus = false;
    bool                                      m_pendingZoomHud = false;
    int                                       m_lastHudZoomPct = -1;
    QString                                   m_statusLinePrefix;
    QString                                   m_statusLinePath;
    quint64                                   m_statusLineRevision = 0;
    janus::core::ImageMetadata                m_currentMeta;   // 打开时解析一次，状态栏复用

    // Page identity and pending state belong to EditorSession.
    QAction*                                  m_prevPageAct = nullptr;   // 查看 ▸ 上一页
    QAction*                                  m_nextPageAct = nullptr;   // 查看 ▸ 下一页
    // F34 片4(复核修正 M1):首运行引导本窗调度防重位;一次性持久标记
    // firstRunProbeDone 改在探测实际执行且提示渠道可见后才消耗。
    bool                                      m_assocHintScheduled = false;
    // F18 HUD 片2:动画控制器 playStateChanged→HUD 的可重挂连接
    //(适配器随播放体销毁,经 animationChanged 收敛点重建)。
    QMetaObject::Connection                   m_animHudConn;

    // T9.2:扫描窗口排队的多图动作(完成事件循环执行后清空)。
    QList<std::function<void()>>              m_pendingScanActions;

    // F35 片5:手势映射(导出类加成员=ABI 变更,全量重编质量门,设计 §6-8)。
    std::unique_ptr<GestureMap> m_gestureMap;

    // F14 片6:托盘驻留状态。
    StartupIntent         m_startupIntent = StartupIntent::Normal;
    std::function<bool()> m_trayAvailabilityProbe;   // 未注入=不可用(保守)
    bool m_resident = false;
    bool m_quitting = false;                   // requestQuit 已发起(T5 旗标)
    bool m_restartRequested = false;           // 这次退出后由 app 入口重新启动
    bool m_animWasPlayingBeforeResidency = false;
    bool m_deferredLaunchChecks = false;       // TrayStart 挂起的更新检查/引导

    // 会话恢复：启动时把"最后文档"的视图状态读入暂存，待该文档实际打开后施加一次。
    QString                                   m_pendingRestorePath;
    qreal                                     m_pendingZoom     = 0.0;
    int                                       m_pendingRotation = 0;
    bool                                      m_pendingFlipH    = false;
    bool                                      m_pendingFlipV    = false;

    // F45 multi-tab workspace state.
    std::unique_ptr<ViewerTabModel>           m_tabModel;
    QToolBar*                                 m_tabToolbar       = nullptr;
    ViewerTabBar*                             m_tabBar           = nullptr;
    QAction*                                  m_newTabAct        = nullptr;
    QAction*                                  m_openInNewTabAct  = nullptr;
    QAction*                                  m_closeTabAct      = nullptr;
    QAction*                                  m_closeOtherTabsAct = nullptr;
    QAction*                                  m_nextTabAct       = nullptr;
    QAction*                                  m_prevTabAct       = nullptr;
    quint64                                   m_pendingTabRestoreId = 0;
    int                                       m_pendingTabTargetPage = -1;
    bool                                      m_switchingTabs    = false;
    QList<QPointer<QObject>>                  m_csdChildTargets;
};

}  // namespace janus::ui
