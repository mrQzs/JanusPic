#include "janus/ui/FileBrowserWindow.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/plugin/IThemeService.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"
#include <QGuiApplication>

#include "ArchiveModeBar.h"
#include "ArchiveTreePanel.h"
#include "BreadcrumbBar.h"
#include "BrowseStatePage.h"
#include "ConfirmDialog.h"
#include "DuplicateCleanerWindow.h"
#include "MetadataPrivacyDialog.h"
#include "FileOpDialogs.h"
#include "ProgressDialog.h"
#include "BrowseDetailsView.h"
#include "BrowseModel.h"
#include "NavigationHistory.h"

#include <QScopeGuard>
#include <QScopedValueRollback>
#include <algorithm>
#include <utility>
#include "CullStore.h"
#include "FileInfoPanel.h"
#include "FolderTreePanel.h"
#include "LibraryFilterBar.h"
#include "LibraryKeywordsPanel.h"
#include "LibraryLocationsPanel.h"
#include "ThumbnailGridView.h"
#include "ThumbnailLoader.h"
#include "UiPerf.h"
#include "VideoThumbQueue.h"   // F27 片5:元数据回补/焦点兜底请求

#include "janus/base/ConfigStore.h"        // A5:删除策略配置键
#include "janus/base/PathSemantics.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"   // topics::kSlideshowRequested
#include "janus/core/IImageSource.h"
#include "janus/core/LibraryIndexStore.h"
#include "janus/core/QuickSaver.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFavoritesService.h"   // B1:star 收藏角标数据源
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/plugin/ThemeTypes.h"

#include <QAction>
#include <QActionGroup>
#include <QColor>
#include <QComboBox>
#include <QCloseEvent>
#include <QHideEvent>
#include <QShowEvent>
#include <QDir>
#include <QFile>
#include <QClipboard>
#include <QFileDialog>
#include <QGuiApplication>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QStorageInfo>
#include <QInputDialog>
#include <QPushButton>
#include <QSet>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QRegularExpression>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QString>
#include <QStringList>
#include <QToolBar>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariantMap>
#include <QWidget>
#include <QtConcurrentRun>

#include <atomic>
#include <functional>
#include <memory>

namespace janus::ui {
using namespace janus::uikit;

namespace {
enum class BrowserFileOpKind { Copy, Move, DeleteTrash, DeletePermanent };

struct BrowserFileJob {
    QString source;
    QString target;
    bool overwrite = false;
};

struct BrowserFileOpResult {
    BrowserFileOpKind kind = BrowserFileOpKind::Copy;
    QStringList succeeded;
    QStringList failed;
    bool cancelled = false;
};
}  // namespace

// ── pimpl: 所有成员 widget 的裸指针都挂到窗口/子部件上,由 Qt 负责销毁 ──
struct FileBrowserWindow::Impl {
    FileBrowserWindow* q = nullptr;
    janus::core::ICoreContext* ctx = nullptr;

    void initViewsAndModel();
    void setupMenus();
    void setupBrowseToolbar();
    void setupCentralLayout();
    void setupLibrarySubsystem();
    void setupKeywordAndFilterConnections();
    void setupArchiveAndModelConnections();
    void setupThemeAndFavorites();

    void activate(const QString& activatedPath);
    void refreshSelectionUi();
    void refreshFocusedEntry();
    void refreshStars();
    void refreshRatings();
    void refreshFavDirs();
    void refreshLibraryPanel();
    void refreshKeywordsAndViews();
    void applyLibraryFilter(const janus::core::LibraryFilter& filter);
    void enqueueLibraryScan(qint64 rootId);
    void cancelLibraryScans();
    void addLibraryRootFlow();
    void relocateLibraryRootFlow(qint64 rootId);
    void toggleLibraryPauseFlow();
    void rebuildLibraryFlow();
    void syncArchiveChrome();
    void pickTheme(janus::plugin::ThemeMode mode);

    QVector<BrowseModel::Entry> selectedDiskEntries() const;
    void startFileJobs(BrowserFileOpKind kind,
                       const QVector<BrowserFileJob>& jobs,
                       const QString& openPath);
    void renameSelectedFile();
    void runTransfer(bool move);
    void deleteSelectedFiles();
    void showFileContextMenu(const QPoint& globalPos, const QString& path);

    BrowseModel*       model   = nullptr;
    ThumbnailLoader*   loader  = nullptr;
    BreadcrumbBar*     crumbs  = nullptr;
    FolderTreePanel*   tree    = nullptr;
    LibraryLocationsPanel* libPanel = nullptr;
    LibraryKeywordsPanel*  kwPanel  = nullptr;
    LibraryFilterBar*      filterBar = nullptr;
    QWidget*           diskSidebar = nullptr;
    // F21 浏览器片4:归档模式件套与护栏动作。
    ArchiveModeBar*    arcBar      = nullptr;
    ArchiveTreePanel*  archiveTree = nullptr;
    QStackedWidget*    leftStack   = nullptr;   // 磁盘侧栏(图库位置+目录树) ↔ 归档虚拟树
    QAction*           deleteAct   = nullptr;   // 归档态护栏置灰
    QAction*           renameAct   = nullptr;
    QAction*           copyAct     = nullptr;
    QAction*           moveAct     = nullptr;
    QAction*           openInViewerAct = nullptr;
    QAction*           openInNewTabAct = nullptr;
    QAction*           slideshowAct = nullptr;
    QPushButton*       newFolderBtn = nullptr;
    QString            treeArchivePath;          // 已建树的档(防每 reset 重建)
    QString            lastArchiveError;          // Error 态文案(arcBar 呈现)
    ThumbnailGridView* grid    = nullptr;
    BrowseDetailsView* details = nullptr;
    FileInfoPanel*     info    = nullptr;
    QStackedWidget*    viewStack = nullptr;   // grid / details / 状态页
    BrowseStatePage*   statePage = nullptr;   // B5-03/05 空文件夹 / 读取失败 / 压缩包打不开
    int                lastViewIndex = 0;     // 状态页收起后回到的视图(0 网格 / 1 详情)
    QWidget*           selBar = nullptr;      // B5-04 多选操作条
    QPushButton*       selTagBtn = nullptr;   // B5-T2 多选批量打标
    QPushButton*       selBatch = nullptr;    // B9-09 选中集合 → 批量处理
    QLabel*            selText = nullptr;

    QLabel* statusLeft  = nullptr;   // 总计 / 状态
    QLabel* statusRight = nullptr;   // 当前焦点
    QLabel* statusDisk  = nullptr;   // 磁盘剩余(设计 D: 剩余 X GB)
    QLineEdit* searchBox = nullptr;  // 「在「X」中搜索…」占位

    // 查看菜单 / 工具栏共享的信息面板开关(保持同步)
    QAction* menuInfoAct    = nullptr;
    QAction* toolbarInfoAct = nullptr;
    // 查看菜单的视图切换(网格/详情),与工具栏的切换动作同步
    QAction* menuGridAct    = nullptr;
    QAction* menuDetailsAct = nullptr;

    QSlider*   sizeSlider = nullptr;
    QComboBox* sortCombo  = nullptr;
    QAction*   sortDescAct = nullptr;
    QComboBox* kindCombo  = nullptr;   // F27 片5:全部|图片|视频 过滤段

    QString focusPath;
    QStringList selectedPaths;
    QString pendingReveal;   // S16:等目录扫描完成后要选中的文件(下一次非 Loading 的 reset 消费)
    bool syncingSelection = false;
    QThreadPool fileOpPool;
    QFutureWatcher<BrowserFileOpResult>* fileOpWatcher = nullptr;
    QPointer<ProgressDialog> fileOpProgressDialog;
    QPointer<DuplicateCleanerWindow> duplicateCleaner;
    std::shared_ptr<std::atomic_bool> fileOpCancel;
    std::shared_ptr<std::atomic_int> fileOpProgress;
    bool fileOpRunning = false;
    bool fileOpPreparing = false;
    bool closeWhenIdle = false;
    bool thumbnailsSuspended = true;

    // B1b:信息面板评分星的存储(compareCull 键,与对比选片互通)。
    std::unique_ptr<CullStore> cull;
    // 片7:导航历史(后退/前进);navigatingHistory 置位时 setDirectory
    // 不再 visit(历史移动不产生新历史)。
    NavigationHistory history;
    QAction* backAct = nullptr;
    QAction* fwdAct  = nullptr;
    bool     navigatingHistory = false;

    // B5-T1: SQLite 图库位置与后台增量索引扫描
    std::unique_ptr<janus::core::LibraryIndexStore> libraryStore;
    QThreadPool libraryScanPool;
    std::shared_ptr<janus::core::LibraryScanControl> libraryScanControl;
    qint64 activeLibraryScanRootId = 0;
    quint64 libraryScanGeneration = 0;
    bool libraryScanRunning = false;
    QVector<qint64> pendingLibraryScans;
    QAction* libPauseAct = nullptr;
    QAction* filterToggleAct = nullptr;
    janus::core::LibraryFilter activeLibraryFilter;

    janus::plugin::IEventBus::SubscriptionId themeSub = 0;
    janus::plugin::IEventBus::SubscriptionId favSub   = 0;
};

namespace {

bool sameDiskPath(const QString& a, const QString& b) {
    if (a.isEmpty() || b.isEmpty()) return false;
    //
    const auto sensitivity = janus::base::PathSemantics::qtCaseSensitivityAt(a);
    //
    //
    return QString::compare(QFileInfo(a).absoluteFilePath(),
                            QFileInfo(b).absoluteFilePath(), sensitivity) == 0;
}

// Only an operation touching the viewer's document needs its edit guard.
// Confirmation may run a save dialog: a changed document identity cancels the
// stale browser operation instead of closing whichever image is now current.
bool confirmAffectedDocument(janus::core::ICoreContext* ctx,
                             const QStringList& affectedPaths) {
    auto* document = ctx ? ctx->document() : nullptr;
    if (!document || !document->isOpen()) return true;
    const QString path = document->currentPath();
    if (std::none_of(affectedPaths.cbegin(), affectedPaths.cend(),
                     [&path](const QString& affected) { return sameDiskPath(path, affected); }))
        return true;
    auto* guard = ctx->services()
        ? ctx->services()->get<IDocumentChangeUiService>() : nullptr;
    if (!guard) return true;
    const auto revision = document->stateRevision();
    if (!guard->confirmDocumentChange()) return false;
    return ctx->document() == document && document->isOpen()
        && document->currentPath() == path && document->stateRevision() == revision;
}

// 浏览专属面板的小补充样式表:背景/边框/文字均由 token 派生,随主题重建。
// 作为自由函数实现(公开头文件按契约固定,不能新增成员声明)。
void rebuildStyleSheet(QWidget* window, janus::core::ICoreContext* ctx) {
    using janus::uikit::tokenColor;
    using janus::plugin::ThemeMode;
    using janus::plugin::ThemeToken;

    auto* ts = (ctx && ctx->services())
                   ? ctx->services()->get<janus::plugin::IThemeService>()
                   : nullptr;
    const ThemeMode mode = ts ? ts->mode() : ThemeMode::Light;

    const QColor surface  = tokenColor(ThemeToken::Surface, mode);
    const QColor hairline = tokenColor(ThemeToken::Hairline, mode);
    const QColor text     = tokenColor(ThemeToken::Text, mode);
    const QColor sunken   = tokenColor(ThemeToken::SurfaceSunken, mode);
    const QColor hover    = tokenColor(ThemeToken::SurfaceHover, mode);
    const QColor active   = tokenColor(ThemeToken::SurfaceActive, mode);
    const QColor muted    = tokenColor(ThemeToken::TextMuted, mode);
    const QColor faint    = tokenColor(ThemeToken::TextFaint, mode);
    // 选中字/聚焦描边用 accent.ink(在 accent.soft 上 4.7:1;青填充当字只有 1.5:1)。
    const QColor accent   = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, mode);
    const QColor accSoft  = tokenColor(ThemeToken::AccentCyanSoft, mode);

    QString qss = QStringLiteral(
        "janus--ui--FileBrowserWindow QSplitter::handle { background:%2; }"
        "janus--ui--FolderTreePanel,"
        "janus--ui--FileInfoPanel,"
        "janus--ui--BrowseDetailsView,"
        "janus--ui--ThumbnailGridView {"
        " background:%1; color:%3; border:1px solid %2;"
        "}")
        .arg(surface.name(), hairline.name(), text.name());
    // S-BROWSE 片2(设计 .browsebar/.crumb/.bb-search):浏览工具栏 surface
    // 底+下缘发丝线;导航钮 30px 药丸 hover/checked 强调;面包屑凹槽+段
    // 药丸(当前段加粗无底);搜索框 sunken 底、聚焦 accent 描边。
    // 复核修正(高):accent-soft 是半透明令牌,.name() 丢 alpha 会得到
    // 不透明青底+青字同色——HexArgb 保 alpha(QSS 认 #AARRGGBB)。
    // 复核修正(中):限定 #fbToolbar 且只命中**直接子**按钮——不波及
    // 菜单角落工具栏,也不套进 QLineEdit 内建清除钮。
    qss += QStringLiteral(
        "QToolBar#fbCornerBar { background:transparent; border:0; spacing:2px; }"
        "QToolBar#fbCornerBar > QToolButton {"
        " background:transparent; border:none; border-radius:6px;"
        " padding:4px 8px; color:%5; }"
        "QToolBar#fbCornerBar > QToolButton:hover { background:%3; color:%7; }"
        "QToolBar#fbCornerBar > QToolButton:pressed { background:%4; }"
        "QToolBar#fbCornerBar > QToolButton:disabled { color:%6; }"
        "QToolBar#fbToolbar {"
        " background:%1; border:0; border-bottom:1px solid %2; padding:4px 8px;"
        " spacing:6px; }"
        "QToolBar#fbToolbar > QToolButton {"
        " background:transparent; border:none; border-radius:6px; padding:5px; color:%5; }"
        "QToolBar#fbToolbar > QToolButton:hover {"
        " background:%3; color:%7; }"
        "QToolBar#fbToolbar > QToolButton:pressed {"
        " background:%4; }"
        "QToolBar#fbToolbar > QToolButton:checked {"
        " background:%9; color:%8; }"
        "#fbCrumbs { background:%10; border:1px solid %2; border-radius:7px; }"
        "#fbCrumbs QToolButton[janusCrumbSeg=\"true\"] {"
        " border:none; background:transparent; border-radius:4px;"
        " padding:2px 7px; color:%5; }"
        "#fbCrumbs QToolButton[janusCrumbSeg=\"true\"]:hover {"
        " background:%3; color:%7; }"
        "#fbCrumbs QToolButton[janusCrumbCur=\"true\"] {"
        " color:%7; font-weight:600; }"
        "#fbCrumbs QLabel[janusCrumbSep=\"true\"] { color:%6; }"
        "QLineEdit#fbSearch {"
        " background:%10; border:1px solid %2; border-radius:7px;"
        " padding:4px 10px; color:%7; }"
        "QLineEdit#fbSearch:focus { border-color:%8; }"
        // 片4(设计 .det-row/.det-head):行底线分隔无斑马纹,hover 轻底,
        // 选中 accent-soft(HexArgb)+accent 字;表头 sunken 小字 faint。
        "janus--ui--BrowseDetailsView QTreeView {"
        " border:0; background:%1; }"
        "janus--ui--BrowseDetailsView QTreeView::item {"
        " padding:4px 6px; border-bottom:1px solid %2; }"
        "janus--ui--BrowseDetailsView QTreeView::item:hover {"
        " background:%3; }"
        "janus--ui--BrowseDetailsView QTreeView::item:selected {"
        " background:%9; color:%8; }"
        "janus--ui--BrowseDetailsView QHeaderView::section {"
        " background:%10; color:%6; border:0;"
        " border-bottom:1px solid %2; padding:4px 8px; font-weight:600; }"
        // 片5(设计 .tnode):树/快速访问/收藏行=整行圆角药丸,hover 轻底,
        // 选中 accent-soft+accent 字;树面板 sunken 底(设计 .tree)。
        "janus--ui--FolderTreePanel { background:%10; }"
        "janus--ui--FolderTreePanel QTreeView,"
        "janus--ui--FolderTreePanel QListWidget {"
        " background:%10; border:0; }"
        "janus--ui--FolderTreePanel QTreeView::item,"
        "janus--ui--FolderTreePanel QListWidget::item {"
        " border-radius:6px; padding:3px 6px; color:%5; }"
        "janus--ui--FolderTreePanel QTreeView::item:hover,"
        "janus--ui--FolderTreePanel QListWidget::item:hover {"
        " background:%3; color:%7; }"
        "janus--ui--FolderTreePanel QTreeView::item:selected,"
        "janus--ui--FolderTreePanel QListWidget::item:selected {"
        " background:%9; color:%8; font-weight:500; }"
        // B5-T1: 图库位置侧栏区与目录树共底色与药丸选中态。
        "#fbLibPanel { background:%10; border:1px solid %2; border-bottom:0; }"
        "#fbLibPanel QListWidget { background:%10; border:0; }"
        "#fbLibPanel QListWidget::item { border-radius:6px; padding:3px 6px; color:%5; }"
        "#fbLibPanel QListWidget::item:hover { background:%3; color:%7; }"
        "#fbLibPanel QListWidget::item:selected { background:%9; color:%8; font-weight:500; }"
        "#fbLibPanel QToolButton { border:none; border-radius:5px; padding:2px 6px; color:%5; }"
        "#fbLibPanel QToolButton:hover { background:%3; color:%7; }"
        // B5-T2: 关键词侧栏区与组合筛选条。
        "#fbKwPanel { background:%10; border:1px solid %2; border-top:0; border-bottom:0; }"
        "#fbKwPanel QTreeWidget { background:%10; border:0; }"
        "#fbKwPanel QTreeWidget::item { border-radius:6px; padding:2px 6px; color:%5; }"
        "#fbKwPanel QTreeWidget::item:hover { background:%3; color:%7; }"
        "#fbKwPanel QTreeWidget::item:selected { background:%9; color:%8; font-weight:500; }"
        "#fbKwPanel QToolButton { border:none; border-radius:5px; padding:2px 6px; color:%5; }"
        "#fbKwPanel QToolButton:hover { background:%3; color:%7; }"
        "#fbScreenshotSidebarWrap { background:%10; border:1px solid %2; border-bottom:0; }"
        "QPushButton#fbScreenshotLibraryBtn {"
        " background:%9; color:%8; border:1px solid %2; border-radius:6px;"
        " padding:5px 10px; font-weight:600; text-align:left; }"
        "QPushButton#fbScreenshotLibraryBtn:hover { background:%3; color:%7; }"
        "#fbLibraryFilterBar { background:%1; border-bottom:1px solid %2; }"
        // F21 片4(设计 #arcbar/.crumb 归档段/虚拟目录树):归档模式件套。
        "#fbArcBar { background:%1; border-bottom:1px solid %2; }"
        "#fbArcBar QLabel[janusArcBadge=\"true\"] {"
        " background:%9; color:%8; border-radius:8px;"
        " padding:1px 8px; font-weight:600; }"
        "#fbArcBar QLabel[janusArcRo=\"true\"] {"
        " color:%6; border:1px solid %2; border-radius:8px; padding:1px 8px; }"
        "#fbArcBar QLabel[janusArcMeta=\"true\"] { color:%5; }"
        "#fbArcBar QToolButton[janusArcClose=\"true\"] {"
        " border:1px solid %2; border-radius:6px; padding:3px 10px; color:%7; }"
        "#fbArcBar QToolButton[janusArcClose=\"true\"]:hover { background:%3; }"
        "#fbCrumbs QToolButton[janusCrumbArc=\"true\"] {"
        " color:%8; font-weight:600; }"
        "janus--ui--ArchiveTreePanel { background:%10; }"
        "janus--ui--ArchiveTreePanel QTreeWidget {"
        " background:%10; border:0; }"
        "janus--ui--ArchiveTreePanel QTreeWidget::item {"
        " border-radius:6px; padding:3px 6px; color:%5; }"
        "janus--ui--ArchiveTreePanel QTreeWidget::item:hover {"
        " background:%3; color:%7; }"
        "janus--ui--ArchiveTreePanel QTreeWidget::item:selected {"
        " background:%9; color:%8; font-weight:500; }")
        .arg(surface.name(), hairline.name(), hover.name(), active.name(),
             muted.name(), faint.name(), text.name(), accent.name(),
             accSoft.name(QColor::HexArgb))
        .arg(sunken.name());
    window->setStyleSheet(qss);
    // B5-01:工具栏动作用图标(文字留作提示与读屏名),随主题重新着色。
    for (QAction* act : window->findChildren<QAction*>()) {
        const QString id = act->property("fbIcon").toString();
        if (!id.isEmpty()) act->setIcon(janus::uikit::IconRepository::icon(id, text, 16));
    }
}

// 在模型分组里按 path 线性查找条目;命中返回 true 并填充 out。
bool entryByPath(BrowseModel* model, const QString& path, BrowseModel::Entry& out) {
    if (!model || path.isEmpty())
        return false;
    const int groups = model->groupCount();
    for (int g = 0; g < groups; ++g) {
        const int rows = model->itemCount(g);
        for (int r = 0; r < rows; ++r) {
            const BrowseModel::Entry& e = model->entryAt(g, r);
            if (e.path == path) {
                out = e;
                return true;
            }
        }
    }
    return false;
}

QVector<BrowseModel::Entry> entriesByPaths(BrowseModel* model,
                                           const QStringList& paths) {
    QVector<BrowseModel::Entry> entries;
    if (!model || paths.isEmpty()) return entries;
    const QSet<QString> wanted(paths.begin(), paths.end());
    entries.reserve(wanted.size());
    for (int g = 0; g < model->groupCount(); ++g)
        for (int r = 0; r < model->itemCount(g); ++r) {
            const auto& entry = model->entryAt(g, r);
            if (wanted.contains(entry.path)) entries.push_back(entry);
        }
    return entries;
}

QString backupAside(const QString& target) {
    const QFileInfo info(target);
    for (int n = 0; n < 10000; ++n) {
        const QString backup = info.absolutePath() + QStringLiteral("/.")
            + info.fileName() + QStringLiteral(".janus-bak")
            + (n == 0 ? QString() : QString::number(n));
        if (!QFileInfo::exists(backup))
            return QFile::rename(target, backup) ? backup : QString();
    }
    return {};
}

enum class ConflictPolicy { Ask, OverwriteAll, KeepAll };

// 一批复制 / 移动里的冲突计数:进度句「这是第 k 个冲突(共 N 个)」与「全部」两键用。
struct ConflictBatch {
    bool move = false;
    int  files = 0;
    int  total = 0;   // 规划前数出的同名数
    int  asked = 0;
};

QString resolveTransferTarget(QWidget* parent, janus::base::IConfigStore* config,
                              const QString& dirPath, const QFileInfo& source,
                              ConflictPolicy& policy, ConflictBatch& batch,
                              bool* overwrite, bool* cancelled) {
    *overwrite = false;
    *cancelled = false;
    const QString target = QDir(dirPath).absoluteFilePath(source.fileName());
    if (!QFileInfo::exists(target)) return target;
    const bool confirm = !config
        || config->get(QStringLiteral("ui/general/confirmOverwrite"), true).toBool();
    if (!confirm || policy == ConflictPolicy::KeepAll)
        return janus::core::QuickSaver::resolveOutputPath(
            dirPath, source.completeBaseName(), source.suffix());
    if (policy == ConflictPolicy::OverwriteAll) {
        *overwrite = true;
        return target;
    }

    // B2-11 同名冲突框(与主窗口同一个):两张卡片对照,后面还有冲突才给「全部」两键。
    ++batch.asked;
    janus::ui::ConflictDialog::Spec spec;
    spec.folder = dirPath;
    spec.existing = {qtTrId("目标文件夹中已有"), target, {}, {}};
    spec.incoming = {batch.move ? qtTrId("正在移动") : qtTrId("正在复制"),
                     source.filePath(), {}, {}};
    if (batch.files > 1)
        spec.progress = janus::ui::conflictProgressText(batch.move, batch.files, batch.asked,
                                                        std::max(batch.total, batch.asked));
    spec.remaining = std::max(0, batch.total - batch.asked);
    janus::ui::ConflictDialog box(spec, janus::ui::themeModeOf(parent), parent);
    box.setObjectName(QStringLiteral("fbTransferConflict"));
    box.exec();
    const auto choice = box.choice();
    if (choice == janus::ui::ConflictDialog::Choice::Cancel) {
        *cancelled = true;
        return {};
    }
    const bool overwriteThis = choice == janus::ui::ConflictDialog::Choice::Overwrite;
    if (box.applyToAll())
        policy = overwriteThis ? ConflictPolicy::OverwriteAll : ConflictPolicy::KeepAll;
    if (overwriteThis) {
        *overwrite = true;
        return target;
    }
    return janus::core::QuickSaver::resolveOutputPath(
        dirPath, source.completeBaseName(), source.suffix());
}

bool copyWithRollback(const QString& source, const QString& target,
                      bool overwrite) {
    QString backup;
    if (overwrite) {
        backup = backupAside(target);
        if (backup.isEmpty()) return false;
    }
    const bool ok = QFile::copy(source, target);
    if (ok) {
        QFile::setPermissions(target, QFileInfo(source).permissions());
        if (!backup.isEmpty()) QFile::remove(backup);
        return true;
    }
    // QFile::copy 在目标已被外部抢先创建时也会失败；此处不能删除 target，
    // 否则会误删不属于本任务的竞态文件。Qt 会清理自身创建的失败副本。
    if (!backup.isEmpty()) QFile::rename(backup, target);
    return false;
}

bool moveWithRollback(const QString& source, const QString& target,
                      bool overwrite) {
    QString backup;
    if (overwrite) {
        backup = backupAside(target);
        if (backup.isEmpty()) return false;
    }
    if (QFile::rename(source, target)) {
        if (!backup.isEmpty()) QFile::remove(backup);
        return true;
    }
    if (!QFile::copy(source, target)) {
        // 与 copyWithRollback 同理：失败目标可能是规划后的外部新文件。
        if (!backup.isEmpty()) QFile::rename(backup, target);
        return false;
    }
    QFile::setPermissions(target, QFileInfo(source).permissions());
    if (QFile::remove(source)) {
        if (!backup.isEmpty()) QFile::remove(backup);
        return true;
    }
    // 跨卷复制成功但删源失败：撤掉新副本并恢复旧目标，维持“移动”原子语义。
    QFile::remove(target);
    if (!backup.isEmpty()) QFile::rename(backup, target);
    return false;
}

}  // namespace

FileBrowserWindow::FileBrowserWindow(janus::core::ICoreContext* ctx, QWidget* parent)
    : QMainWindow(parent), d(std::make_unique<Impl>()) {
    d->q = this;
    d->ctx = ctx;
    d->initViewsAndModel();
    d->setupMenus();
    d->setupBrowseToolbar();
    d->setupCentralLayout();
    d->setupLibrarySubsystem();
    d->setupKeywordAndFilterConnections();
    d->setupArchiveAndModelConnections();
    d->setupThemeAndFavorites();

    setWindowTitle(tr("文件浏览"));
    resize(1200, 760);
}

void FileBrowserWindow::Impl::initViewsAndModel() {
    fileOpPool.setMaxThreadCount(1);
    fileOpPool.setExpiryTimeout(-1);
    libraryScanPool.setMaxThreadCount(1);
    libraryScanPool.setExpiryTimeout(-1);

    janus::core::IImageSourceRegistry* sources = ctx ? ctx->imageSources() : nullptr;

    // ── 数据引擎 + 缩略图加载器(QObject,parent=q) ──
    model  = new BrowseModel(sources, q);
    loader = new ThumbnailLoader(sources, q);

    // ── 视图部件 ──
    grid = new ThumbnailGridView;
    grid->setLoader(loader);
    grid->setModel(model);

    details = new BrowseDetailsView;
    details->setModel(model);
    // 片4:详情视图独立缩略 loader(与网格共享会互清 pending)。
    details->setThumbnailLoader(
        new ThumbnailLoader(ctx ? ctx->imageSources() : nullptr));

    crumbs = new BreadcrumbBar;
    tree   = new FolderTreePanel;
    libPanel = new LibraryLocationsPanel;
    kwPanel  = new LibraryKeywordsPanel;
    filterBar = new LibraryFilterBar;
    filterBar->hide();
    info   = new FileInfoPanel;
    // B1b:信息面板评分星写 CullStore(compareCull 键,与对比选片互通)。
    cull = std::make_unique<CullStore>(ctx ? ctx->config() : nullptr);
    info->setCullStore(cull.get());
    // F27 片5:面板视频元数据解析走模型旁表(单一真源,设计 T4)。
    info->setVideoMetaResolver([this](const QString& p) {
        return model ? model->videoMetaFor(p)
                     : janus::core::VideoMeta{};
    });
    // B5-T3: XMP 旁车缺省回退自图库索引与 CullStore,写回成功后同步回索引与关键词树。
    info->setMetadataFallbackResolver([this](const QString& p) {
        janus::core::XmpMetadata m;
        if (cull) {
            cull->reload();
            m.rating = cull->record(p).rating;
        }
        if (libraryStore && libraryStore->isOpen()) {
            if (const auto rec = libraryStore->fileByPath(p)) {
                if (m.rating == 0) m.rating = rec->rating;
                m.title = rec->title;
                m.description = rec->description;
            }
            for (const auto& kw : libraryStore->keywordsForFile(p))
                m.hierarchicalKeywords.push_back(kw.fullPath);
        }
        return m;
    });
    QObject::connect(info, &FileInfoPanel::metadataSaved, q,
            [this](const QString& path, const janus::core::XmpMetadata& meta) {
                if (cull) cull->setRating(path, meta.rating);
                if (grid) grid->setRating(path, meta.rating);
                if (libraryStore && libraryStore->isOpen()) {
                    int verdict = 0;
                    if (cull) {
                        verdict = int(cull->record(path).verdict);
                    } else if (const auto existingRec = libraryStore->fileByPath(path)) {
                        verdict = existingRec->verdict;
                    }
                    if (libraryStore->setFileMetadata(
                            path, meta.rating, verdict, meta.title, meta.description)) {
                        const auto prevKws = libraryStore->keywordsForFile(path);
                        QVector<qint64> prevIds;
                        for (const auto& k : prevKws) prevIds.push_back(k.id);
                        if (!prevIds.isEmpty())
                            libraryStore->removeKeywordsFromFiles({path}, prevIds);
                        QVector<qint64> newIds;
                        for (const QString& h : meta.hierarchicalKeywords) {
                            const qint64 kid = libraryStore->ensureKeywordPath(h);
                            if (kid > 0 && !newIds.contains(kid)) newIds.push_back(kid);
                        }
                        if (!newIds.isEmpty())
                            libraryStore->addKeywordsToFiles({path}, newIds);
                        refreshKeywordsAndViews();
                    }
                }
            });

    viewStack = new QStackedWidget;
    viewStack->addWidget(grid);      // index 0
    viewStack->addWidget(details);   // index 1
    statePage = new BrowseStatePage;
    viewStack->addWidget(statePage); // index 2(B5-03/05)
}

void FileBrowserWindow::Impl::activate(const QString& activatedPath) {
    // 拷贝:activatedPath 可能是 m_focusPath 的引用,setDirectory 的同步 reset 会清空它。
    const QString path = activatedPath;
    BrowseModel::Entry e;
    if (entryByPath(model, path, e)) {
        // F21 片4:激活按 kind 分流(设计 Kind 矩阵)。
        if (e.kind == BrowseModel::Kind::Archive) {
            model->enterArchive(path);   // 进入压缩包
            return;
        }
        if (e.kind == BrowseModel::Kind::ArchiveDir) {
            model->setArchiveInnerDir(path);   // path=relPath(虚拟身份)
            return;
        }
        if (e.isFolder) {
            q->setDirectory(path);             // 进入文件夹
            return;
        }
        // F27 片5:视频 → 系统播放器(组装层接;看图窗不解视频)。
        if (e.kind == BrowseModel::Kind::Video) {
            emit q->openVideoExternallyRequested(path);
            return;
        }
        if (model->isArchiveMode()) {
            // 归档内图片:交看图窗以 archive 上下文打开并定位(双凭)。
            const QString inner = model->archiveInnerDir();
            const QString dp = inner.isEmpty()
                ? e.name : inner + QLatin1Char('/') + e.name;
            emit q->openArchiveImageRequested(model->archivePath(),
                                              e.naturalId, dp);
            return;
        }
    }
    emit q->openImageRequested(path);          // 磁盘图片/未知 → 交看图窗
}

void FileBrowserWindow::Impl::setupMenus() {
    // ── 菜单栏 ──
    QMenu* fileMenu = q->menuBar()->addMenu(FileBrowserWindow::tr("文件"));
    QAction* openDirAct = fileMenu->addAction(FileBrowserWindow::tr("打开文件夹…"));
    QObject::connect(openDirAct, &QAction::triggered, q, [this] {
        const QString start = model ? model->currentDir() : QString();
        const QString dir = QFileDialog::getExistingDirectory(q, FileBrowserWindow::tr("选择文件夹"), start);
        if (!dir.isEmpty())
            q->setDirectory(dir);
    });
    openInViewerAct = fileMenu->addAction(FileBrowserWindow::tr("在看图中打开"));
    QObject::connect(openInViewerAct, &QAction::triggered, q, [this] {
        if (!focusPath.isEmpty()) activate(focusPath);
    });
    openInNewTabAct = fileMenu->addAction(qtTrId("在新标签页中打开"));
    openInNewTabAct->setObjectName(QStringLiteral("fbOpenInNewTab"));
    QObject::connect(openInNewTabAct, &QAction::triggered, q, [this] {
        if (!model || model->isArchiveMode() || focusPath.isEmpty()) return;
        const QFileInfo fi(focusPath);
        if (fi.isFile()) emit q->openImageInNewTabRequested(focusPath);
    });
    QAction* metadataPrivacyAct = fileMenu->addAction(qtTrId("隐私擦除与 EXIF 编辑…"));
    metadataPrivacyAct->setObjectName(QStringLiteral("fbMetadataPrivacy"));
    QObject::connect(metadataPrivacyAct, &QAction::triggered, q, [this] {
        if (!model || model->isArchiveMode() || focusPath.isEmpty()) return;
        const QFileInfo fi(focusPath);
        if (!fi.isFile()) return;
        MetadataPrivacyDialog dlg(focusPath, q);
        dlg.exec();
        if (dlg.modifiedInPlace()) {
            if (ctx && ctx->document()) ctx->document()->invalidate(focusPath);
            refreshFocusedEntry();
        }
    });
    QAction* dupCleanerAct = fileMenu->addAction(qtTrId("重复与相似图片清理…"));
    dupCleanerAct->setObjectName(QStringLiteral("fbDuplicateCleaner"));
    QObject::connect(dupCleanerAct, &QAction::triggered, q, [this] {
        const QString dir = (model && !model->isArchiveMode())
                                ? model->currentDir()
                                : QString();
        if (duplicateCleaner) {
            if (!dir.isEmpty() && !duplicateCleaner->isScanning()) {
                duplicateCleaner->setDirectory(dir);
            }
            duplicateCleaner->raise();
            duplicateCleaner->activateWindow();
            return;
        }
        auto* win = new DuplicateCleanerWindow(ctx, dir, q);
        win->setAttribute(Qt::WA_DeleteOnClose);
        duplicateCleaner = win;
        QObject::connect(win, &DuplicateCleanerWindow::openImageRequested, q,
                &FileBrowserWindow::openImageRequested);
        QObject::connect(win, &DuplicateCleanerWindow::filesMovedToTrash, q, [this] {
            if (model && !model->isArchiveMode() && !model->currentDir().isEmpty()) {
                model->setDirectory(model->currentDir());
            }
        });
        win->show();
    });
    QAction* shotLibAct = fileMenu->addAction(qtTrId("截屏专栏…"));
    shotLibAct->setObjectName(QStringLiteral("fbScreenshotLibrary"));
    QObject::connect(shotLibAct, &QAction::triggered, q, [this] {
        if (ctx && ctx->eventBus()) {
            ctx->eventBus()->publish(
                QString::fromUtf8(janus::uikit::screenshot_topics::kScreenshotLibraryOpen), {});
        }
    });
    fileMenu->addSeparator();

    renameAct = fileMenu->addAction(FileBrowserWindow::tr("重命名…"));
    renameAct->setObjectName(QStringLiteral("fbRename"));
    renameAct->setShortcut(QKeySequence(Qt::Key_F2));
    QObject::connect(renameAct, &QAction::triggered, q, [this] { renameSelectedFile(); });

    copyAct = fileMenu->addAction(FileBrowserWindow::tr("复制到文件夹…"));
    copyAct->setObjectName(QStringLiteral("fbCopyTo"));
    QObject::connect(copyAct, &QAction::triggered, q, [this] { runTransfer(false); });
    moveAct = fileMenu->addAction(FileBrowserWindow::tr("移动到文件夹…"));
    moveAct->setObjectName(QStringLiteral("fbMoveTo"));
    QObject::connect(moveAct, &QAction::triggered, q, [this] { runTransfer(true); });

    fileMenu->addSeparator();
    // A5:删除选择集中的磁盘文件；回收站/永久按 ui/general/deleteMode。
    deleteAct = fileMenu->addAction(FileBrowserWindow::tr("删除"));
    deleteAct->setObjectName(QStringLiteral("fbDelete"));
    deleteAct->setShortcut(QKeySequence::Delete);
    QObject::connect(deleteAct, &QAction::triggered, q, [this] { deleteSelectedFiles(); });

    QObject::connect(grid, &ThumbnailGridView::contextMenuRequested, q,
            [this](const QPoint& globalPos, const QString& path) { showFileContextMenu(globalPos, path); });
    QObject::connect(details, &BrowseDetailsView::contextMenuRequested, q,
            [this](const QPoint& globalPos, const QString& path) { showFileContextMenu(globalPos, path); });
    fileMenu->addSeparator();
    QAction* closeAct = fileMenu->addAction(FileBrowserWindow::tr("关闭"));
    QObject::connect(closeAct, &QAction::triggered, q, [this] { q->close(); });

    QMenu* viewMenu = q->menuBar()->addMenu(FileBrowserWindow::tr("查看"));
    auto* viewGroup = new QActionGroup(q);
    viewGroup->setExclusive(true);
    menuGridAct = viewMenu->addAction(FileBrowserWindow::tr("网格视图"));
    menuGridAct->setCheckable(true);
    menuGridAct->setChecked(true);
    viewGroup->addAction(menuGridAct);
    menuDetailsAct = viewMenu->addAction(FileBrowserWindow::tr("详情视图"));
    menuDetailsAct->setCheckable(true);
    viewGroup->addAction(menuDetailsAct);
    QObject::connect(menuGridAct, &QAction::triggered, q, [this](bool on) {
        if (on) viewStack->setCurrentIndex(0);
    });
    QObject::connect(menuDetailsAct, &QAction::triggered, q, [this](bool on) {
        if (on) viewStack->setCurrentIndex(1);
    });

    viewMenu->addSeparator();
    menuInfoAct = viewMenu->addAction(FileBrowserWindow::tr("信息面板"));
    menuInfoAct->setCheckable(true);
    menuInfoAct->setChecked(true);
    QObject::connect(menuInfoAct, &QAction::toggled, q, [this](bool on) {
        info->setVisible(on);
        if (toolbarInfoAct && toolbarInfoAct->isChecked() != on)
            toolbarInfoAct->setChecked(on);
    });

    viewMenu->addSeparator();
    auto* themeGroup = new QActionGroup(q);
    themeGroup->setExclusive(true);
    QAction* lightAct = viewMenu->addAction(FileBrowserWindow::tr("浅色主题"));
    lightAct->setCheckable(true);
    themeGroup->addAction(lightAct);
    QAction* darkAct = viewMenu->addAction(FileBrowserWindow::tr("深色主题"));
    darkAct->setCheckable(true);
    themeGroup->addAction(darkAct);
    if (auto* ts = (ctx && ctx->services())
                       ? ctx->services()->get<janus::plugin::IThemeService>()
                       : nullptr) {
        lightAct->setChecked(ts->mode() == janus::plugin::ThemeMode::Light);
        darkAct->setChecked(ts->mode() == janus::plugin::ThemeMode::Dark);
    } else {
        lightAct->setChecked(true);
    }
    QObject::connect(lightAct, &QAction::triggered, q,
            [this] { pickTheme(janus::plugin::ThemeMode::Light); });
    QObject::connect(darkAct, &QAction::triggered, q,
            [this] { pickTheme(janus::plugin::ThemeMode::Dark); });

    QMenu* helpMenu = q->menuBar()->addMenu(FileBrowserWindow::tr("帮助"));
    QAction* aboutAct = helpMenu->addAction(FileBrowserWindow::tr("关于"));
    QObject::connect(aboutAct, &QAction::triggered, q, [this] {
        QMessageBox::about(q, FileBrowserWindow::tr("关于 文件浏览"),
                           FileBrowserWindow::tr("JanusPic 文件浏览器\n按文件夹浏览图片,双击在看图窗中打开。"));
    });

    // ── 菜单栏角落快捷栏(看图模式 / 放映选中 / 主题切换),保持最小 ──
    auto* corner = new QToolBar(q);
    corner->setObjectName(QStringLiteral("fbCornerBar"));
    corner->setMovable(false);
    corner->setFloatable(false);
    QAction* quickViewAct = corner->addAction(FileBrowserWindow::tr("看图模式"));
    QObject::connect(quickViewAct, &QAction::triggered, q, [this] {
        if (!focusPath.isEmpty()) activate(focusPath);
    });
    // B2 放映选中:只消费网格/详情共享选择集，模型顺序决定播放顺序。
    slideshowAct = corner->addAction(FileBrowserWindow::tr("放映选中"));
    slideshowAct->setObjectName(QStringLiteral("fbSlideshow"));
    QObject::connect(slideshowAct, &QAction::triggered, q, [this] {
        auto* bus = ctx ? ctx->eventBus() : nullptr;
        if (!bus || !model) return;
        QStringList paths;
        int startIndex = 0;
        for (const auto& entry : entriesByPaths(model, selectedPaths)) {
            if (entry.kind != BrowseModel::Kind::Image
                && entry.kind != BrowseModel::Kind::Raw
                && entry.kind != BrowseModel::Kind::Gif)
                continue;
            if (entry.path == focusPath) startIndex = int(paths.size());
            paths << entry.path;
        }
        if (paths.isEmpty()) return;
        bus->publish(QString::fromUtf8(janus::core::topics::kSlideshowRequested),
                     {{QStringLiteral("paths"), paths},
                      {QStringLiteral("startIndex"), startIndex}});
    });
    QAction* quickThemeAct = corner->addAction(FileBrowserWindow::tr("主题切换"));
    QObject::connect(quickThemeAct, &QAction::triggered, q, [this] {
        if (auto* ts = (ctx && ctx->services())
                           ? ctx->services()->get<janus::plugin::IThemeService>()
                           : nullptr)
            pickTheme(ts->mode() == janus::plugin::ThemeMode::Light
                          ? janus::plugin::ThemeMode::Dark
                          : janus::plugin::ThemeMode::Light);
    });
    q->menuBar()->setCornerWidget(corner, Qt::TopRightCorner);
}

QVector<BrowseModel::Entry> FileBrowserWindow::Impl::selectedDiskEntries() const {
    QVector<BrowseModel::Entry> files;
    if (!model || model->isArchiveMode()) return files;
    for (const auto& entry : entriesByPaths(model, selectedPaths))
        if (!entry.isFolder) files.push_back(entry);
    return files;
}

void FileBrowserWindow::Impl::startFileJobs(BrowserFileOpKind kind,
                                            const QVector<BrowserFileJob>& jobs,
                                            const QString& openPath) {
    if (jobs.isEmpty() || fileOpRunning) return;
    fileOpRunning = true;
    fileOpCancel = std::make_shared<std::atomic_bool>(false);
    fileOpProgress = std::make_shared<std::atomic_int>(0);
    refreshSelectionUi();

    const bool deleting = kind == BrowserFileOpKind::DeleteTrash
        || kind == BrowserFileOpKind::DeletePermanent;
    const QString verb = kind == BrowserFileOpKind::Copy ? FileBrowserWindow::tr("复制")
        : kind == BrowserFileOpKind::Move ? FileBrowserWindow::tr("移动") : FileBrowserWindow::tr("删除");
    // B3-15 进度窗:标题 = 操作名;正文「正在移动 4 个文件到「精选」」;副行
    // 「首个 – 末个 → 目标目录」;进度条下「正在移动 IMG_4123.CR3(3 / 4)」+ 剩余时间 · 百分比。
    // 设计稿的取消后果说明不放(规则 6)。
    const int total = int(jobs.size());
    const QString first = QFileInfo(jobs.constFirst().source).fileName();
    const QString last = QFileInfo(jobs.constLast().source).fileName();
    const QString destDir = deleting ? QString()
        : QDir::toNativeSeparators(QFileInfo(jobs.constFirst().target).absolutePath());
    const QString title = kind == BrowserFileOpKind::Copy ? qtTrId("复制到文件夹")
        : kind == BrowserFileOpKind::Move ? qtTrId("移动到文件夹") : qtTrId("删除文件");
    const QString head = deleting
        ? qtTrId("正在删除 %1 个文件").arg(total)
        : qtTrId("正在%1 %2 个文件到「%3」").arg(verb).arg(total)
              .arg(QFileInfo(jobs.constFirst().target).absoluteDir().dirName());
    auto* progress = new ProgressDialog(title, head, q);
    progress->setObjectName(QStringLiteral("fbFileProgress"));
    const QString span = total > 1 ? first + QStringLiteral(" – ") + last : first;
    progress->setSub(deleting ? span : span + QStringLiteral(" → ") + destDir);
    progress->setRange(0, total);
    progress->setMinimumDuration(total > 1 ? 150 : 500);
    fileOpProgressDialog = progress;
    QObject::connect(progress, &ProgressDialog::canceled, q, [this, progress] {
        if (fileOpCancel)
            fileOpCancel->store(true, std::memory_order_release);
        progress->setHead(FileBrowserWindow::tr("正在停止文件操作…"));
    });
    auto* poll = new QTimer(progress);
    poll->setInterval(40);
    QStringList names;
    names.reserve(total);
    for (const BrowserFileJob& job : jobs) names.push_back(QFileInfo(job.source).fileName());
    QObject::connect(poll, &QTimer::timeout, progress, [this, progress, names, verb, total] {
        if (!fileOpProgress) return;
        const int done = fileOpProgress->load(std::memory_order_acquire);
        if (done == progress->value() && !progress->property("detailSet").isNull()) return;
        progress->setProperty("detailSet", true);
        progress->setValue(done);
        const int cur = std::min(done, total - 1);
        progress->setDetail(qtTrId("正在%1 %2（%3 / %4）")
                                .arg(verb, names.at(cur)).arg(cur + 1).arg(total));
    });
    poll->start();

    auto* watcher = new QFutureWatcher<BrowserFileOpResult>(q);
    fileOpWatcher = watcher;
    QObject::connect(watcher, &QFutureWatcher<BrowserFileOpResult>::finished, q,
            [this, watcher, progress, openPath, deleting] {
        const BrowserFileOpResult result = watcher->result();
        watcher->deleteLater();
        if (fileOpWatcher == watcher) fileOpWatcher = nullptr;
        if (progress) {
            progress->setValue(progress->maximum());
            progress->finish();
            progress->deleteLater();
        }
        fileOpProgressDialog = nullptr;
        fileOpRunning = false;

        auto* document = ctx ? ctx->document() : nullptr;
        if (document && !document->isOpen() && !openPath.isEmpty()
            && (result.kind == BrowserFileOpKind::Move || deleting)) {
            const bool completed = std::any_of(
                result.succeeded.cbegin(), result.succeeded.cend(),
                [&openPath](const QString& path) { return sameDiskPath(path, openPath); });
            if (!completed && QFileInfo::exists(openPath)) {
                // 取消/失败：恢复原图；不要覆盖操作期间用户主动打开的新图。
                document->open(openPath);
            } else if (completed) {
                // 成功：与看图窗文件操作一致，在源目录续看最近邻，而不是
                // 跳到目标文件夹。navigator 不是该源时不擅自改其上下文。
                if (auto* nav = ctx ? ctx->navigator() : nullptr;
                    nav && sameDiskPath(nav->currentPath(), openPath)) {
                    nav->refresh();
                    const QString next = nav->currentPath();
                    if (!next.isEmpty()) document->open(next);
                }
            }
        }

        if (closeWhenIdle) {
            closeWhenIdle = false;
            QTimer::singleShot(0, q, &QWidget::close);
            return;
        }

        if (result.kind == BrowserFileOpKind::Move || deleting) {
            if (model && !model->currentDir().isEmpty())
                q->setDirectory(model->currentDir());
        }
        const QString doneVerb = result.kind == BrowserFileOpKind::Copy ? FileBrowserWindow::tr("复制")
            : result.kind == BrowserFileOpKind::Move ? FileBrowserWindow::tr("移动") : FileBrowserWindow::tr("删除");
        q->statusBar()->showMessage(
            result.cancelled
                ? FileBrowserWindow::tr("已取消 · 已%1 %2 个文件").arg(doneVerb).arg(result.succeeded.size())
                : FileBrowserWindow::tr("已%1 %2 个文件").arg(doneVerb).arg(result.succeeded.size()),
            5000);
        if (!result.failed.isEmpty()) {
            // B5-04 部分失败:品牌对话框逐项列出没完成的文件,可复制列表。
            BrandDialog::Frame frame;
            frame.title = FileBrowserWindow::tr("%1 — 已完成").arg(doneVerb);
            frame.heading = FileBrowserWindow::tr("已%1 %2 个 · 失败 %3 个").arg(doneVerb)
                                .arg(result.succeeded.size()).arg(result.failed.size());
            frame.iconId = QStringLiteral("alert");
            frame.tone = BrandDialog::Tone::Warning;
            frame.width = 600;
            frame.part = QStringLiteral("fbPartial");
            ChoiceDialog box(frame,
                {{FileBrowserWindow::tr("复制列表"), BrandDialog::ButtonKind::Secondary, QStringLiteral("fbPartialCopy"), 2, true},
                 {FileBrowserWindow::tr("关闭"), BrandDialog::ButtonKind::Primary, QStringLiteral("fbPartialClose"), 0}},
                themeModeOf(q), q);
            box.setObjectName(QStringLiteral("fbPartialResult"));
            for (const QString& path : result.failed.mid(0, 12))
                box.addField(FileBrowserWindow::tr("失败"), QFileInfo(path).fileName());
            if (box.exec() == 2)
                QGuiApplication::clipboard()->setText(result.failed.join(QLatin1Char('\n')));
        }
        refreshSelectionUi();
    });

    const auto cancelled = fileOpCancel;
    const auto currentProgress = fileOpProgress;
    watcher->setFuture(QtConcurrent::run(
        &fileOpPool, [kind, jobs, cancelled, currentProgress] {
            BrowserFileOpResult result;
            result.kind = kind;
            for (const BrowserFileJob& job : jobs) {
                if (cancelled->load(std::memory_order_acquire)) {
                    result.cancelled = true;
                    break;
                }
                bool ok = false;
                try {
                    switch (kind) {
                    case BrowserFileOpKind::Copy:
                        ok = copyWithRollback(job.source, job.target, job.overwrite);
                        break;
                    case BrowserFileOpKind::Move:
                        ok = moveWithRollback(job.source, job.target, job.overwrite);
                        break;
                    case BrowserFileOpKind::DeleteTrash:
                        ok = QFile::moveToTrash(job.source);
                        break;
                    case BrowserFileOpKind::DeletePermanent:
                        ok = QFile::remove(job.source);
                        break;
                    }
                } catch (...) {
                    ok = false;
                }
                if (ok) {
                    result.succeeded.push_back(job.source);
                } else {
                    result.failed.push_back(job.source);
                }
                currentProgress->fetch_add(1, std::memory_order_acq_rel);
            }
            return result;
        }));
}

void FileBrowserWindow::Impl::renameSelectedFile() {
    if (fileOpRunning || fileOpPreparing) return;
    const QScopedValueRollback preparing(fileOpPreparing, true);
    const auto files = selectedDiskEntries();
    if (files.size() != 1) return;
    const QFileInfo source(files.first().path);

    // B2-11:与主窗口同一个重命名框(扩展名固定,不合法 / 同名就留在框里改)。
    RenameDialog dialog(source.filePath(), themeModeOf(q), q);
    dialog.setObjectName(QStringLiteral("fbRenameDialog"));
    if (dialog.exec() != QDialog::Accepted) return;
    const QString name = dialog.newFileName();
    if (name == source.fileName()) return;
    const QString target = source.dir().absoluteFilePath(name);

    if (!confirmAffectedDocument(ctx, {source.filePath()})
        || !QFileInfo(source.filePath()).isFile()) return;
    auto* document = ctx ? ctx->document() : nullptr;
    const bool wasOpen = document && document->isOpen()
        && sameDiskPath(document->currentPath(), source.filePath());
    if (wasOpen) document->close();
    if (document) document->invalidate(source.filePath());
    if (!QFile::rename(source.filePath(), target)) {
        if (wasOpen && document) document->open(source.filePath());
        QMessageBox::warning(q, FileBrowserWindow::tr("重命名失败"),
                             FileBrowserWindow::tr("无法重命名：%1")
                                 .arg(QDir::toNativeSeparators(source.filePath())));
        return;
    }
    if (wasOpen && document) document->open(target);
    q->statusBar()->showMessage(
        FileBrowserWindow::tr("已重命名：%1 → %2").arg(source.fileName(), name), 4000);
    q->setDirectory(model->currentDir());
}

void FileBrowserWindow::Impl::runTransfer(bool move) {
    if (fileOpRunning || fileOpPreparing) return;
    const QScopedValueRollback preparing(fileOpPreparing, true);
    const auto files = selectedDiskEntries();
    if (files.isEmpty()) return;
    auto* config = ctx ? ctx->config() : nullptr;
    const QString last = config
        ? config->get(QStringLiteral("ui/file/lastCopyTargetDir"), QString()).toString()
        : QString();
    const QString dir = QFileDialog::getExistingDirectory(
        q, move ? FileBrowserWindow::tr("移动到文件夹") : FileBrowserWindow::tr("复制到文件夹"), last);
    if (dir.isEmpty()) return;
    if (config) config->set(QStringLiteral("ui/file/lastCopyTargetDir"), dir);

    const QString destination = QFileInfo(dir).canonicalFilePath();
    const QString sourceDir = QFileInfo(files.first().path).dir().canonicalPath();
    if (destination.isEmpty() || sourceDir.isEmpty()
        || QString::compare(destination, sourceDir, Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(q, move ? FileBrowserWindow::tr("移动到文件夹") : FileBrowserWindow::tr("复制到文件夹"),
                             FileBrowserWindow::tr("目标不能是当前文件夹。"));
        return;
    }

    ConflictPolicy policy = ConflictPolicy::Ask;
    ConflictBatch batch;
    batch.move = move;
    batch.files = int(files.size());
    for (const auto& entry : files)
        if (QFileInfo::exists(QDir(dir).absoluteFilePath(QFileInfo(entry.path).fileName())))
            ++batch.total;
    QVector<BrowserFileJob> jobs;
    jobs.reserve(files.size());
    for (const auto& entry : files) {
        const QFileInfo source(entry.path);
        bool overwrite = false;
        bool cancelled = false;
        const QString target = resolveTransferTarget(
            q, config, dir, source, policy, batch, &overwrite, &cancelled);
        if (cancelled) return;   // 预规划阶段尚未写盘，取消即整批零动作
        if (!target.isEmpty()) jobs.push_back({source.filePath(), target, overwrite});
    }
    if (jobs.isEmpty()) return;

    QStringList affectedPaths;
    for (const auto& job : jobs) {
        if (move) affectedPaths.append(job.source);
        if (job.overwrite) affectedPaths.append(job.target);
    }
    if (!confirmAffectedDocument(ctx, affectedPaths)) return;
    for (const auto& job : jobs)
        if (!QFileInfo(job.source).isFile()) return;

    auto* document = ctx ? ctx->document() : nullptr;
    const QString currentPath = document ? document->currentPath() : QString();
    const bool movingOpen = move && !currentPath.isEmpty()
        && std::any_of(jobs.begin(), jobs.end(), [&currentPath](const auto& job) {
               return sameDiskPath(job.source, currentPath);
           });
    if (movingOpen) document->close();
    if (move && document)
        for (const auto& job : jobs) document->invalidate(job.source);
    startFileJobs(move ? BrowserFileOpKind::Move : BrowserFileOpKind::Copy,
                  jobs, movingOpen ? currentPath : QString());
}

void FileBrowserWindow::Impl::deleteSelectedFiles() {
    if (fileOpRunning || fileOpPreparing) return;
    const QScopedValueRollback preparing(fileOpPreparing, true);
    const auto files = selectedDiskEntries();
    if (files.isEmpty()) return;
    auto* cfg = ctx ? ctx->config() : nullptr;
    const bool permanent = cfg
        && cfg->get(QStringLiteral("ui/general/deleteMode"),
                    QStringLiteral("trash")).toString()
               == QLatin1String("permanent");
    QStringList affectedPaths;
    for (const auto& entry : files) affectedPaths.append(entry.path);
    if (!confirmAffectedDocument(ctx, affectedPaths)) return;
    for (const auto& entry : files)
        if (!QFileInfo(entry.path).isFile()) return;
    // B2-11:单个、多个都确认(与主窗口同序:先处理未保存编辑,再确认删除);
    // 永久删除一律确认,回收站可「不再询问」。
    QStringList names;
    for (const auto& entry : files) names.append(QFileInfo(entry.path).fileName());
    if (!confirmFileDelete(q, themeModeOf(q), names, permanent, cfg)) return;
    auto* document = ctx ? ctx->document() : nullptr;
    const QString openPath = document ? document->currentPath() : QString();
    bool reopenViewer = false;
    for (const auto& entry : files)
        if (sameDiskPath(entry.path, openPath)) reopenViewer = true;
    if (reopenViewer) document->close();
    if (document)
        for (const auto& entry : files) document->invalidate(entry.path);

    QVector<BrowserFileJob> jobs;
    jobs.reserve(files.size());
    for (const auto& entry : files) jobs.push_back({entry.path, {}, false});
    startFileJobs(permanent ? BrowserFileOpKind::DeletePermanent
                            : BrowserFileOpKind::DeleteTrash,
                  jobs, reopenViewer ? openPath : QString());
}

void FileBrowserWindow::Impl::showFileContextMenu(const QPoint& globalPos, const QString& path) {
    if (path.isEmpty()) return;
    QMenu menu(q);
    menu.addAction(openInViewerAct);
    if (openInNewTabAct && openInNewTabAct->isEnabled()) menu.addAction(openInNewTabAct);
    // B5-04:多选时右键也能直接放映选中。
    if (selectedPaths.size() > 1 && slideshowAct) menu.addAction(slideshowAct);
    menu.addSeparator();
    menu.addAction(renameAct);
    menu.addAction(copyAct);
    menu.addAction(moveAct);
    menu.addSeparator();
    menu.addAction(deleteAct);
    menu.exec(globalPos);
}

void FileBrowserWindow::Impl::pickTheme(janus::plugin::ThemeMode mode) {
    // 手选主题:与主窗口「视图 ▸ 主题」同一口径——退出跟随使用模式与跟随系统,
    // 否则下次切模式又被换回去。
    if (auto* cfg = ctx ? ctx->config() : nullptr) {
        cfg->set(QStringLiteral("ui/theme/followMode"), false);
        cfg->set(QStringLiteral("ui/theme/followSystem"), false);
    }
    if (auto* ts = (ctx && ctx->services())
                       ? ctx->services()->get<janus::plugin::IThemeService>()
                       : nullptr)
        ts->setMode(mode);
}

void FileBrowserWindow::Impl::setupBrowseToolbar() {
    // ── 浏览工具栏 ──
    QToolBar* nav = q->addToolBar(FileBrowserWindow::tr("浏览"));
    nav->setObjectName(QStringLiteral("fbToolbar"));   // 复核修正(中):选择器限定
    nav->setMovable(false);
    if (const auto chrome = UiShellRegistry::windowChromeBridge();
        chrome && chrome->usesCustomFramelessChrome() && chrome->usesNativeTrafficLights()
        && q->menuBar()->isNativeMenuBar()
        && QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0) {
        auto* trafficSpacer = new QWidget(nav);
        trafficSpacer->setObjectName(QStringLiteral("fbTrafficLightSpacer"));
        trafficSpacer->setFixedSize(72, 1);
        trafficSpacer->setAttribute(Qt::WA_TransparentForMouseEvents);
        trafficSpacer->setStyleSheet(QStringLiteral("background: transparent;"));
        nav->addWidget(trafficSpacer);
        nav->setMinimumHeight(34);
    }
    // 片7:后退/前进接历史双栈(资源管理器语义);Alt+←/→(标准 Back/
    // Forward 键)全窗生效。
    // 历史移动共用:flag 经 RAII 复位(setDirectory 异常也不残留)。
    const auto navigateHistory = [this](const QString& target) {
        if (target.isEmpty()) return;
        navigatingHistory = true;
        const auto guard = qScopeGuard([this] { navigatingHistory = false; });
        q->setDirectory(target);
    };
    backAct = nav->addAction(FileBrowserWindow::tr("后退"));
    backAct->setProperty("fbIcon", QStringLiteral("prev"));
    backAct->setShortcut(QKeySequence::Back);
    backAct->setShortcutContext(Qt::WindowShortcut);
    backAct->setEnabled(false);
    QObject::connect(backAct, &QAction::triggered, q,
            [this, navigateHistory] { navigateHistory(history.goBack()); });
    q->addAction(backAct);
    fwdAct = nav->addAction(FileBrowserWindow::tr("前进"));
    fwdAct->setProperty("fbIcon", QStringLiteral("next"));
    fwdAct->setShortcut(QKeySequence::Forward);
    fwdAct->setShortcutContext(Qt::WindowShortcut);
    fwdAct->setEnabled(false);
    QObject::connect(fwdAct, &QAction::triggered, q,
            [this, navigateHistory] { navigateHistory(history.goForward()); });
    q->addAction(fwdAct);
    QAction* upAct = nav->addAction(FileBrowserWindow::tr("向上"));
    upAct->setProperty("fbIcon", QStringLiteral("arrow-up"));
    upAct->setToolTip(FileBrowserWindow::tr("向上一级 (Alt+↑)"));
    QObject::connect(upAct, &QAction::triggered, q, [this] {
        const QString cur = model ? model->currentDir() : QString();
        if (cur.isEmpty())
            return;
        QDir dir(cur);
        if (dir.cdUp())
            q->setDirectory(dir.absolutePath());
    });
    QAction* refreshAct = nav->addAction(FileBrowserWindow::tr("刷新"));
    refreshAct->setProperty("fbIcon", QStringLiteral("refresh"));
    refreshAct->setToolTip(FileBrowserWindow::tr("刷新 (F5)"));
    QObject::connect(refreshAct, &QAction::triggered, q, [this] {
        const QString cur = model ? model->currentDir() : QString();
        if (!cur.isEmpty())
            q->setDirectory(cur);
    });

    nav->addSeparator();
    nav->addWidget(crumbs);
    nav->addSeparator();

    // F27 片5:类型过滤段 全部|图片|视频(设计 T6;文件夹/压缩包恒显——
    // 过滤只作用文件条目,归档态整段置灰强制 All)。
    kindCombo = new QComboBox;
    kindCombo->setObjectName(QStringLiteral("fbKindFilter"));
    kindCombo->addItem(FileBrowserWindow::tr("全部"), int(BrowseModel::KindFilter::All));
    kindCombo->addItem(FileBrowserWindow::tr("图片"), int(BrowseModel::KindFilter::Images));
    kindCombo->addItem(FileBrowserWindow::tr("视频"), int(BrowseModel::KindFilter::Videos));
    nav->addWidget(kindCombo);
    QObject::connect(kindCombo, qOverload<int>(&QComboBox::currentIndexChanged), q,
            [this](int) {
                model->setKindFilter(BrowseModel::KindFilter(
                    kindCombo->currentData().toInt()));
            });

    // 排序:名称/日期/大小/类型
    sortCombo = new QComboBox;
    sortCombo->addItem(FileBrowserWindow::tr("名称"), int(BrowseModel::SortMode::Name));
    sortCombo->addItem(FileBrowserWindow::tr("修改日期"), int(BrowseModel::SortMode::Date));
    sortCombo->addItem(FileBrowserWindow::tr("大小"), int(BrowseModel::SortMode::Size));
    sortCombo->addItem(FileBrowserWindow::tr("类型"), int(BrowseModel::SortMode::Type));
    sortCombo->setCurrentIndex(1);   // 默认日期(模型默认 Date 降序)
    nav->addWidget(sortCombo);
    sortDescAct = nav->addAction(FileBrowserWindow::tr("降序"));
    sortDescAct->setProperty("fbIcon", QStringLiteral("arrow-down"));
    sortDescAct->setCheckable(true);
    sortDescAct->setChecked(true);
    auto applySort = [this] {
        const auto mode = BrowseModel::SortMode(
            sortCombo->currentData().toInt());
        model->setSort(mode, sortDescAct->isChecked());
    };
    QObject::connect(sortCombo, qOverload<int>(&QComboBox::currentIndexChanged), q,
            [applySort](int) { applySort(); });
    QObject::connect(sortDescAct, &QAction::toggled, q, [applySort](bool) { applySort(); });

    nav->addSeparator();
    // 搜索
    auto* search = new QLineEdit;
    search->setObjectName(QStringLiteral("fbSearch"));   // S-BROWSE 片2:QSS 段命中
    search->setPlaceholderText(FileBrowserWindow::tr("搜索…"));
    search->setClearButtonEnabled(true);
    searchBox = search;   // 换目录时更新「在「X」中搜索…」占位

    // 角落快捷:新建文件夹(设计;放映选中已落地于菜单栏角落快捷栏)。
    newFolderBtn = new QPushButton(FileBrowserWindow::tr("新建文件夹"), q);
    newFolderBtn->setObjectName(QStringLiteral("fbNewFolder"));
    newFolderBtn->setAutoDefault(false);
    QObject::connect(newFolderBtn, &QPushButton::clicked, q, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(
            q, FileBrowserWindow::tr("新建文件夹"), FileBrowserWindow::tr("名称:"), QLineEdit::Normal,
            FileBrowserWindow::tr("新建文件夹"), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        QDir cur(model->currentDir());
        if (cur.exists(name)) {
            QMessageBox::warning(q, FileBrowserWindow::tr("新建文件夹"),
                                 FileBrowserWindow::tr("「%1」已存在。").arg(name));
            return;
        }
        if (cur.mkdir(name)) {
            q->setDirectory(model->currentDir());   // 重扫显示新文件夹
        } else {
            QMessageBox::warning(q, FileBrowserWindow::tr("新建文件夹"),
                                 FileBrowserWindow::tr("无法创建「%1」(无权限或名称非法)。").arg(name));
        }
    });
    search->setClearButtonEnabled(true);
    // 复核修正(中):宽度只此一处定界(设计 210px 档随字高),避免
    // fixed/min/max 互相打架。
    search->setMaximumWidth(230);   // B5-01 设计 230
    nav->addWidget(search);
    nav->addWidget(newFolderBtn);
    filterToggleAct = nav->addAction(FileBrowserWindow::tr("筛选"));
    filterToggleAct->setObjectName(QStringLiteral("fbFilterToggle"));
    filterToggleAct->setCheckable(true);
    filterToggleAct->setToolTip(FileBrowserWindow::tr("展开或收起图库组合筛选条"));
    QObject::connect(filterToggleAct, &QAction::toggled, q, [this](bool on) {
        if (filterBar) filterBar->setVisible(on);
    });
    QObject::connect(search, &QLineEdit::textChanged, q,
            [this](const QString& t) { model->setSearch(t); });

    nav->addSeparator();
    // 视图切换(网格/详情)— 与查看菜单同步
    QAction* viewToggleAct = nav->addAction(FileBrowserWindow::tr("网格/详情"));
    viewToggleAct->setProperty("fbIcon", QStringLiteral("layout-grid"));
    viewToggleAct->setCheckable(true);   // checked = 详情
    QObject::connect(viewToggleAct, &QAction::toggled, q, [this](bool detailsOn) {
        const int idx = detailsOn ? 1 : 0;
        lastViewIndex = idx;
        // 状态页在显示时只记下选择,状态解除后再切过去。
        if (viewStack->currentIndex() != idx && viewStack->currentIndex() != 2)
            viewStack->setCurrentIndex(idx);
    });
    // 反向同步:菜单切换时回写工具栏动作。
    QObject::connect(viewStack, &QStackedWidget::currentChanged, q,
            [this, viewToggleAct](int idx) {
                if (idx == 2) return;   // 状态页不改网格 / 详情的选择
                lastViewIndex = idx;
                const bool detailsOn = (idx == 1);
                if (viewToggleAct->isChecked() != detailsOn)
                    viewToggleAct->setChecked(detailsOn);
                if (menuDetailsAct && menuDetailsAct->isChecked() != detailsOn)
                    menuDetailsAct->setChecked(detailsOn);
                if (menuGridAct && menuGridAct->isChecked() == detailsOn)
                    menuGridAct->setChecked(!detailsOn);
            });

    nav->addSeparator();
    // 缩略图尺寸
    sizeSlider = new QSlider(Qt::Horizontal);
    sizeSlider->setRange(120, 260);   // 设计滑杆上限 260
    sizeSlider->setValue(168);
    sizeSlider->setMaximumWidth(70);
    sizeSlider->setToolTip(FileBrowserWindow::tr("缩略图大小 120–260"));
    sizeSlider->setAccessibleName(FileBrowserWindow::tr("缩略图大小"));
    nav->addWidget(sizeSlider);
    // B5-01:滑杆旁等宽数值。
    auto* sizeValue = new QLabel(QString::number(sizeSlider->value()));
    sizeValue->setObjectName(QStringLiteral("fbSizeValue"));
    const QFont sizeMono = janus::plugin::monoFont(sizeValue->font(), 12);
    sizeValue->setFont(sizeMono);
    sizeValue->setMinimumWidth(QFontMetrics(sizeMono).horizontalAdvance(QStringLiteral("260")) + 6);
    nav->addWidget(sizeValue);
    QObject::connect(sizeSlider, &QSlider::valueChanged, q, [this, sizeValue](int px) {
        grid->setCellSize(px);
        sizeValue->setText(QString::number(px));
    });

    nav->addSeparator();
    // 信息面板开关 — 与查看菜单同步
    toolbarInfoAct = nav->addAction(FileBrowserWindow::tr("信息面板"));
    toolbarInfoAct->setProperty("fbIcon", QStringLiteral("info"));
    toolbarInfoAct->setCheckable(true);
    toolbarInfoAct->setChecked(true);
    QObject::connect(toolbarInfoAct, &QAction::toggled, q, [this](bool on) {
        if (menuInfoAct && menuInfoAct->isChecked() != on)
            menuInfoAct->setChecked(on);   // 经 menuInfoAct 统一驱动 info 可见性
    });
}

void FileBrowserWindow::Impl::setupCentralLayout() {
    // ── 主体:树 | 视图栈 | 信息面板 ──
    // F21 片4:左栏堆叠(磁盘侧栏 ↔ 归档虚拟树,设计 §3.3);中央顶部插归档
    // 模式条(设计 #arcbar,仅归档模式可见)。
    diskSidebar = new QWidget;
    {
        auto* sideLay = new QVBoxLayout(diskSidebar);
        sideLay->setContentsMargins(0, 0, 0, 0);
        sideLay->setSpacing(0);

        auto* shotWrap = new QWidget(diskSidebar);
        shotWrap->setObjectName(QStringLiteral("fbScreenshotSidebarWrap"));
        shotWrap->setAttribute(Qt::WA_StyledBackground, true);
        auto* shotLay = new QHBoxLayout(shotWrap);
        shotLay->setContentsMargins(8, 8, 8, 4);
        shotLay->setSpacing(0);
        auto* shotBtn = new QPushButton(qtTrId("截屏专栏"), shotWrap);
        shotBtn->setObjectName(QStringLiteral("fbScreenshotLibraryBtn"));
        shotBtn->setAccessibleName(qtTrId("打开截屏专栏"));
        shotBtn->setCursor(Qt::PointingHandCursor);
        shotBtn->setAutoDefault(false);
        shotBtn->setIcon(janus::uikit::IconRepository::icon(
            QStringLiteral("screenshot"), QColor(64, 132, 214), 15));
        QObject::connect(shotBtn, &QPushButton::clicked, q, [this] {
            if (ctx && ctx->eventBus()) {
                ctx->eventBus()->publish(
                    QString::fromUtf8(janus::uikit::screenshot_topics::kScreenshotLibraryOpen), {});
            }
        });
        shotLay->addWidget(shotBtn, 1);

        sideLay->addWidget(shotWrap, 0);
        sideLay->addWidget(libPanel, 0);
        sideLay->addWidget(kwPanel, 0);
        sideLay->addWidget(tree, 1);
    }
    archiveTree = new ArchiveTreePanel;
    leftStack = new QStackedWidget;
    leftStack->addWidget(diskSidebar);   // index 0 = 磁盘(图库位置 + 目录树)
    leftStack->addWidget(archiveTree);   // index 1 = 归档
    arcBar = new ArchiveModeBar;
    arcBar->hide();
    auto* centerWrap = new QWidget;
    auto* centerLay = new QVBoxLayout(centerWrap);
    centerLay->setContentsMargins(0, 0, 0, 0);
    centerLay->setSpacing(0);
    centerLay->addWidget(arcBar);
    centerLay->addWidget(filterBar);
    // B5-04 多选操作条:「已选 N 项 · 大小」+ 复制到… / 移动到… / 删除 / 放映选中 / 取消选择。
    selBar = new QWidget;
    selBar->setObjectName(QStringLiteral("fbSelectionBar"));
    selBar->setAttribute(Qt::WA_StyledBackground, true);
    selBar->setAccessibleName(FileBrowserWindow::tr("多选操作"));
    {
        auto* sl = new QHBoxLayout(selBar);
        sl->setContentsMargins(16, 6, 16, 6);
        sl->setSpacing(6);
        selText = new QLabel(selBar);
        selText->setObjectName(QStringLiteral("fbSelectionText"));
        QFont bold = selText->font();
        bold.setWeight(QFont::DemiBold);
        selText->setFont(bold);
        sl->addWidget(selText);
        sl->addStretch(1);
        const auto actionButton = [this](const QString& text, QAction* act, const QString& name) {
            auto* b = new QPushButton(text, selBar);
            b->setObjectName(name);
            b->setAutoDefault(false);
            QObject::connect(b, &QPushButton::clicked, q, [act] { if (act && act->isEnabled()) act->trigger(); });
            return b;
        };
        sl->addWidget(actionButton(FileBrowserWindow::tr("复制到…"), copyAct, QStringLiteral("fbSelCopy")));
        sl->addWidget(actionButton(FileBrowserWindow::tr("移动到…"), moveAct, QStringLiteral("fbSelMove")));
        auto* del = actionButton(FileBrowserWindow::tr("删除"), deleteAct, QStringLiteral("fbSelDelete"));
        del->setProperty("janusDangerBtn", true);
        sl->addWidget(del);
        sl->addWidget(actionButton(FileBrowserWindow::tr("放映选中"), slideshowAct, QStringLiteral("fbSelSlideshow")));
        // B5-T2: 多选批量打标。
        selTagBtn = new QPushButton(FileBrowserWindow::tr("打标…"), selBar);
        selTagBtn->setObjectName(QStringLiteral("fbSelTag"));
        selTagBtn->setAutoDefault(false);
        QObject::connect(selTagBtn, &QPushButton::clicked, q, [this] {
            if (!libraryStore || !libraryStore->isOpen()) {
                QMessageBox::warning(q, FileBrowserWindow::tr("批量打标"), FileBrowserWindow::tr("图库索引当前不可用。"));
                return;
            }
            QStringList filePaths;
            for (const auto& entry : entriesByPaths(model, selectedPaths))
                if (!entry.isFolder) filePaths.push_back(entry.path);
            if (filePaths.isEmpty()) return;

            const auto kws = libraryStore->keywords();
            QStringList items;
            for (const auto& k : kws) items.push_back(k.fullPath);
            bool ok = false;
            const QString chosen = QInputDialog::getItem(
                q, FileBrowserWindow::tr("批量打标"), FileBrowserWindow::tr("输入或选择层级关键词（用 | 分隔层级）："),
                items, 0, true, &ok).trimmed();
            if (!ok || chosen.isEmpty()) return;

            QString err;
            const qint64 kid = libraryStore->ensureKeywordPath(chosen, &err);
            if (kid <= 0) {
                QMessageBox::warning(q, FileBrowserWindow::tr("批量打标"), err);
                return;
            }
            const int tagged = libraryStore->addKeywordsToFiles(filePaths, {kid}, &err);
            if (tagged <= 0) {
                QMessageBox::warning(q, FileBrowserWindow::tr("批量打标"), err);
                return;
            }
            refreshKeywordsAndViews();
            q->statusBar()->showMessage(FileBrowserWindow::tr("已为 %1 张图片添加关键词「%2」").arg(tagged).arg(chosen), 4000);
        });
        sl->addWidget(selTagBtn);
        // B9-09:选中的图带进批量处理(批处理插件订阅;同文件夹全部图一并带上,可在那边切回)。
        selBatch = new QPushButton(FileBrowserWindow::tr("批量处理…"), selBar);
        selBatch->setObjectName(QStringLiteral("fbSelBatch"));
        selBatch->setAutoDefault(false);
        QObject::connect(selBatch, &QPushButton::clicked, q, [this] {
            auto* bus = ctx ? ctx->eventBus() : nullptr;
            if (!bus || !model) return;
            const QSet<QString> wanted(selectedPaths.begin(), selectedPaths.end());
            QStringList selected, folder;
            for (int g = 0; g < model->groupCount(); ++g)
                for (int r = 0; r < model->itemCount(g); ++r) {
                    const auto& entry = model->entryAt(g, r);
                    if (entry.kind != BrowseModel::Kind::Image && entry.kind != BrowseModel::Kind::Raw
                        && entry.kind != BrowseModel::Kind::Gif)
                        continue;
                    folder << entry.path;
                    if (wanted.contains(entry.path)) selected << entry.path;
                }
            if (selected.isEmpty()) return;
            const QString dir = selected.isEmpty() ? QString() : QFileInfo(selected.first()).absolutePath();
            bus->publish(QString::fromUtf8(janus::core::topics::kBatchRequested),
                         {{QStringLiteral("paths"), selected},
                          {QStringLiteral("folderPaths"), folder},
                          {QStringLiteral("folderName"), QFileInfo(dir).fileName()}});
        });
        sl->addWidget(selBatch);
        auto* clearSel = new QPushButton(FileBrowserWindow::tr("取消选择"), selBar);
        clearSel->setObjectName(QStringLiteral("fbSelClear"));
        clearSel->setAutoDefault(false);
        QObject::connect(clearSel, &QPushButton::clicked, q, [this] {
            grid->selectPaths({}, QString());
            details->selectPaths({}, QString());
            selectedPaths.clear();
            refreshSelectionUi();
        });
        sl->addWidget(clearSel);
    }
    selBar->hide();
    centerLay->addWidget(selBar);
    centerLay->addWidget(viewStack, 1);
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(leftStack);
    splitter->addWidget(centerWrap);
    splitter->addWidget(info);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);   // 中央视图栈占据伸展空间
    splitter->setStretchFactor(2, 0);
    splitter->setSizes({232, 720, 288});   // B5-01 树 232 · 信息 288
    q->setCentralWidget(splitter);

    // ── 状态栏 ──
    statusLeft = new QLabel;
    statusLeft->setObjectName(QStringLiteral("fbStatusLeft"));
    statusRight = new QLabel;
    statusDisk = new QLabel;
    statusDisk->setObjectName(QStringLiteral("fbDisk"));
    q->statusBar()->addWidget(statusLeft, 1);
    q->statusBar()->addPermanentWidget(statusRight);
    q->statusBar()->addPermanentWidget(statusDisk);

    refreshSelectionUi();

    // ── 接线 ──
    QObject::connect(crumbs, &BreadcrumbBar::navigate, q, &FileBrowserWindow::setDirectory);
    QObject::connect(tree, &FolderTreePanel::navigate, q, &FileBrowserWindow::setDirectory);
}

void FileBrowserWindow::Impl::refreshSelectionUi() {
    const auto entries = entriesByPaths(model, selectedPaths);
    int files = 0;
    int images = 0;
    qint64 bytes = 0;
    for (const auto& entry : entries) {
        bytes += entry.bytes;
        if (!entry.isFolder) ++files;
        if (entry.kind == BrowseModel::Kind::Image
            || entry.kind == BrowseModel::Kind::Raw
            || entry.kind == BrowseModel::Kind::Gif)
            ++images;
    }
    const bool archive = model && model->isArchiveMode();
    const bool idle = !fileOpRunning;
    const bool oneEntry = entries.size() == 1;
    const bool oneFile = oneEntry && files == 1;
    if (openInViewerAct) openInViewerAct->setEnabled(idle && oneEntry);
    if (openInNewTabAct) openInNewTabAct->setEnabled(idle && !archive && oneFile);
    if (renameAct) renameAct->setEnabled(idle && !archive && oneFile);
    if (copyAct) copyAct->setEnabled(idle && !archive && files > 0);
    if (moveAct) moveAct->setEnabled(idle && !archive && files > 0);
    if (deleteAct) deleteAct->setEnabled(idle && !archive && files > 0);
    if (slideshowAct) slideshowAct->setEnabled(idle && !archive && images > 0);
    if (selTagBtn) selTagBtn->setEnabled(idle && !archive && files > 0);
    if (kwPanel) kwPanel->setHasSelection(!archive && files > 0);
    if (selBatch) {
        // 批处理插件停用时没有订阅者,按钮就是死的:查命令表决定显隐。
        bool batchAvailable = false;
        if (auto* commands = ctx ? ctx->commands() : nullptr)
            for (const auto& cmd : commands->all())
                if (cmd.id == QLatin1String("com.janus.batch.dialog")) { batchAvailable = true; break; }
        selBatch->setVisible(batchAvailable);
        selBatch->setEnabled(idle && !archive && images > 0);
    }

    if (selBar) {
        selBar->setVisible(entries.size() > 1 && !archive);
        if (selText)
            selText->setText(FileBrowserWindow::tr("已选 %1 项 · %2").arg(entries.size())
                                    .arg(QLocale().formattedDataSize(bytes)));
    }
    if (deleteAct) {   // 多选时菜单写「删除 N 项…」,其余时候还原原文字
        if (!deleteAct->property("fbBaseText").isValid())
            deleteAct->setProperty("fbBaseText", deleteAct->text());
        deleteAct->setText(entries.size() > 1
            ? FileBrowserWindow::tr("删除 %1 项…").arg(entries.size())
            : deleteAct->property("fbBaseText").toString());
    }
    if (entries.size() > 1) {
        statusRight->setText(
            FileBrowserWindow::tr("已选 %1 项 · %2")
                .arg(entries.size())
                .arg(QLocale().formattedDataSize(bytes)));
    } else if (oneEntry) {
        // B5-01:单选也写「已选 1 项 · 大小」(文件夹只写项数)。
        statusRight->setText(entries.first().isFolder
            ? FileBrowserWindow::tr("已选 1 项")
            : FileBrowserWindow::tr("已选 %1 项 · %2").arg(1).arg(QLocale().formattedDataSize(entries.first().bytes)));
    } else {
        statusRight->clear();
    }
}

void FileBrowserWindow::Impl::setupLibrarySubsystem() {
    // ── B5-T1: 图库位置与 SQLite 后台增量索引 ──
    {
        QString dbOverride;
        if (auto* cfg = ctx ? ctx->config() : nullptr)
            dbOverride = cfg->get(QStringLiteral("library/dbPath"), QString()).toString();
        const QString dbPath = janus::core::LibraryIndexStore::defaultDatabasePath(dbOverride);
        libraryStore = std::make_unique<janus::core::LibraryIndexStore>(dbPath);
        QString openErr;
        if (!libraryStore->open(&openErr)) {
            libPanel->setCorruptState(libraryStore->isCorrupt(), openErr);
        } else {
            libPanel->setCorruptState(false);
        }
    }

    QObject::connect(libPanel, &LibraryLocationsPanel::navigateRequested,
            q, &FileBrowserWindow::setDirectory);
    QObject::connect(libPanel, &LibraryLocationsPanel::addRootRequested,
            q, [this] { addLibraryRootFlow(); });
    QObject::connect(libPanel, &LibraryLocationsPanel::scanRootRequested,
            q, [this](qint64 rootId) { enqueueLibraryScan(rootId); });
    QObject::connect(libPanel, &LibraryLocationsPanel::relocateRootRequested,
            q, [this](qint64 rootId) { relocateLibraryRootFlow(rootId); });
    QObject::connect(libPanel, &LibraryLocationsPanel::removeRootRequested,
            q, [this](qint64 rootId) {
                if (!libraryStore || !libraryStore->isOpen()) return;
                if (activeLibraryScanRootId == rootId) {
                    cancelLibraryScans();
                    libraryScanPool.waitForDone();
                }
                pendingLibraryScans.removeAll(rootId);
                QString err;
                if (!libraryStore->removeRoot(rootId, &err)) {
                    QMessageBox::warning(q, FileBrowserWindow::tr("移出图库位置"), err);
                    return;
                }
                refreshLibraryPanel();
            });
    QObject::connect(libPanel, &LibraryLocationsPanel::pauseResumeRequested,
            q, [this] { toggleLibraryPauseFlow(); });
    QObject::connect(libPanel, &LibraryLocationsPanel::rebuildRequested,
            q, [this] { rebuildLibraryFlow(); });

    QMenu* libraryMenu = q->menuBar()->addMenu(FileBrowserWindow::tr("图库"));
    QAction* libAddAct = libraryMenu->addAction(FileBrowserWindow::tr("添加图库位置…"));
    libAddAct->setObjectName(QStringLiteral("fbMenuLibAdd"));
    QObject::connect(libAddAct, &QAction::triggered, q, [this] { addLibraryRootFlow(); });
    libPauseAct = libraryMenu->addAction(FileBrowserWindow::tr("暂停索引扫描"));
    libPauseAct->setObjectName(QStringLiteral("fbMenuLibPause"));
    libPauseAct->setEnabled(false);
    QObject::connect(libPauseAct, &QAction::triggered, q, [this] { toggleLibraryPauseFlow(); });
    QAction* libRebuildAct = libraryMenu->addAction(FileBrowserWindow::tr("重建图库索引"));
    libRebuildAct->setObjectName(QStringLiteral("fbMenuLibRebuild"));
    QObject::connect(libRebuildAct, &QAction::triggered, q, [this] { rebuildLibraryFlow(); });

    refreshLibraryPanel();
}

void FileBrowserWindow::Impl::refreshLibraryPanel() {
    if (!libPanel || !libraryStore) return;
    if (libraryStore->isOpen()) {
        libPanel->setCorruptState(false);
        libPanel->setRoots(libraryStore->roots());
    } else {
        libPanel->setRoots({});
        libPanel->setCorruptState(libraryStore->isCorrupt());
    }
}

void FileBrowserWindow::Impl::cancelLibraryScans() {
    ++libraryScanGeneration;
    pendingLibraryScans.clear();
    if (libraryScanControl) libraryScanControl->cancel();
    libraryScanRunning = false;
    activeLibraryScanRootId = 0;
    if (libPanel) libPanel->setScanState(0, false, false, 0);
    if (libPauseAct) libPauseAct->setEnabled(false);
}

void FileBrowserWindow::Impl::enqueueLibraryScan(qint64 rootId) {
    if (!libraryStore || !libraryStore->isOpen() || rootId <= 0) return;
    if (libraryScanRunning) {
        if (activeLibraryScanRootId != rootId && !pendingLibraryScans.contains(rootId))
            pendingLibraryScans.push_back(rootId);
        return;
    }
    const quint64 scanGen = ++libraryScanGeneration;
    libraryScanRunning = true;
    activeLibraryScanRootId = rootId;
    libraryScanControl = std::make_shared<janus::core::LibraryScanControl>();
    if (libPanel) libPanel->setScanState(rootId, true, false, 0);
    if (libPauseAct) {
        libPauseAct->setEnabled(true);
        libPauseAct->setText(FileBrowserWindow::tr("暂停索引扫描"));
    }

    QSet<QString> exts;
    if (auto* reg = ctx ? ctx->imageSources() : nullptr) {
        for (const QString& e : reg->supportedExtensions())
            exts.insert(e.toUpper());
    }
    const QString dbPath = libraryStore->databasePath();
    const auto ctrl = libraryScanControl;
    QPointer<FileBrowserWindow> self(q);

    libraryScanPool.start([self, dbPath, rootId, scanGen, exts, ctrl] {
        janus::core::LibraryIndexStore worker(dbPath);
        janus::core::LibraryScanResult result;
        result.rootId = rootId;
        QString openErr;
        if (!worker.open(&openErr)) {
            result.status = janus::core::LibraryScanResult::Status::DbError;
            result.error = openErr;
        } else {
            result = worker.scanRoot(
                rootId, exts, ctrl.get(),
                [self, rootId, scanGen](const janus::core::LibraryScanProgress& prog) {
                    if (!self) return;
                    QMetaObject::invokeMethod(
                        self.data(),
                        [self, rootId, scanGen, prog] {
                            if (!self || !self->d || !self->d->libraryScanRunning
                                || self->d->libraryScanGeneration != scanGen
                                || self->d->activeLibraryScanRootId != rootId)
                                return;
                            if (self->d->libPanel)
                                self->d->libPanel->setScanState(
                                    rootId, true, prog.paused, prog.scanned);
                        },
                        Qt::QueuedConnection);
                });
        }

        if (!self) return;
        QMetaObject::invokeMethod(
            self.data(),
            [self, scanGen, result] {
                if (!self || !self->d || self->d->libraryScanGeneration != scanGen) return;
                self->d->libraryScanRunning = false;
                self->d->activeLibraryScanRootId = 0;
                if (self->d->libPanel) self->d->libPanel->setScanState(0, false, false, 0);
                if (self->d->libPauseAct) self->d->libPauseAct->setEnabled(false);
                self->d->refreshLibraryPanel();
                if (result.status == janus::core::LibraryScanResult::Status::Offline
                    || result.status == janus::core::LibraryScanResult::Status::DbError) {
                    if (!result.error.isEmpty())
                        self->statusBar()->showMessage(result.error, 5000);
                }
                if (!self->d->pendingLibraryScans.isEmpty()) {
                    const qint64 nextId = self->d->pendingLibraryScans.takeFirst();
                    self->d->enqueueLibraryScan(nextId);
                }
            },
            Qt::QueuedConnection);
    });
}

void FileBrowserWindow::Impl::addLibraryRootFlow() {
    if (!libraryStore) return;
    if (!libraryStore->isOpen()) {
        QMessageBox::warning(q, FileBrowserWindow::tr("图库位置"),
                             FileBrowserWindow::tr("图库索引当前不可用，请先重建索引。"));
        return;
    }
    const QString start = model ? model->currentDir() : QString();
    const QString dir = QFileDialog::getExistingDirectory(q, FileBrowserWindow::tr("添加图库位置"), start);
    if (dir.isEmpty()) return;
    QString err;
    const qint64 id = libraryStore->addRoot(dir, QString(), &err);
    if (id <= 0) {
        QMessageBox::warning(q, FileBrowserWindow::tr("添加图库位置"), err);
        return;
    }
    refreshLibraryPanel();
    enqueueLibraryScan(id);
    q->setDirectory(dir);
}

void FileBrowserWindow::Impl::relocateLibraryRootFlow(qint64 rootId) {
    if (!libraryStore || !libraryStore->isOpen() || rootId <= 0) return;
    const auto rootOpt = libraryStore->rootById(rootId);
    if (!rootOpt) return;
    const QString dir = QFileDialog::getExistingDirectory(
        q, FileBrowserWindow::tr("重新定位图库位置「%1」").arg(rootOpt->label),
        QFileInfo(rootOpt->path).absolutePath());
    if (dir.isEmpty()) return;
    if (activeLibraryScanRootId == rootId) {
        cancelLibraryScans();
        libraryScanPool.waitForDone();
    }
    pendingLibraryScans.removeAll(rootId);
    QString err;
    if (!libraryStore->relocateRoot(rootId, dir, &err)) {
        QMessageBox::warning(q, FileBrowserWindow::tr("重新定位图库位置"), err);
        return;
    }
    refreshLibraryPanel();
    enqueueLibraryScan(rootId);
    q->statusBar()->showMessage(FileBrowserWindow::tr("已重新定位图库位置「%1」").arg(rootOpt->label), 4000);
}

void FileBrowserWindow::Impl::toggleLibraryPauseFlow() {
    if (!libraryScanRunning || !libraryScanControl) return;
    if (libraryScanControl->isPaused()) {
        libraryScanControl->resume();
        if (libPauseAct) libPauseAct->setText(FileBrowserWindow::tr("暂停索引扫描"));
    } else {
        libraryScanControl->pause();
        if (libPauseAct) libPauseAct->setText(FileBrowserWindow::tr("继续索引扫描"));
    }
}

void FileBrowserWindow::Impl::rebuildLibraryFlow() {
    if (!libraryStore) return;
    cancelLibraryScans();
    libraryScanPool.waitForDone();
    QString err;
    const bool ok = libraryStore->rebuild({}, &err);
    activeLibraryFilter = {};
    if (filterBar) filterBar->setFilter({});
    if (kwPanel) kwPanel->setActiveFilterKeywordId(0);
    if (model && model->isFilteredMode()) model->clearFilteredEntries();
    refreshLibraryPanel();
    refreshKeywordsAndViews();
    if (!ok) {
        QMessageBox::warning(q, FileBrowserWindow::tr("重建图库索引"), err);
        return;
    }
    for (const auto& r : libraryStore->roots()) {
        if (r.online) enqueueLibraryScan(r.id);
    }
    q->statusBar()->showMessage(FileBrowserWindow::tr("图库索引已重建"), 4000);
}

void FileBrowserWindow::Impl::refreshKeywordsAndViews() {
    if (!libraryStore || !libraryStore->isOpen()) {
        if (kwPanel) kwPanel->setKeywords({});
        if (filterBar) {
            filterBar->setKeywords({});
            filterBar->setSavedViews({});
        }
        return;
    }
    const auto kws = libraryStore->keywords();
    const auto views = libraryStore->savedViews();
    if (kwPanel) kwPanel->setKeywords(kws);
    if (filterBar) {
        filterBar->setKeywords(kws);
        filterBar->setSavedViews(views);
    }
}

void FileBrowserWindow::Impl::applyLibraryFilter(const janus::core::LibraryFilter& filter) {
    activeLibraryFilter = filter;
    const qint64 kwId = filter.keywordIds.isEmpty() ? 0 : filter.keywordIds.first();
    if (kwPanel) kwPanel->setActiveFilterKeywordId(kwId);
    if (filter.isEmpty()) {
        if (model && model->isFilteredMode())
            model->clearFilteredEntries();
        return;
    }
    if (!libraryStore || !libraryStore->isOpen()) {
        QMessageBox::warning(q, FileBrowserWindow::tr("图库筛选"), FileBrowserWindow::tr("图库索引当前不可用。"));
        return;
    }
    // Sync cross-window ratings and adopt/reject verdicts from CullStore before querying.
    if (cull && (filter.minRating > 0 || filter.verdict >= 0)) {
        cull->reload();
        const auto& recs = cull->allRecords();
        for (auto it = recs.cbegin(); it != recs.cend(); ++it) {
            const auto existing = libraryStore->fileByPath(it.key());
            if (!existing) continue;
            const int wantRating = it.value().rating;
            const int wantVerdict = int(it.value().verdict);
            if (existing->rating != wantRating)
                libraryStore->setFileRating(it.key(), wantRating);
            if (existing->verdict != wantVerdict)
                libraryStore->setFileVerdict(it.key(), wantVerdict);
        }
    }
    QString err;
    const auto matches = libraryStore->queryFiles(filter, &err);
    if (!err.isEmpty()) {
        QMessageBox::warning(q, FileBrowserWindow::tr("图库筛选"), err);
        return;
    }
    model->setFilteredEntries(FileBrowserWindow::tr("图库筛选"), matches);
}

void FileBrowserWindow::Impl::setupKeywordAndFilterConnections() {
    // ── B5-T2: 层级关键词、批量打标、组合筛选与保存视图 ──
    QObject::connect(kwPanel, &LibraryKeywordsPanel::createKeywordRequested, q, [this](qint64 parentId) {
        if (!libraryStore || !libraryStore->isOpen()) {
            QMessageBox::warning(q, FileBrowserWindow::tr("关键词"), FileBrowserWindow::tr("图库索引当前不可用，请先重建索引。"));
            return;
        }
        bool ok = false;
        const QString name = QInputDialog::getText(
            q, parentId > 0 ? FileBrowserWindow::tr("新建子关键词") : FileBrowserWindow::tr("新建关键词"),
            FileBrowserWindow::tr("关键词名称："), QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        QString err;
        if (libraryStore->createKeyword(name, parentId, &err) <= 0) {
            QMessageBox::warning(q, FileBrowserWindow::tr("新建关键词"), err);
            return;
        }
        refreshKeywordsAndViews();
    });

    QObject::connect(kwPanel, &LibraryKeywordsPanel::renameKeywordRequested, q, [this](qint64 kwId) {
        if (!libraryStore || !libraryStore->isOpen() || kwId <= 0) return;
        QString currentName;
        for (const auto& k : libraryStore->keywords())
            if (k.id == kwId) { currentName = k.name; break; }
        bool ok = false;
        const QString next = QInputDialog::getText(
            q, FileBrowserWindow::tr("重命名关键词"), FileBrowserWindow::tr("新名称："), QLineEdit::Normal, currentName, &ok).trimmed();
        if (!ok || next.isEmpty() || next == currentName) return;
        QString err;
        if (!libraryStore->renameKeyword(kwId, next, &err)) {
            QMessageBox::warning(q, FileBrowserWindow::tr("重命名关键词"), err);
            return;
        }
        refreshKeywordsAndViews();
    });

    QObject::connect(kwPanel, &LibraryKeywordsPanel::mergeKeywordRequested, q, [this](qint64 sourceId) {
        if (!libraryStore || !libraryStore->isOpen() || sourceId <= 0) return;
        const auto excluded = libraryStore->descendantKeywordIds(sourceId);
        const auto all = libraryStore->keywords();
        QStringList labels;
        QVector<qint64> ids;
        for (const auto& k : all) {
            if (excluded.contains(k.id)) continue;
            labels.push_back(k.fullPath);
            ids.push_back(k.id);
        }
        if (ids.isEmpty()) {
            QMessageBox::information(q, FileBrowserWindow::tr("合并关键词"), FileBrowserWindow::tr("没有可用的合并目标关键词。"));
            return;
        }
        bool ok = false;
        const QString picked = QInputDialog::getItem(
            q, FileBrowserWindow::tr("合并关键词"), FileBrowserWindow::tr("选择要合并到的目标关键词："), labels, 0, false, &ok);
        if (!ok) return;
        const int idx = labels.indexOf(picked);
        if (idx < 0) return;
        QString err;
        const qint64 targetId = ids.at(idx);
        if (!libraryStore->mergeKeyword(sourceId, targetId, &err)) {
            QMessageBox::warning(q, FileBrowserWindow::tr("合并关键词"), err);
            return;
        }
        for (qint64& kid : activeLibraryFilter.keywordIds) {
            if (kid == sourceId) kid = targetId;
        }
        refreshKeywordsAndViews();
        if (filterBar) filterBar->setFilter(activeLibraryFilter);
        if (!activeLibraryFilter.isEmpty()) applyLibraryFilter(activeLibraryFilter);
    });

    QObject::connect(kwPanel, &LibraryKeywordsPanel::deleteKeywordRequested, q, [this](qint64 kwId) {
        if (!libraryStore || !libraryStore->isOpen() || kwId <= 0) return;
        const auto removedIds = libraryStore->descendantKeywordIds(kwId);
        QString err;
        if (!libraryStore->deleteKeyword(kwId, &err)) {
            QMessageBox::warning(q, FileBrowserWindow::tr("删除关键词"), err);
            return;
        }
        for (qint64 rid : removedIds) activeLibraryFilter.keywordIds.removeAll(rid);
        activeLibraryFilter.keywordIds.removeAll(kwId);
        refreshKeywordsAndViews();
        if (filterBar) filterBar->setFilter(activeLibraryFilter);
        if (model && model->isFilteredMode()) applyLibraryFilter(activeLibraryFilter);
    });

    QObject::connect(kwPanel, &LibraryKeywordsPanel::tagSelectionRequested, q, [this](qint64 kwId) {
        if (!libraryStore || !libraryStore->isOpen() || kwId <= 0) return;
        QStringList paths;
        for (const auto& entry : entriesByPaths(model, selectedPaths))
            if (!entry.isFolder) paths.push_back(entry.path);
        if (paths.isEmpty()) return;
        QString err;
        const int count = libraryStore->addKeywordsToFiles(paths, {kwId}, &err);
        if (count <= 0) {
            QMessageBox::warning(q, FileBrowserWindow::tr("打标"), err);
            return;
        }
        refreshKeywordsAndViews();
        q->statusBar()->showMessage(FileBrowserWindow::tr("已为 %1 张图片打标").arg(count), 4000);
    });

    QObject::connect(kwPanel, &LibraryKeywordsPanel::untagSelectionRequested, q, [this](qint64 kwId) {
        if (!libraryStore || !libraryStore->isOpen() || kwId <= 0) return;
        QStringList paths;
        for (const auto& entry : entriesByPaths(model, selectedPaths))
            if (!entry.isFolder) paths.push_back(entry.path);
        if (paths.isEmpty()) return;
        QString err;
        const int count = libraryStore->removeKeywordsFromFiles(paths, {kwId}, &err);
        if (!err.isEmpty()) {
            QMessageBox::warning(q, FileBrowserWindow::tr("移除标签"), err);
            return;
        }
        refreshKeywordsAndViews();
        if (model && model->isFilteredMode()) applyLibraryFilter(activeLibraryFilter);
        q->statusBar()->showMessage(FileBrowserWindow::tr("已从 %1 张图片移除关键词").arg(count), 4000);
    });

    QObject::connect(kwPanel, &LibraryKeywordsPanel::filterByKeywordRequested, q, [this](qint64 kwId) {
        janus::core::LibraryFilter next = filterBar ? filterBar->currentFilter() : activeLibraryFilter;
        next.keywordIds.clear();
        if (kwId > 0) next.keywordIds.push_back(kwId);
        if (filterBar) {
            filterBar->setFilter(next);
            if (!next.isEmpty() && !filterBar->isVisible()) {
                if (filterToggleAct) filterToggleAct->setChecked(true);
                else filterBar->show();
            }
        }
        applyLibraryFilter(next);
    });

    QObject::connect(filterBar, &LibraryFilterBar::filterChanged,
            q, [this](const janus::core::LibraryFilter& f) { applyLibraryFilter(f); });
    QObject::connect(filterBar, &LibraryFilterBar::saveViewRequested,
            q, [this](const janus::core::LibraryFilter& f) {
                if (!libraryStore || !libraryStore->isOpen()) {
                    QMessageBox::warning(q, FileBrowserWindow::tr("保存视图"), FileBrowserWindow::tr("图库索引当前不可用。"));
                    return;
                }
                bool ok = false;
                const QString name = QInputDialog::getText(
                    q, FileBrowserWindow::tr("保存筛选视图"), FileBrowserWindow::tr("视图名称："), QLineEdit::Normal, QString(), &ok).trimmed();
                if (!ok || name.isEmpty()) return;
                QString err;
                if (libraryStore->saveView(name, f, &err) <= 0) {
                    QMessageBox::warning(q, FileBrowserWindow::tr("保存视图"), err);
                    return;
                }
                refreshKeywordsAndViews();
                q->statusBar()->showMessage(FileBrowserWindow::tr("已保存筛选视图「%1」").arg(name), 4000);
            });
    QObject::connect(filterBar, &LibraryFilterBar::deleteSavedViewRequested,
            q, [this](qint64 viewId) {
                if (!libraryStore || !libraryStore->isOpen() || viewId <= 0) return;
                QString err;
                if (!libraryStore->deleteSavedView(viewId, &err)) {
                    QMessageBox::warning(q, FileBrowserWindow::tr("删除视图"), err);
                    return;
                }
                refreshKeywordsAndViews();
            });
    QObject::connect(filterBar, &LibraryFilterBar::resetRequested,
            q, [this] { applyLibraryFilter({}); });

    refreshKeywordsAndViews();
}

void FileBrowserWindow::Impl::syncArchiveChrome() {
    // 归档 chrome 收敛:模式条形态/左栏切换/面包屑/护栏/工具栏读回——
    // 挂 reset+stateChanged 双源(Loading 无 reset,Ready/Empty/Error 有其一)。
    const bool arc = model->isArchiveMode();
    leftStack->setCurrentWidget(
        arc ? static_cast<QWidget*>(archiveTree)
            : diskSidebar);
    arcBar->setVisible(arc);
    // 护栏(设计 G7):磁盘文件操作/放映/评分归档态一律禁。
    refreshSelectionUi();
    if (newFolderBtn) newFolderBtn->setEnabled(!arc);
    if (filterToggleAct) {
        filterToggleAct->setEnabled(!arc);
        if (arc && filterToggleAct->isChecked()) filterToggleAct->setChecked(false);
    }
    info->setReadOnly(arc);
    info->setArchiveName(arc ? model->archiveDisplayName() : QString());
    // 工具栏读回(设计 §4.2):归档默认与磁盘快照恢复**两个方向**都同步
    // 控件(防各自为政)。
    {
        const QSignalBlocker b1(sortCombo);
        const QSignalBlocker b2(sortDescAct);
        const int idx = sortCombo->findData(int(model->sortMode()));
        if (idx >= 0) sortCombo->setCurrentIndex(idx);
        sortDescAct->setChecked(model->sortDescending());
    }
    // F27 片5:归档态过滤段置灰(effective 恒 All,二审 M5);控件始终
    // 回显**请求态**,退档由模型自动恢复生效值。
    if (kindCombo) {
        kindCombo->setEnabled(!arc);
        const QSignalBlocker bk(kindCombo);
        const int kidx = kindCombo->findData(int(model->kindFilter()));
        if (kidx >= 0) kindCombo->setCurrentIndex(kidx);
    }
    if (searchBox && searchBox->text() != model->search()) {
        const QSignalBlocker b3(searchBox);
        searchBox->setText(model->search());
    }
    if (!arc) {
        treeArchivePath.clear();
        return;   // 磁盘态 crumbs/tree 由 setDirectory 既有路径维护
    }
    const QString name = model->archiveDisplayName();
    crumbs->setArchiveContext(model->currentDir(), name,
                              model->archiveInnerDir());
    const auto st = model->state();
    if (st == BrowseModel::State::Ready || st == BrowseModel::State::Empty) {
        const QString ext = QFileInfo(name).suffix().toUpper();
        arcBar->setReady(name, ext, model->archiveTotalImages(),
                         model->archiveTotalBytes(),
                         model->archiveFileBytes());
        // 树只在换档后重建一次(2 万条目全重建非 reset 级开销);
        // 虚拟目录切换只同步高亮。
        if (treeArchivePath != model->archivePath()) {
            treeArchivePath = model->archivePath();
            archiveTree->setTree(model->archiveTree(), name);
        }
        archiveTree->setCurrentDir(model->archiveInnerDir());
    } else if (st == BrowseModel::State::Loading) {
        arcBar->setLoading(name, 0);
    } else if (st == BrowseModel::State::Error) {
        // 片4 复核中1:错误终态显式化——停 shimmer + 错误文案 + 关闭钮
        // 可用(此前停留加载形态=永久转圈且无法从模式条退出)。
        arcBar->setError(name, lastArchiveError.isEmpty()
                                   ? FileBrowserWindow::tr("无法读取此压缩包")
                                   : lastArchiveError);
    }
}

void FileBrowserWindow::Impl::refreshFocusedEntry() {
    if (thumbnailsSuspended) return;
    const auto& path = focusPath;
    BrowseModel::Entry e;
    if (entryByPath(model, path, e)) {
        info->showEntry(e);
        // F27 片5:焦点视频且旁表未回补 → 兜底请求(可视区外/详情态
        // 未触发提取时,面板字段仍能补齐;队列自带去重/负缓存)。
        if (e.kind == BrowseModel::Kind::Video
            && !model->videoMetaFor(path).valid)
            VideoThumbQueue::instance()->request(path);
    } else {
        info->clear();
    }
}

void FileBrowserWindow::Impl::setupArchiveAndModelConnections() {
    // ── F21 片4:归档模式接线 ──
    QObject::connect(crumbs, &BreadcrumbBar::archiveNavigate, q,
            [this](const QString& rel) { model->setArchiveInnerDir(rel); });
    QObject::connect(archiveTree, &ArchiveTreePanel::navigate, q,
            [this](const QString& rel) { model->setArchiveInnerDir(rel); });
    QObject::connect(arcBar, &ArchiveModeBar::closeRequested, q,
            [this] { model->leaveArchive(); });
    QObject::connect(model, &BrowseModel::archiveLoadProgress, q, [this](int n) {
        if (model->isArchiveMode())
            arcBar->setLoading(model->archiveDisplayName(), n);
    });
    QObject::connect(model, &BrowseModel::reset, q, [this] { syncArchiveChrome(); });
    QObject::connect(model, &BrowseModel::stateChanged, q,
            [this](BrowseModel::State, const QString&) { syncArchiveChrome(); });

    QObject::connect(model, &BrowseModel::stateChanged, q,
            [this](BrowseModel::State state, const QString& detail) {
                if (state == BrowseModel::State::Error)
                    lastArchiveError = detail;   // arcBar Error 形态取用
                else if (state == BrowseModel::State::Loading)
                    lastArchiveError.clear();
                // B5-03/05 整页状态:空文件夹 / 读取失败 / 压缩包打不开;其余回到网格 / 详情。
                const bool arc = model->isArchiveMode();
                const bool filtered = !model->search().isEmpty()
                    || model->kindFilter() != BrowseModel::KindFilter::All
                    || model->isFilteredMode();
                const QString dirShown = QDir::toNativeSeparators(model->currentDir());
                if (state == BrowseModel::State::Empty && !arc && !filtered) {
                    statePage->setProperty("fbState", QStringLiteral("empty"));
                    statePage->present(QStringLiteral("image-off"), false,
                                       FileBrowserWindow::tr("这个文件夹里没有图片"), QString(), dirShown,
                                       FileBrowserWindow::tr("返回上一级"), FileBrowserWindow::tr("打开其他文件夹…"));
                    viewStack->setCurrentIndex(2);
                } else if (state == BrowseModel::State::Error && !arc) {
                    statePage->setProperty("fbState", QStringLiteral("error"));
                    statePage->present(QStringLiteral("alert"), true, FileBrowserWindow::tr("无法读取这个文件夹"),
                                       detail, dirShown, FileBrowserWindow::tr("返回上一级"), FileBrowserWindow::tr("重试"));
                    viewStack->setCurrentIndex(2);
                } else if (state == BrowseModel::State::Error && arc) {
                    statePage->setProperty("fbState", QStringLiteral("archive"));
                    statePage->present(QStringLiteral("archive"), true, FileBrowserWindow::tr("无法打开这个压缩包"),
                                       detail, model->archiveDisplayName(),
                                       QString(), FileBrowserWindow::tr("关闭压缩包"));
                    viewStack->setCurrentIndex(2);
                } else if (viewStack->currentIndex() == 2) {
                    viewStack->setCurrentIndex(lastViewIndex);
                }
                QString text;
                switch (state) {
                case BrowseModel::State::Loading: text = FileBrowserWindow::tr("正在加载…"); break;
                case BrowseModel::State::Ready:   text = QString(); break;   // reset() 会填充总计
                case BrowseModel::State::Empty:   text = FileBrowserWindow::tr("此文件夹为空"); break;
                case BrowseModel::State::Error:
                    text = detail.isEmpty() ? FileBrowserWindow::tr("加载失败")
                                            : FileBrowserWindow::tr("加载失败:%1").arg(detail);
                    break;
                }
                if (!text.isEmpty())
                    statusLeft->setText(text);
            });

    // 状态页按钮:返回上一级 / 打开其他文件夹… / 重试 / 关闭压缩包。
    QObject::connect(statePage, &BrowseStatePage::secondaryTriggered, q, [this] {
        QDir dir(model ? model->currentDir() : QString());
        if (dir.cdUp()) q->setDirectory(dir.absolutePath());
    });
    QObject::connect(statePage, &BrowseStatePage::primaryTriggered, q, [this] {
        const QString kind = statePage->property("fbState").toString();
        if (kind == QLatin1String("empty")) {
            const QString dir = QFileDialog::getExistingDirectory(q, FileBrowserWindow::tr("打开其他文件夹"),
                                                                  model->currentDir());
            if (!dir.isEmpty()) q->setDirectory(dir);
        } else if (kind == QLatin1String("error")) {
            q->setDirectory(model->currentDir());
        } else {
            emit arcBar->closeRequested();
        }
    });

    QObject::connect(model, &BrowseModel::reset, q, [this] {
        // 片4 复核中1:Loading/Error 的伴随 reset 不得用「0 张图片」摘要盖掉
        // 「正在加载…/加载失败:…」文案(磁盘错误文案被覆盖为既有缺陷,
        // 一并修复)。
        const auto st = model->state();
        if (st == BrowseModel::State::Loading || st == BrowseModel::State::Error)
            return;
        // F21 片4:归档态状态栏「档名 · 全包图片数 · 解压体量」;磁盘态原
        // 文案 + 压缩包计数(有才显)。
        if (model->isArchiveMode()) {
            statusLeft->setText(
                FileBrowserWindow::tr("%1 · %2 张图片 · 解压 %3")
                    .arg(model->archiveDisplayName())
                    .arg(model->archiveTotalImages())
                    .arg(QLocale().formattedDataSize(
                        qint64(model->archiveTotalBytes())))
                + FileBrowserWindow::tr(" · 只读"));
            return;
        }
        if (model->isFilteredMode()) {
            statusLeft->setText(
                FileBrowserWindow::tr("筛选结果：%1 张图片 · %2")
                    .arg(model->totalImages())
                    .arg(QLocale().formattedDataSize(model->totalBytes())));
            return;
        }
        // B5-05:只看视频时状态栏写「筛选：视频 — N 段 · 共 M 张图片中」。
        if (model->kindFilter() == BrowseModel::KindFilter::Videos) {
            statusLeft->setText(FileBrowserWindow::tr("筛选：视频 — %1 段 · 共 %2 张图片中")
                                    .arg(model->totalVideos()).arg(model->totalImages()));
            return;
        }
        const QString size = QLocale().formattedDataSize(model->totalBytes());
        QString text = FileBrowserWindow::tr("%1 张图片 · %2 文件夹 · %3")
                           .arg(model->totalImages())
                           .arg(model->totalFolders())
                           .arg(size);
        if (model->totalArchives() > 0)
            text += FileBrowserWindow::tr(" · %1 个压缩包").arg(model->totalArchives());
        // F27 片5:视频计数(设计状态栏「… · M 段视频」,有才显)。
        if (model->totalVideos() > 0)
            text += FileBrowserWindow::tr(" · %1 段视频").arg(model->totalVideos());
        statusLeft->setText(text);
    });

    const auto selectionChanged = [this](const QStringList& paths, bool fromGrid) {
        if (syncingSelection) return;
        selectedPaths = paths;
        syncingSelection = true;
        if (fromGrid)
            details->selectPaths(paths, focusPath);
        else
            grid->selectPaths(paths, focusPath);
        syncingSelection = false;
        refreshSelectionUi();
    };
    QObject::connect(grid, &ThumbnailGridView::selectionChanged, q,
            [selectionChanged](const QStringList& paths) {
                selectionChanged(paths, true);
            });
    QObject::connect(details, &BrowseDetailsView::selectionChanged, q,
            [selectionChanged](const QStringList& paths) {
                selectionChanged(paths, false);
            });

    auto onFocusChanged = [this](const QString& path) {
        focusPath = path;
        refreshFocusedEntry();
        refreshSelectionUi();
    };
    QObject::connect(grid, &ThumbnailGridView::focusEntryChanged, q, onFocusChanged);
    QObject::connect(details, &BrowseDetailsView::focusEntryChanged, q, onFocusChanged);

    // S16:revealPath 的待选文件在扫描完成那次 reset 消费;排队到视图各自重排之后再选中、滚动。
    // 期间用户换了目录也无妨:新目录里没有它,同样在那次 reset 清掉。
    QObject::connect(model, &BrowseModel::reset, q, [this] {
        if (pendingReveal.isEmpty() || model->state() == BrowseModel::State::Loading) return;
        const QString path = std::exchange(pendingReveal, QString());
        QMetaObject::invokeMethod(q, [this, path] {
            BrowseModel::Entry e;
            if (!entryByPath(model, path, e)) return;
            grid->selectPaths({path}, path);   // 经 selectionChanged 同步到详情视图
            grid->scrollToPath(path);
            details->scrollToPath(path);
            if (viewStack->currentWidget() == details) details->setFocus();
            else grid->setFocus();
        }, Qt::QueuedConnection);
    });

    // F27 片5:提帧队列元数据回补单点入旁表——entryMetaUpdated 联动网格
    // 胶囊/详情时长列;焦点条目再喂面板刷新字段组。
    QObject::connect(VideoThumbQueue::instance(), &VideoThumbQueue::videoMetaReady, q,
            [this](const QString& path, const janus::core::VideoMeta& meta) {
                model->applyVideoMeta(path, meta);   // 在册校验,异源丢弃
            });
    // 片5复核中1:invalidate 接入生产链——源切换(换目录/进出归档)清
    // 进程级队列的排队任务/负缓存/冷却(设计 T5「invalidate=源切换」;
    // 此前仅测试在调,坏文件修复后要到进程重启才能翻身)。窗口是模型
    // 属主,单点单发;invalidate 幂等,多窗口场景重入无害。
    QObject::connect(model, &BrowseModel::sourceChanged, q,
            [] { VideoThumbQueue::instance()->invalidate(); });
    QObject::connect(model, &BrowseModel::entryMetaUpdated, q,
            [this](const QString& path) {
                if (thumbnailsSuspended || path != focusPath) return;
                BrowseModel::Entry e;
                if (entryByPath(model, path, e)) info->showEntry(e);
            });

    // 四个激活源统一经共享的 activate(含文件夹守卫):
    QObject::connect(grid, &ThumbnailGridView::activated, q, [this](const QString& p) { activate(p); });
    QObject::connect(details, &BrowseDetailsView::activated, q, [this](const QString& p) { activate(p); });
    QObject::connect(info, &FileInfoPanel::openRequested, q, [this](const QString& p) { activate(p); });
    QObject::connect(info, &FileInfoPanel::editRequested, q, [this](const QString& p) { activate(p); });
}

void FileBrowserWindow::Impl::refreshStars() {
    // B1 star 收藏角标:经 IFavoritesService 建收藏集注入网格;
    // 模型重建与收藏变化(favorites.changed,可能来自任意线程)时
    // 重注;favorites 插件未装载 → 空集,优雅无星
    QSet<QString> stars;
    if (auto* svc = (ctx && ctx->services())
                        ? ctx->services()
                              ->get<janus::plugin::IFavoritesService>()
                        : nullptr) {
        const QStringList all = svc->allPaths();
        stars = QSet<QString>(all.begin(), all.end());
    }
    if (grid) grid->setStarredPaths(stars);
    if (details) details->setStarredPaths(stars);   // 片4:详情视图名称星同源
}

void FileBrowserWindow::Impl::refreshFavDirs() {
    // 片8:树面板收藏夹分区——收藏图片的去重父目录。只随收藏变化重建
    // (favorites.changed/构造初始),不进 model reset 热路径(Codex 中级项)。
    if (!tree) return;
    QSet<QString> dirSet;
    if (auto* svc = (ctx && ctx->services())
                        ? ctx->services()
                              ->get<janus::plugin::IFavoritesService>()
                        : nullptr) {
        const QStringList all = svc->allPaths();
        for (const QString& p : all)
            dirSet.insert(QFileInfo(p).absolutePath());
    }
    QStringList dirs(dirSet.begin(), dirSet.end());
    std::sort(dirs.begin(), dirs.end(),
              [](const QString& a, const QString& b) {
                  // 展示名 locale 序;同名以完整路径决胜(总序稳定,
                  // 刷新不抖动——Codex 中级项)。
                  const int byName = QDir(a).dirName().localeAwareCompare(
                      QDir(b).dirName());
                  return byName != 0 ? byName < 0 : a < b;
              });
    tree->setFavoriteDirs(dirs);
}

void FileBrowserWindow::Impl::refreshRatings() {
    // 片4:网格评分点——CullStore 建表注入(reset 重注;面板点星即时联动)。
    if (!grid || !model) return;
    QHash<QString, int> ratings;
    if (cull) {
        cull->reload();   // 拉对比选片窗等他处的新写
        for (int g = 0; g < model->groupCount(); ++g)
            for (int r = 0; r < model->itemCount(g); ++r) {
                const auto& e = model->entryAt(g, r);
                if (e.isFolder) continue;
                const int rating = cull->record(e.path).rating;
                if (rating > 0) ratings.insert(e.path, rating);
            }
    }
    grid->setRatings(ratings);
}

void FileBrowserWindow::Impl::setupThemeAndFavorites() {
    // ── 主题:初次构建 + 订阅变更 ──
    rebuildStyleSheet(q, ctx);
    if (auto* bus = ctx ? ctx->eventBus() : nullptr) {
        QPointer<FileBrowserWindow> self(q);
        themeSub = bus->subscribe(
            QString::fromUtf8(janus::plugin::kThemeChangedTopic),
            [self](const QVariantMap&) {
                if (!self)
                    return;
                QMetaObject::invokeMethod(
                    self.data(),
                    [self] {
                        if (self)
                            rebuildStyleSheet(self.data(), self->d->ctx);
                    },
                    Qt::QueuedConnection);
            });
    }

    refreshFavDirs();   // 初始一次(插件此刻若未装载则为空,changed 再补)
    // 片4:信息面板名称星——showEntry 时现查服务(插件装卸随之生效)。
    info->setStarResolver([this](const QString& path) {
        auto* svc = (ctx && ctx->services())
                        ? ctx->services()
                              ->get<janus::plugin::IFavoritesService>()
                        : nullptr;
        return svc && svc->contains(path);
    });
    QObject::connect(info, &FileInfoPanel::ratingChanged, q,
            [this](const QString& path, int rating) {
                // 增量单点:面板点星不触发全目录 O(N) 建表(Codex 片4高级项)。
                if (grid) grid->setRating(path, rating);
                if (libraryStore && libraryStore->isOpen())
                    libraryStore->setFileRating(path, rating);
            });
    QObject::connect(model, &BrowseModel::reset, q, [this] {
        refreshStars();
        refreshRatings();
    });
    if (auto* bus = ctx ? ctx->eventBus() : nullptr) {
        QPointer<FileBrowserWindow> self(q);
        favSub = bus->subscribe(
            QStringLiteral("favorites.changed"),
            [self](const QVariantMap&) {
                if (!self) return;
                QMetaObject::invokeMethod(
                    self.data(),
                    [self] {
                        if (!self) return;
                        self->d->refreshStars();
                        self->d->refreshFavDirs();
                    },
                    Qt::QueuedConnection);
            });
    }
}

FileBrowserWindow::~FileBrowserWindow() {
    if (d) {
        // Disconnect child widgets before ~Impl destroys d->cull / d->libraryStore / d.
        if (d->model) disconnect(d->model, nullptr, this, nullptr);
        if (d->viewStack) disconnect(d->viewStack, nullptr, this, nullptr);
        if (d->libPanel) disconnect(d->libPanel, nullptr, this, nullptr);
        if (d->kwPanel) disconnect(d->kwPanel, nullptr, this, nullptr);
        if (d->filterBar) disconnect(d->filterBar, nullptr, this, nullptr);
        if (d->info) {
            disconnect(d->info, nullptr, this, nullptr);
            d->info->setCullStore(nullptr);
        }
    }
    if (d) {
        d->cancelLibraryScans();
        d->libraryScanPool.clear();
        d->libraryScanPool.waitForDone();
    }
    if (d && d->fileOpCancel)
        d->fileOpCancel->store(true, std::memory_order_release);
    if (d && d->fileOpWatcher)
        disconnect(d->fileOpWatcher, nullptr, this, nullptr);
    if (d) {
        d->fileOpPool.clear();
        d->fileOpPool.waitForDone();
    }
    if (d && d->ctx) {
        if (auto* bus = d->ctx->eventBus()) {
            if (d->themeSub != 0)
                bus->unsubscribe(d->themeSub);
            if (d->favSub != 0)
                bus->unsubscribe(d->favSub);
        }
    }
}

void FileBrowserWindow::closeEvent(QCloseEvent* event) {
    if (d && d->fileOpRunning) {
        d->closeWhenIdle = true;
        if (d->fileOpCancel)
            d->fileOpCancel->store(true, std::memory_order_release);
        if (d->fileOpProgressDialog)
            d->fileOpProgressDialog->setHead(tr("正在停止文件操作…"));
        hide();
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void FileBrowserWindow::hideEvent(QHideEvent* event) {
    base::PerfScope hideScope("ui.browse.window_hide", perf::context(this));
    d->thumbnailsSuspended = true;
    d->info->clear();
    // The application reuses this hidden window. Cancel queued Shell thumbnails
    // too; a currently executing Shell call finishes without repopulating it.
    {
        base::PerfScope videoScope("ui.browse.invalidate_video_thumbs", perf::context(this));
        VideoThumbQueue::instance()->invalidate();
        d->grid->resetVideoFailures();
    }
    QMainWindow::hideEvent(event);
}

void FileBrowserWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    if (const auto chrome = UiShellRegistry::windowChromeBridge();
        chrome && chrome->usesCustomFramelessChrome() && chrome->usesNativeTrafficLights()) {
        if (const WId wid = winId()) {
            chrome->applyFramelessChrome(
                platform::makeNativeWindowHandle(wid),
                janus::plugin::themeMode() == janus::plugin::ThemeMode::Dark);
        }
    }
    if (!d->thumbnailsSuspended) return;
    d->thumbnailsSuspended = false;
    d->refreshFocusedEntry();
}

void FileBrowserWindow::revealPath(const QString& path) {
    const QFileInfo fi(path);
    if (fi.isDir()) {
        d->pendingReveal.clear();
        setDirectory(QDir::cleanPath(fi.absoluteFilePath()));
        return;
    }
    d->pendingReveal = QDir::cleanPath(fi.absoluteFilePath());
    setDirectory(QDir::cleanPath(fi.absolutePath()));   // 同目录也重扫:扫描完成那次 reset 消费待选
}

void FileBrowserWindow::setDirectory(const QString& dir) {
    // 片7:用户主动导航入历史;后退/前进自身经 flag 绕过(不再入栈)。
    // 仅真实目录入栈(不存在/已删除路径不污染历史),绝对化归一去重。
    if (!d->navigatingHistory) {
        const QFileInfo fi(dir);
        if (fi.isDir()) d->history.visit(fi.absoluteFilePath());
    }
    if (d->backAct) d->backAct->setEnabled(d->history.canBack());
    if (d->fwdAct) d->fwdAct->setEnabled(d->history.canForward());
    if (d->model)
        d->model->setDirectory(dir);
    if (d->crumbs)
        d->crumbs->setPath(dir);
    if (d->tree)
        d->tree->setCurrentDir(dir);
    d->refreshLibraryPanel();
    if (d->libPanel)
        d->libPanel->setCurrentDir(dir);
    d->activeLibraryFilter = {};
    if (d->filterBar) d->filterBar->setFilter({});
    if (d->kwPanel) d->kwPanel->setActiveFilterKeywordId(0);
    // 设计:搜索占位「在「X」中搜索…」/状态栏磁盘剩余,随目录联动。
    if (d->searchBox)
        d->searchBox->setPlaceholderText(
            tr("在「%1」中搜索…").arg(QFileInfo(dir).fileName().isEmpty()
                                          ? dir : QFileInfo(dir).fileName()));
    if (d->statusDisk) {
        const QStorageInfo st(dir);
        if (st.isValid() && st.bytesTotal() > 0) {
            const double freeGb = double(st.bytesAvailable()) / (1024.0 * 1024 * 1024);
            d->statusDisk->setText(
                tr("%1 剩余 %2 GB")
                    .arg(QDir::toNativeSeparators(st.rootPath()))
                    .arg(freeGb, 0, 'f', 0));
        } else {
            d->statusDisk->clear();
        }
    }
}

}  // namespace janus::ui
