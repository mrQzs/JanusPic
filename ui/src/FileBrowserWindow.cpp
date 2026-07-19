#include "janus/ui/FileBrowserWindow.h"

#include "ArchiveModeBar.h"
#include "ArchiveTreePanel.h"
#include "BreadcrumbBar.h"
#include "BrowseDetailsView.h"
#include "BrowseModel.h"
#include "NavigationHistory.h"

#include <QScopeGuard>
#include <algorithm>
#include "CullStore.h"
#include "FileInfoPanel.h"
#include "FolderTreePanel.h"
#include "ThumbnailGridView.h"
#include "ThumbnailLoader.h"
#include "VideoThumbQueue.h"   // F27 片5:元数据回补/焦点兜底请求

#include "janus/base/ConfigStore.h"        // A5:删除策略配置键
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"   // topics::kSlideshowRequested
#include "janus/core/ThemeTokens.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFavoritesService.h"   // B1:star 收藏角标数据源
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/plugin/ThemeTypes.h"

#include <QAction>
#include <QActionGroup>
#include <QColor>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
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
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QString>
#include <QStringList>
#include <QToolBar>
#include <QVBoxLayout>
#include <QVariantMap>
#include <QWidget>

#include <functional>
#include <memory>

namespace janus::ui {

// ── pimpl: 所有成员 widget 的裸指针都挂到窗口/子部件上,由 Qt 负责销毁 ──
struct FileBrowserWindow::Impl {
    janus::core::ICoreContext* ctx = nullptr;

    BrowseModel*       model   = nullptr;
    ThumbnailLoader*   loader  = nullptr;
    BreadcrumbBar*     crumbs  = nullptr;
    FolderTreePanel*   tree    = nullptr;
    // F21 浏览器片4:归档模式件套与护栏动作。
    ArchiveModeBar*    arcBar      = nullptr;
    ArchiveTreePanel*  archiveTree = nullptr;
    QStackedWidget*    leftStack   = nullptr;   // 磁盘树 ↔ 归档虚拟树
    QAction*           deleteAct   = nullptr;   // 归档态护栏置灰
    QAction*           slideshowAct = nullptr;
    QPushButton*       newFolderBtn = nullptr;
    QString            treeArchivePath;          // 已建树的档(防每 reset 重建)
    QString            lastArchiveError;          // Error 态文案(arcBar 呈现)
    ThumbnailGridView* grid    = nullptr;
    BrowseDetailsView* details = nullptr;
    FileInfoPanel*     info    = nullptr;
    QStackedWidget*    viewStack = nullptr;   // grid / details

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

    // 共享激活处理:文件夹→导航进入,图片/非文件夹→交看图窗。
    // 所有激活入口(网格/详情双击、信息面板打开/编辑、文件菜单/角落快捷)统一经此,
    // 以确保文件夹守卫不被绕过。
    std::function<void(const QString&)> activate;
    // B1:重建收藏星集注入网格(模型 reset / favorites.changed 共用)。
    std::function<void()> refreshStars;
    // 片4:重建评分表注入网格(模型 reset / 面板点星共用)。
    std::function<void()> refreshRatings;
    // 片8:重建树面板收藏夹分区(仅 favorites.changed/构造初始)。
    std::function<void()> refreshFavDirs;
    // B1b:信息面板评分星的存储(compareCull 键,与对比选片互通)。
    std::unique_ptr<CullStore> cull;
    // 片7:导航历史(后退/前进);navigatingHistory 置位时 setDirectory
    // 不再 visit(历史移动不产生新历史)。
    NavigationHistory history;
    QAction* backAct = nullptr;
    QAction* fwdAct  = nullptr;
    bool     navigatingHistory = false;

    janus::plugin::IEventBus::SubscriptionId themeSub = 0;
    janus::plugin::IEventBus::SubscriptionId favSub   = 0;
};

namespace {

// 浏览专属面板的小补充样式表:背景/边框/文字均由 token 派生,随主题重建。
// 作为自由函数实现(公开头文件按契约固定,不能新增成员声明)。
void rebuildStyleSheet(QWidget* window, janus::core::ICoreContext* ctx) {
    using janus::core::tokenColor;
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
    const QColor accent   = tokenColor(ThemeToken::AccentCyan, mode);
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
        "QToolBar#fbToolbar {"
        " background:%1; border:0; border-bottom:1px solid %2; padding:4px 8px;"
        " spacing:6px; }"
        "QToolBar#fbToolbar > QToolButton {"
        " border:none; border-radius:6px; padding:5px; color:%5; }"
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
        " color:%7; font-weight:500; }"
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

}  // namespace

FileBrowserWindow::FileBrowserWindow(janus::core::ICoreContext* ctx, QWidget* parent)
    : QMainWindow(parent), d(std::make_unique<Impl>()) {
    d->ctx = ctx;

    janus::core::IImageSourceRegistry* sources = ctx ? ctx->imageSources() : nullptr;

    // ── 数据引擎 + 缩略图加载器(QObject,parent=this) ──
    d->model  = new BrowseModel(sources, this);
    d->loader = new ThumbnailLoader(sources, this);

    // ── 视图部件 ──
    d->grid = new ThumbnailGridView;
    d->grid->setLoader(d->loader);
    d->grid->setModel(d->model);

    d->details = new BrowseDetailsView;
    d->details->setModel(d->model);
    // 片4:详情视图独立缩略 loader(与网格共享会互清 pending)。
    d->details->setThumbnailLoader(
        new ThumbnailLoader(d->ctx ? d->ctx->imageSources() : nullptr));

    d->crumbs = new BreadcrumbBar;
    d->tree   = new FolderTreePanel;
    d->info   = new FileInfoPanel;
    // B1b:信息面板评分星写 CullStore(compareCull 键,与对比选片互通)。
    d->cull = std::make_unique<CullStore>(ctx ? ctx->config() : nullptr);
    d->info->setCullStore(d->cull.get());
    // F27 片5:面板视频元数据解析走模型旁表(单一真源,设计 T4)。
    d->info->setVideoMetaResolver([this](const QString& p) {
        return d->model ? d->model->videoMetaFor(p)
                        : janus::core::VideoMeta{};
    });

    // ── 共享激活处理(在任何引用它的入口被触发前赋值即可) ──
    d->activate = [this](const QString& activatedPath) {
        // 拷贝:activatedPath 可能是 m_focusPath 的引用,setDirectory 的同步 reset 会清空它。
        const QString path = activatedPath;
        BrowseModel::Entry e;
        if (entryByPath(d->model, path, e)) {
            // F21 片4:激活按 kind 分流(设计 Kind 矩阵)。
            if (e.kind == BrowseModel::Kind::Archive) {
                d->model->enterArchive(path);   // 进入压缩包
                return;
            }
            if (e.kind == BrowseModel::Kind::ArchiveDir) {
                d->model->setArchiveInnerDir(path);   // path=relPath(虚拟身份)
                return;
            }
            if (e.isFolder) {
                setDirectory(path);             // 进入文件夹
                return;
            }
            // F27 片5:视频 → 系统播放器(组装层接;看图窗不解视频)。
            if (e.kind == BrowseModel::Kind::Video) {
                emit openVideoExternallyRequested(path);
                return;
            }
            if (d->model->isArchiveMode()) {
                // 归档内图片:交看图窗以 archive 上下文打开并定位(双凭)。
                const QString inner = d->model->archiveInnerDir();
                const QString dp = inner.isEmpty()
                    ? e.name : inner + QLatin1Char('/') + e.name;
                emit openArchiveImageRequested(d->model->archivePath(),
                                               e.naturalId, dp);
                return;
            }
        }
        emit openImageRequested(path);          // 磁盘图片/未知 → 交看图窗
    };

    d->viewStack = new QStackedWidget;
    d->viewStack->addWidget(d->grid);      // index 0
    d->viewStack->addWidget(d->details);   // index 1

    // ── 菜单栏 ──
    QMenu* fileMenu = menuBar()->addMenu(tr("文件"));
    QAction* openDirAct = fileMenu->addAction(tr("打开文件夹…"));
    connect(openDirAct, &QAction::triggered, this, [this] {
        const QString start = d->model ? d->model->currentDir() : QString();
        const QString dir = QFileDialog::getExistingDirectory(this, tr("选择文件夹"), start);
        if (!dir.isEmpty())
            setDirectory(dir);
    });
    QAction* openInViewerAct = fileMenu->addAction(tr("在看图中打开"));
    connect(openInViewerAct, &QAction::triggered, this, [this] {
        if (!d->focusPath.isEmpty()) d->activate(d->focusPath);
    });
    fileMenu->addSeparator();
    // A5:删除焦点文件(仅文件;回收站/永久按 ui/general/deleteMode),
    // 删除后重扫目录同步网格/详情/树。
    QAction* deleteAct = fileMenu->addAction(tr("删除"));
    d->deleteAct = deleteAct;                    // F21 片4:归档态护栏置灰
    deleteAct->setObjectName(QStringLiteral("fbDelete"));
    deleteAct->setShortcut(QKeySequence::Delete);
    connect(deleteAct, &QAction::triggered, this, [this] {
        const QString path = d->focusPath;
        const QFileInfo fi(path);
        if (path.isEmpty() || !fi.exists() || fi.isDir()) return;   // 仅文件
        auto* cfg = d->ctx ? d->ctx->config() : nullptr;
        const bool permanent = cfg
            && cfg->get(QStringLiteral("ui/general/deleteMode"),
                        QStringLiteral("trash")).toString()
                   == QLatin1String("permanent");
        bool reopenViewer = false;
        if (auto* doc = d->ctx ? d->ctx->document() : nullptr) {
            // 看图窗正显示该文件时先释放句柄,并作废缓存帧。
            if (doc->currentPath() == path) { doc->close(); reopenViewer = true; }
            doc->invalidate(path);
        }
        const bool ok = permanent ? QFile::remove(path)
                                  : QFile::moveToTrash(path);
        if (!ok) {
            QMessageBox::warning(this, tr("删除失败"),
                                 tr("无法删除：%1")
                                     .arg(QDir::toNativeSeparators(path)));
            // 文件仍在:恢复看图窗被关闭的显示(Codex 审核中级项)。
            if (reopenViewer) {
                if (auto* doc = d->ctx ? d->ctx->document() : nullptr)
                    doc->open(path);
            }
            return;
        }
        statusBar()->showMessage(
            permanent ? tr("已永久删除: %1").arg(fi.fileName())
                      : tr("已移入回收站: %1").arg(fi.fileName()),
            4000);
        if (d->model && !d->model->currentDir().isEmpty())
            setDirectory(d->model->currentDir());   // 重扫同步视图
    });
    fileMenu->addSeparator();
    QAction* closeAct = fileMenu->addAction(tr("关闭"));
    connect(closeAct, &QAction::triggered, this, [this] { close(); });

    QMenu* viewMenu = menuBar()->addMenu(tr("查看"));
    auto* viewGroup = new QActionGroup(this);
    viewGroup->setExclusive(true);
    d->menuGridAct = viewMenu->addAction(tr("网格视图"));
    d->menuGridAct->setCheckable(true);
    d->menuGridAct->setChecked(true);
    viewGroup->addAction(d->menuGridAct);
    d->menuDetailsAct = viewMenu->addAction(tr("详情视图"));
    d->menuDetailsAct->setCheckable(true);
    viewGroup->addAction(d->menuDetailsAct);
    connect(d->menuGridAct, &QAction::triggered, this, [this](bool on) {
        if (on) d->viewStack->setCurrentIndex(0);
    });
    connect(d->menuDetailsAct, &QAction::triggered, this, [this](bool on) {
        if (on) d->viewStack->setCurrentIndex(1);
    });

    viewMenu->addSeparator();
    d->menuInfoAct = viewMenu->addAction(tr("信息面板"));
    d->menuInfoAct->setCheckable(true);
    d->menuInfoAct->setChecked(true);
    connect(d->menuInfoAct, &QAction::toggled, this, [this](bool on) {
        d->info->setVisible(on);
        if (d->toolbarInfoAct && d->toolbarInfoAct->isChecked() != on)
            d->toolbarInfoAct->setChecked(on);
    });

    viewMenu->addSeparator();
    auto* themeGroup = new QActionGroup(this);
    themeGroup->setExclusive(true);
    QAction* lightAct = viewMenu->addAction(tr("浅色主题"));
    lightAct->setCheckable(true);
    themeGroup->addAction(lightAct);
    QAction* darkAct = viewMenu->addAction(tr("深色主题"));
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
    connect(lightAct, &QAction::triggered, this, [this] {
        if (auto* ts = (d->ctx && d->ctx->services())
                           ? d->ctx->services()->get<janus::plugin::IThemeService>()
                           : nullptr)
            ts->setMode(janus::plugin::ThemeMode::Light);
    });
    connect(darkAct, &QAction::triggered, this, [this] {
        if (auto* ts = (d->ctx && d->ctx->services())
                           ? d->ctx->services()->get<janus::plugin::IThemeService>()
                           : nullptr)
            ts->setMode(janus::plugin::ThemeMode::Dark);
    });

    QMenu* helpMenu = menuBar()->addMenu(tr("帮助"));
    QAction* aboutAct = helpMenu->addAction(tr("关于"));
    connect(aboutAct, &QAction::triggered, this, [this] {
        QMessageBox::about(this, tr("关于 文件浏览"),
                           tr("JanusPic 文件浏览器\n按文件夹浏览图片,双击在看图窗中打开。"));
    });

    // ── 菜单栏角落快捷栏(看图模式 / 放映选中 / 主题切换),保持最小 ──
    auto* corner = new QToolBar(this);
    corner->setMovable(false);
    corner->setFloatable(false);
    QAction* quickViewAct = corner->addAction(tr("看图模式"));
    connect(quickViewAct, &QAction::triggered, this, [this] {
        if (!d->focusPath.isEmpty()) d->activate(d->focusPath);
    });
    // B2 放映选中:当前(过滤后)图片列表经事件总线交 MainWindow 全屏
    // 放映,从选中(焦点)项起播。网格为单选模型,「选中」即焦点图。
    QAction* quickSlideshowAct = corner->addAction(tr("放映选中"));
    d->slideshowAct = quickSlideshowAct;         // F21 片4:归档态护栏置灰
    quickSlideshowAct->setObjectName(QStringLiteral("fbSlideshow"));
    connect(quickSlideshowAct, &QAction::triggered, this, [this] {
        auto* bus = d->ctx ? d->ctx->eventBus() : nullptr;
        if (!bus || !d->model) return;
        QStringList paths;
        int startIndex = 0;
        for (int g = 0; g < d->model->groupCount(); ++g) {
            const int n = d->model->itemCount(g);
            for (int i = 0; i < n; ++i) {
                const auto& e = d->model->entryAt(g, i);
                if (e.isFolder) continue;
                if (e.path == d->focusPath) startIndex = int(paths.size());
                paths << e.path;
            }
        }
        if (paths.isEmpty()) return;
        bus->publish(QString::fromUtf8(janus::core::topics::kSlideshowRequested),
                     {{QStringLiteral("paths"), paths},
                      {QStringLiteral("startIndex"), startIndex}});
    });
    QAction* quickThemeAct = corner->addAction(tr("主题切换"));
    connect(quickThemeAct, &QAction::triggered, this, [this] {
        if (auto* ts = (d->ctx && d->ctx->services())
                           ? d->ctx->services()->get<janus::plugin::IThemeService>()
                           : nullptr) {
            ts->setMode(ts->mode() == janus::plugin::ThemeMode::Light
                            ? janus::plugin::ThemeMode::Dark
                            : janus::plugin::ThemeMode::Light);
        }
    });
    menuBar()->setCornerWidget(corner, Qt::TopRightCorner);

    // ── 浏览工具栏 ──
    QToolBar* nav = addToolBar(tr("浏览"));
    nav->setObjectName(QStringLiteral("fbToolbar"));   // 复核修正(中):选择器限定
    nav->setMovable(false);
    // 片7:后退/前进接历史双栈(资源管理器语义);Alt+←/→(标准 Back/
    // Forward 键)全窗生效。
    // 历史移动共用:flag 经 RAII 复位(setDirectory 异常也不残留)。
    const auto navigateHistory = [this](const QString& target) {
        if (target.isEmpty()) return;
        d->navigatingHistory = true;
        const auto guard = qScopeGuard([this] { d->navigatingHistory = false; });
        setDirectory(target);
    };
    d->backAct = nav->addAction(tr("后退"));
    d->backAct->setShortcut(QKeySequence::Back);
    d->backAct->setShortcutContext(Qt::WindowShortcut);
    d->backAct->setEnabled(false);
    connect(d->backAct, &QAction::triggered, this,
            [this, navigateHistory] { navigateHistory(d->history.goBack()); });
    addAction(d->backAct);
    d->fwdAct = nav->addAction(tr("前进"));
    d->fwdAct->setShortcut(QKeySequence::Forward);
    d->fwdAct->setShortcutContext(Qt::WindowShortcut);
    d->fwdAct->setEnabled(false);
    connect(d->fwdAct, &QAction::triggered, this,
            [this, navigateHistory] { navigateHistory(d->history.goForward()); });
    addAction(d->fwdAct);
    QAction* upAct = nav->addAction(tr("向上"));
    connect(upAct, &QAction::triggered, this, [this] {
        const QString cur = d->model ? d->model->currentDir() : QString();
        if (cur.isEmpty())
            return;
        QDir dir(cur);
        if (dir.cdUp())
            setDirectory(dir.absolutePath());
    });
    QAction* refreshAct = nav->addAction(tr("刷新"));
    connect(refreshAct, &QAction::triggered, this, [this] {
        const QString cur = d->model ? d->model->currentDir() : QString();
        if (!cur.isEmpty())
            setDirectory(cur);
    });

    nav->addSeparator();
    nav->addWidget(d->crumbs);
    nav->addSeparator();

    // F27 片5:类型过滤段 全部|图片|视频(设计 T6;文件夹/压缩包恒显——
    // 过滤只作用文件条目,归档态整段置灰强制 All)。
    d->kindCombo = new QComboBox;
    d->kindCombo->setObjectName(QStringLiteral("fbKindFilter"));
    d->kindCombo->addItem(tr("全部"), int(BrowseModel::KindFilter::All));
    d->kindCombo->addItem(tr("图片"), int(BrowseModel::KindFilter::Images));
    d->kindCombo->addItem(tr("视频"), int(BrowseModel::KindFilter::Videos));
    nav->addWidget(d->kindCombo);
    connect(d->kindCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) {
                d->model->setKindFilter(BrowseModel::KindFilter(
                    d->kindCombo->currentData().toInt()));
            });

    // 排序:名称/日期/大小/类型
    d->sortCombo = new QComboBox;
    d->sortCombo->addItem(tr("名称"), int(BrowseModel::SortMode::Name));
    d->sortCombo->addItem(tr("日期"), int(BrowseModel::SortMode::Date));
    d->sortCombo->addItem(tr("大小"), int(BrowseModel::SortMode::Size));
    d->sortCombo->addItem(tr("类型"), int(BrowseModel::SortMode::Type));
    d->sortCombo->setCurrentIndex(1);   // 默认日期(模型默认 Date 降序)
    nav->addWidget(d->sortCombo);
    d->sortDescAct = nav->addAction(tr("降序"));
    d->sortDescAct->setCheckable(true);
    d->sortDescAct->setChecked(true);
    auto applySort = [this] {
        const auto mode = BrowseModel::SortMode(
            d->sortCombo->currentData().toInt());
        d->model->setSort(mode, d->sortDescAct->isChecked());
    };
    connect(d->sortCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [applySort](int) { applySort(); });
    connect(d->sortDescAct, &QAction::toggled, this, [applySort](bool) { applySort(); });

    nav->addSeparator();
    // 搜索
    auto* search = new QLineEdit;
    search->setObjectName(QStringLiteral("fbSearch"));   // S-BROWSE 片2:QSS 段命中
    search->setPlaceholderText(tr("搜索…"));
    search->setClearButtonEnabled(true);
    d->searchBox = search;   // 换目录时更新「在「X」中搜索…」占位

    // 角落快捷:新建文件夹(设计;放映选中已落地于菜单栏角落快捷栏)。
    auto* newFolderBtn = new QPushButton(tr("新建文件夹"), this);
    d->newFolderBtn = newFolderBtn;              // F21 片4:归档态护栏置灰
    newFolderBtn->setObjectName(QStringLiteral("fbNewFolder"));
    newFolderBtn->setAutoDefault(false);
    connect(newFolderBtn, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, tr("新建文件夹"), tr("名称:"), QLineEdit::Normal,
            tr("新建文件夹"), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        QDir cur(d->model->currentDir());
        if (cur.exists(name)) {
            QMessageBox::warning(this, tr("新建文件夹"),
                                 tr("「%1」已存在。").arg(name));
            return;
        }
        if (cur.mkdir(name)) {
            setDirectory(d->model->currentDir());   // 重扫显示新文件夹
        } else {
            QMessageBox::warning(this, tr("新建文件夹"),
                                 tr("无法创建「%1」(无权限或名称非法)。").arg(name));
        }
    });
    search->setClearButtonEnabled(true);
    // 复核修正(中):宽度只此一处定界(设计 210px 档随字高),避免
    // fixed/min/max 互相打架。
    search->setMaximumWidth(fontMetrics().height() * 13);
    nav->addWidget(search);
    nav->addWidget(newFolderBtn);
    connect(search, &QLineEdit::textChanged, this,
            [this](const QString& t) { d->model->setSearch(t); });

    nav->addSeparator();
    // 视图切换(网格/详情)— 与查看菜单同步
    QAction* viewToggleAct = nav->addAction(tr("网格/详情"));
    viewToggleAct->setCheckable(true);   // checked = 详情
    connect(viewToggleAct, &QAction::toggled, this, [this](bool details) {
        const int idx = details ? 1 : 0;
        if (d->viewStack->currentIndex() != idx)
            d->viewStack->setCurrentIndex(idx);
    });
    // 反向同步:菜单切换时回写工具栏动作。
    connect(d->viewStack, &QStackedWidget::currentChanged, this,
            [this, viewToggleAct](int idx) {
                const bool details = (idx == 1);
                if (viewToggleAct->isChecked() != details)
                    viewToggleAct->setChecked(details);
                if (d->menuDetailsAct && d->menuDetailsAct->isChecked() != details)
                    d->menuDetailsAct->setChecked(details);
                if (d->menuGridAct && d->menuGridAct->isChecked() == details)
                    d->menuGridAct->setChecked(!details);
            });

    nav->addSeparator();
    // 缩略图尺寸
    d->sizeSlider = new QSlider(Qt::Horizontal);
    d->sizeSlider->setRange(120, 260);   // 设计滑杆上限 260
    d->sizeSlider->setValue(168);
    d->sizeSlider->setMaximumWidth(120);
    nav->addWidget(d->sizeSlider);
    connect(d->sizeSlider, &QSlider::valueChanged, this,
            [this](int px) { d->grid->setCellSize(px); });

    nav->addSeparator();
    // 信息面板开关 — 与查看菜单同步
    d->toolbarInfoAct = nav->addAction(tr("信息面板"));
    d->toolbarInfoAct->setCheckable(true);
    d->toolbarInfoAct->setChecked(true);
    connect(d->toolbarInfoAct, &QAction::toggled, this, [this](bool on) {
        if (d->menuInfoAct && d->menuInfoAct->isChecked() != on)
            d->menuInfoAct->setChecked(on);   // 经 menuInfoAct 统一驱动 info 可见性
    });

    // ── 主体:树 | 视图栈 | 信息面板 ──
    // F21 片4:左栏堆叠(磁盘树 ↔ 归档虚拟树,设计 §3.3);中央顶部插归档
    // 模式条(设计 #arcbar,仅归档模式可见)。
    d->archiveTree = new ArchiveTreePanel;
    d->leftStack = new QStackedWidget;
    d->leftStack->addWidget(d->tree);          // index 0 = 磁盘
    d->leftStack->addWidget(d->archiveTree);   // index 1 = 归档
    d->arcBar = new ArchiveModeBar;
    d->arcBar->hide();
    auto* centerWrap = new QWidget;
    auto* centerLay = new QVBoxLayout(centerWrap);
    centerLay->setContentsMargins(0, 0, 0, 0);
    centerLay->setSpacing(0);
    centerLay->addWidget(d->arcBar);
    centerLay->addWidget(d->viewStack, 1);
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(d->leftStack);
    splitter->addWidget(centerWrap);
    splitter->addWidget(d->info);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);   // 中央视图栈占据伸展空间
    splitter->setStretchFactor(2, 0);
    splitter->setSizes({220, 720, 280});
    setCentralWidget(splitter);

    // ── 状态栏 ──
    d->statusLeft = new QLabel;
    d->statusLeft->setObjectName(QStringLiteral("fbStatusLeft"));
    d->statusRight = new QLabel;
    d->statusDisk = new QLabel;
    d->statusDisk->setObjectName(QStringLiteral("fbDisk"));
    statusBar()->addWidget(d->statusLeft, 1);
    statusBar()->addPermanentWidget(d->statusRight);
    statusBar()->addPermanentWidget(d->statusDisk);

    // ── 接线 ──
    connect(d->crumbs, &BreadcrumbBar::navigate, this, &FileBrowserWindow::setDirectory);
    connect(d->tree, &FolderTreePanel::navigate, this, &FileBrowserWindow::setDirectory);

    // ── F21 片4:归档模式接线 ──
    connect(d->crumbs, &BreadcrumbBar::archiveNavigate, this,
            [this](const QString& rel) { d->model->setArchiveInnerDir(rel); });
    connect(d->archiveTree, &ArchiveTreePanel::navigate, this,
            [this](const QString& rel) { d->model->setArchiveInnerDir(rel); });
    connect(d->arcBar, &ArchiveModeBar::closeRequested, this,
            [this] { d->model->leaveArchive(); });
    connect(d->model, &BrowseModel::archiveLoadProgress, this, [this](int n) {
        if (d->model->isArchiveMode())
            d->arcBar->setLoading(d->model->archiveDisplayName(), n);
    });
    // 归档 chrome 收敛:模式条形态/左栏切换/面包屑/护栏/工具栏读回——
    // 挂 reset+stateChanged 双源(Loading 无 reset,Ready/Empty/Error 有其一)。
    const auto syncArchiveChrome = [this] {
        const bool arc = d->model->isArchiveMode();
        d->leftStack->setCurrentWidget(
            arc ? static_cast<QWidget*>(d->archiveTree)
                : static_cast<QWidget*>(d->tree));
        d->arcBar->setVisible(arc);
        // 护栏(设计 G7):删除/新建文件夹/放映/评分归档态一律禁。
        if (d->deleteAct) d->deleteAct->setEnabled(!arc);
        if (d->slideshowAct) d->slideshowAct->setEnabled(!arc);
        if (d->newFolderBtn) d->newFolderBtn->setEnabled(!arc);
        d->info->setReadOnly(arc);
        d->info->setArchiveName(arc ? d->model->archiveDisplayName() : QString());
        // 工具栏读回(设计 §4.2):归档默认与磁盘快照恢复**两个方向**都同步
        // 控件(防各自为政)。
        {
            const QSignalBlocker b1(d->sortCombo);
            const QSignalBlocker b2(d->sortDescAct);
            const int idx = d->sortCombo->findData(int(d->model->sortMode()));
            if (idx >= 0) d->sortCombo->setCurrentIndex(idx);
            d->sortDescAct->setChecked(d->model->sortDescending());
        }
        // F27 片5:归档态过滤段置灰(effective 恒 All,二审 M5);控件始终
        // 回显**请求态**,退档由模型自动恢复生效值。
        if (d->kindCombo) {
            d->kindCombo->setEnabled(!arc);
            const QSignalBlocker bk(d->kindCombo);
            const int kidx = d->kindCombo->findData(int(d->model->kindFilter()));
            if (kidx >= 0) d->kindCombo->setCurrentIndex(kidx);
        }
        if (d->searchBox && d->searchBox->text() != d->model->search()) {
            const QSignalBlocker b3(d->searchBox);
            d->searchBox->setText(d->model->search());
        }
        if (!arc) {
            d->treeArchivePath.clear();
            return;   // 磁盘态 crumbs/tree 由 setDirectory 既有路径维护
        }
        const QString name = d->model->archiveDisplayName();
        d->crumbs->setArchiveContext(d->model->currentDir(), name,
                                     d->model->archiveInnerDir());
        const auto st = d->model->state();
        if (st == BrowseModel::State::Ready || st == BrowseModel::State::Empty) {
            const QString ext = QFileInfo(name).suffix().toUpper();
            d->arcBar->setReady(name, ext, d->model->archiveTotalImages(),
                                d->model->archiveTotalBytes(),
                                d->model->archiveFileBytes());
            // 树只在换档后重建一次(2 万条目全重建非 reset 级开销);
            // 虚拟目录切换只同步高亮。
            if (d->treeArchivePath != d->model->archivePath()) {
                d->treeArchivePath = d->model->archivePath();
                d->archiveTree->setTree(d->model->archiveTree(), name);
            }
            d->archiveTree->setCurrentDir(d->model->archiveInnerDir());
        } else if (st == BrowseModel::State::Loading) {
            d->arcBar->setLoading(name, 0);
        } else if (st == BrowseModel::State::Error) {
            // 片4 复核中1:错误终态显式化——停 shimmer + 错误文案 + 关闭钮
            // 可用(此前停留加载形态=永久转圈且无法从模式条退出)。
            d->arcBar->setError(name, d->lastArchiveError.isEmpty()
                                          ? tr("无法读取此压缩包")
                                          : d->lastArchiveError);
        }
    };
    connect(d->model, &BrowseModel::reset, this, syncArchiveChrome);
    connect(d->model, &BrowseModel::stateChanged, this,
            [syncArchiveChrome](BrowseModel::State, const QString&) {
                syncArchiveChrome();
            });

    connect(d->model, &BrowseModel::stateChanged, this,
            [this](BrowseModel::State state, const QString& detail) {
                if (state == BrowseModel::State::Error)
                    d->lastArchiveError = detail;   // arcBar Error 形态取用
                else if (state == BrowseModel::State::Loading)
                    d->lastArchiveError.clear();
                QString text;
                switch (state) {
                case BrowseModel::State::Loading: text = tr("正在加载…"); break;
                case BrowseModel::State::Ready:   text = QString(); break;   // reset() 会填充总计
                case BrowseModel::State::Empty:   text = tr("此文件夹为空"); break;
                case BrowseModel::State::Error:
                    text = detail.isEmpty() ? tr("加载失败")
                                            : tr("加载失败:%1").arg(detail);
                    break;
                }
                if (!text.isEmpty())
                    d->statusLeft->setText(text);
            });

    connect(d->model, &BrowseModel::reset, this, [this] {
        // 片4 复核中1:Loading/Error 的伴随 reset 不得用「0 张图片」摘要盖掉
        // 「正在加载…/加载失败:…」文案(磁盘错误文案被覆盖为既有缺陷,
        // 一并修复)。
        const auto st = d->model->state();
        if (st == BrowseModel::State::Loading || st == BrowseModel::State::Error)
            return;
        // F21 片4:归档态状态栏「档名 · 全包图片数 · 解压体量」;磁盘态原
        // 文案 + 压缩包计数(有才显)。
        if (d->model->isArchiveMode()) {
            d->statusLeft->setText(
                tr("%1 · %2 张图片 · 解压 %3")
                    .arg(d->model->archiveDisplayName())
                    .arg(d->model->archiveTotalImages())
                    .arg(QLocale().formattedDataSize(
                        qint64(d->model->archiveTotalBytes()))));
            return;
        }
        const QString size = QLocale().formattedDataSize(d->model->totalBytes());
        QString text = tr("%1 张图片 · %2 文件夹 · %3")
                           .arg(d->model->totalImages())
                           .arg(d->model->totalFolders())
                           .arg(size);
        if (d->model->totalArchives() > 0)
            text += tr(" · %1 个压缩包").arg(d->model->totalArchives());
        // F27 片5:视频计数(设计状态栏「… · M 段视频」,有才显)。
        if (d->model->totalVideos() > 0)
            text += tr(" · %1 段视频").arg(d->model->totalVideos());
        d->statusLeft->setText(text);
    });

    connect(d->grid, &ThumbnailGridView::selectionChanged, this,
            [this](const QStringList& paths) {
        if (paths.size() <= 1) return;   // 单选沿用焦点文件名显示
        // 单遍模型 O(m+k):集合命中累加,避免逐路径线性查
        // (Codex review 高级项:万张目录全选不得 O(k·m))。
        const QSet<QString> want(paths.begin(), paths.end());
        qint64 bytes = 0;
        for (int g = 0; g < d->model->groupCount(); ++g) {
            const int n = d->model->itemCount(g);
            for (int i = 0; i < n; ++i) {
                const auto& e = d->model->entryAt(g, i);
                if (want.contains(e.path)) bytes += e.bytes;
            }
        }
        d->statusRight->setText(
            tr("已选 %1 项 · %2")
                .arg(paths.size())
                .arg(QLocale().formattedDataSize(bytes)));
    });

    auto onFocusChanged = [this](const QString& path) {
        d->focusPath = path;
        BrowseModel::Entry e;
        if (entryByPath(d->model, path, e)) {
            d->info->showEntry(e);
            d->statusRight->setText(e.name);
            // F27 片5:焦点视频且旁表未回补 → 兜底请求(可视区外/详情态
            // 未触发提取时,面板字段仍能补齐;队列自带去重/负缓存)。
            if (e.kind == BrowseModel::Kind::Video
                && !d->model->videoMetaFor(path).valid)
                VideoThumbQueue::instance()->request(path);
        } else {
            d->info->clear();
            d->statusRight->clear();
        }
    };
    connect(d->grid, &ThumbnailGridView::focusEntryChanged, this, onFocusChanged);
    connect(d->details, &BrowseDetailsView::focusEntryChanged, this, onFocusChanged);

    // F27 片5:提帧队列元数据回补单点入旁表——entryMetaUpdated 联动网格
    // 胶囊/详情时长列;焦点条目再喂面板刷新字段组。
    connect(VideoThumbQueue::instance(), &VideoThumbQueue::videoMetaReady, this,
            [this](const QString& path, const janus::core::VideoMeta& meta) {
                d->model->applyVideoMeta(path, meta);   // 在册校验,异源丢弃
            });
    // 片5复核中1:invalidate 接入生产链——源切换(换目录/进出归档)清
    // 进程级队列的排队任务/负缓存/冷却(设计 T5「invalidate=源切换」;
    // 此前仅测试在调,坏文件修复后要到进程重启才能翻身)。窗口是模型
    // 属主,单点单发;invalidate 幂等,多窗口场景重入无害。
    connect(d->model, &BrowseModel::sourceChanged, this,
            [] { VideoThumbQueue::instance()->invalidate(); });
    connect(d->model, &BrowseModel::entryMetaUpdated, this,
            [this](const QString& path) {
                if (path != d->focusPath) return;
                BrowseModel::Entry e;
                if (entryByPath(d->model, path, e)) d->info->showEntry(e);
            });

    // 四个激活源统一经共享的 d->activate(含文件夹守卫):
    connect(d->grid, &ThumbnailGridView::activated, this, d->activate);
    connect(d->details, &BrowseDetailsView::activated, this, d->activate);
    connect(d->info, &FileInfoPanel::openRequested, this, d->activate);
    connect(d->info, &FileInfoPanel::editRequested, this, d->activate);

    // ── 主题:初次构建 + 订阅变更 ──
    rebuildStyleSheet(this, d->ctx);
    if (auto* bus = ctx ? ctx->eventBus() : nullptr) {
        QPointer<FileBrowserWindow> self(this);
        d->themeSub = bus->subscribe(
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

    // ── B1 star 收藏角标:经 IFavoritesService 建收藏集注入网格;
    //    模型重建与收藏变化(favorites.changed,可能来自任意线程)时
    //    重注;favorites 插件未装载 → 空集,优雅无星 ──
    d->refreshStars = [this] {
        QSet<QString> stars;
        if (auto* svc = (d->ctx && d->ctx->services())
                            ? d->ctx->services()
                                  ->get<janus::plugin::IFavoritesService>()
                            : nullptr) {
            const QStringList all = svc->allPaths();
            stars = QSet<QString>(all.begin(), all.end());
        }
        if (d->grid) d->grid->setStarredPaths(stars);
        if (d->details) d->details->setStarredPaths(stars);   // 片4:详情视图名称星同源
    };
    // 片8:树面板收藏夹分区——收藏图片的去重父目录。只随收藏变化重建
    // (favorites.changed/构造初始),不进 model reset 热路径(Codex 中级项)。
    d->refreshFavDirs = [this] {
        if (!d->tree) return;
        QSet<QString> dirSet;
        if (auto* svc = (d->ctx && d->ctx->services())
                            ? d->ctx->services()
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
        d->tree->setFavoriteDirs(dirs);
    };
    d->refreshFavDirs();   // 初始一次(插件此刻若未装载则为空,changed 再补)
    // 片4:信息面板名称星——showEntry 时现查服务(插件装卸随之生效)。
    d->info->setStarResolver([this](const QString& path) {
        auto* svc = (d->ctx && d->ctx->services())
                        ? d->ctx->services()
                              ->get<janus::plugin::IFavoritesService>()
                        : nullptr;
        return svc && svc->contains(path);
    });
    // 片4:网格评分点——CullStore 建表注入(reset 重注;面板点星即时联动)。
    d->refreshRatings = [this] {
        if (!d->grid || !d->model) return;
        QHash<QString, int> ratings;
        if (d->cull) {
            d->cull->reload();   // 拉对比选片窗等他处的新写
            for (int g = 0; g < d->model->groupCount(); ++g)
                for (int r = 0; r < d->model->itemCount(g); ++r) {
                    const auto& e = d->model->entryAt(g, r);
                    if (e.isFolder) continue;
                    const int rating = d->cull->record(e.path).rating;
                    if (rating > 0) ratings.insert(e.path, rating);
                }
        }
        d->grid->setRatings(ratings);
    };
    connect(d->info, &FileInfoPanel::ratingChanged, this,
            [this](const QString& path, int rating) {
                // 增量单点:面板点星不触发全目录 O(N) 建表(Codex 片4高级项)。
                if (d->grid) d->grid->setRating(path, rating);
            });
    connect(d->model, &BrowseModel::reset, this, [this] {
        d->refreshStars();
        d->refreshRatings();
    });
    if (auto* bus = ctx ? ctx->eventBus() : nullptr) {
        QPointer<FileBrowserWindow> self(this);
        d->favSub = bus->subscribe(
            QStringLiteral("favorites.changed"),
            [self](const QVariantMap&) {
                if (!self) return;
                QMetaObject::invokeMethod(
                    self.data(),
                    [self] {
                        if (!self) return;
                        if (self->d->refreshStars) self->d->refreshStars();
                        if (self->d->refreshFavDirs) self->d->refreshFavDirs();
                    },
                    Qt::QueuedConnection);
            });
    }

    setWindowTitle(tr("文件浏览"));
    resize(1200, 760);
}

FileBrowserWindow::~FileBrowserWindow() {
    if (d && d->ctx) {
        if (auto* bus = d->ctx->eventBus()) {
            if (d->themeSub != 0)
                bus->unsubscribe(d->themeSub);
            if (d->favSub != 0)
                bus->unsubscribe(d->favSub);
        }
    }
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
