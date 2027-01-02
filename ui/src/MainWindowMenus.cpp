#include <QCoreApplication>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QWindow>
#include "MainWindowImpl.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/ICanvasViewportService.h"
#include "janus/ui/WindowGeometryPolicy.h"
#include "WallpaperSetter.h"
#include "UrlImageFetcher.h"
#include "ProgressDialog.h"
#include "UrlOpenDialog.h"
#include "AnimationProbe.h"
#include "ImageView.h"
#include "DailyToolbarLayoutDialog.h"
#include "PixelResidencyController.h"
#include "MagnifierPanel.h"
#include "JanusStatusBar.h"
#include "SegmentedControl.h"
#include "ThumbSizeSelector.h"
#include "BrandBadge.h"
#include "DockToggleHandle.h"
#include "NavEdgeArrow.h"
#include "janus/uikit/IconRepository.h"
#include "janus/ui/ClipboardFileCache.h"
#include "janus/ui/WindowsOpenWithController.h"
#include "janus/ui/WindowsFileExplorerController.h"
#include "janus/ui/WindowsLockScreenController.h"
#include "janus/ui/WindowsShareController.h"
#include "AboutDialog.h"
#include "ConfirmDialog.h"
#include "CullStore.h"
#include "FileOpDialogs.h"
#include "FindBar.h"
#include "CanvasToast.h"
#include "TaskCard.h"
#include "CanvasBanner.h"
#include "PagePill.h"
#include "BookInfoCard.h"
#include "janus/core/Precision.h"   // B3-04:16 位取色
#include "janus/core/ArchiveBrowseSession.h"
#include <QCollator>
#include "TitleBarHitTest.h"
#include "MenuBarMenu.h"
#include "RatingStars.h"
#include "MetalBar.h"
#include "WindowControls.h"
#include "WindowTitleDrag.h"
#include <QAbstractButton>
#include <QLabel>
#include <QEvent>
#include <algorithm>
#include <functional>   // std::function（qbar 动作回调）
#include <utility>      // std::exchange（T9.2 pending 动作排水）
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"
#include "InfoManagerDialog.h"
#include "ThumbnailModel.h"
#include "SettingsDialog.h"
#include "TrayLifecycleCoordinator.h"   // F14 片6:驻留/退出纯决策
#include "janus/base/Logger.h"          // F35 片5:派发丢弃/守卫留痕
#include "GestureActions.h"             // F35 片5:动作目录(HUD 名/派发)
#include "GestureMap.h"                 // F35 片5:映射持久层
#include "GestureRecognizer.h"          // F35 片5:灵敏度档→阈值
#include "FileAssociation.h"   // F34 片4:首运行默认查看器引导(探测+判定)
#include "AnimPlaybackController.h"   // F18 HUD 片2:HUD 动画字段行数据源
#include "PlaybackBar.h"              // F18 片3:动图底部控制条
#include "janus/ui/GpuProbe.h"   // 片8:GPU 能力探测门禁
#include <QOpenGLWidget>         // 片8:GPU 画布视口
#include "CommandPalette.h"
#include "FloatToolbar.h"
#include "FullScreenBar.h"
#include "EditHistory.h"
#include "EditHistoryPanel.h"
#include "janus/core/EditRecord.h"
#include "DiagnosticsDialog.h"
#include "RawDevelopDialog.h"
#include "janus/core/RawDevelop.h"
#include "CompareBar.h"
#include "StateView.h"
#include "SlideshowWindow.h"
#include "CompareWindow.h"
#include "DuplicateCleanerWindow.h"
#include "MetadataPrivacyDialog.h"
#include "ViewerTabBar.h"
#include "ViewerTabModel.h"
#include "janus/core/MetadataPrivacy.h"
#include "PluginHubWindow.h"
#include "DualPageWindow.h"
#include "PrintPreviewDialog.h"
#include "PrintOptionsStore.h"
#include "UpdateChecker.h"
#include "UpdateInstaller.h"
#include "UpdateDialog.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/uikit/IThumbnailStripUiService.h"
#include "janus/core/ApngDecoder.h"   // F18 片3c:APNG 异步组帧
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/FrameCache.h"   // 16d:kFrameBudgetBytesPerMegapixel
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDocumentPixelStorage.h"
#include "janus/core/IImageSource.h"
#include "janus/core/IImagePyramid.h"
#include "janus/core/ImageExportSafety.h"
#include "janus/core/QuickSaver.h"
#include "janus/core/SafeSaver.h"
#include "janus/core/RecentFiles.h"
#include "janus/base/ConfigStore.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFavoritesService.h"   // D9:放映窗收藏服务注入
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/ThemeService.h"   // 字号缩放:驱动全局 QSS 重生成
#include <QAction>
#include <QActionGroup>
#include <QClipboard>
#include <QColor>
#include <QCloseEvent>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCursor>
#include <QDockWidget>
#include <QFrame>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QImage>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
#include <QShortcut>
#include <QKeySequence>
#include <QColorSpace>
#include <QLocale>
#include <QRegularExpression>
#include <QLabel>
#include <QDesktopServices>
#include <QSet>
#include <QStyle>
#include <QFutureWatcher>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>
#include <QLineEdit>
#include <QTextEdit>        // 片F3a:抢键守卫覆盖多行文本控件
#include <QPlainTextEdit>
#include <QComboBox>
#include <QSlider>
#include <QWindow>
#include <QStyleOptionMenuItem>
#include <QSysInfo>
#include <QScreen>       // 片F4:壁纸降采样按屏幕物理像素
#include <QScrollBar>
#include <QMovie>
#include <QListView>
#include <QListWidget>
#include <QHBoxLayout>
#include <QToolBar>
#include <QToolButton>
#include <QPainter>
#include <QTransform>
#include <QProcess>
#include <QApplication>
#include <QStyleHints>
#include <QSizePolicy>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <QShowEvent>
#include <QMoveEvent>
#include <QMimeData>
#include <QDateTime>   // 片F3:粘贴落盘文件名时间戳
#include <QUrl>
#include <QPointer>
#include <QtMath>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QEventLoop>
#include <optional>
#include <QWidgetAction>
#include <span>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>
#include <QTimer>
#include <QToolTip>
#include <QVariantMap>


namespace janus::ui {
using namespace janus::uikit;
using namespace janus::ui::mw_detail;


namespace {
// 菜单栏下的子菜单(含插件锚点建的)沿用 MenuBarMenu 的无图标画法。
QMenu* addMenuBarSubmenu(QMenu* parent, const QString& title) {
    if (auto* menu = qobject_cast<MenuBarMenu*>(parent)) return menu->addSubmenu(title);
    return parent->addMenu(title);
}

// 本模式可上工具栏的全部工具:默认工具在前,默认隐藏的备选在后(设计稿 B2-06)。
}  // namespace



void MainWindow::Impl::buildMenus() {
    setupMenuBarChrome();
    createTopLevelMenus();
    populateSettingsAndEditMenus();
    populatePluginAnchorMenus();
    populateFileMenu();
    populateViewMenu();
    populateHelpMenu();
    buildQuickBar();
}

void MainWindow::Impl::setupMenuBarChrome() {
    // 品牌徽标放菜单栏左角(对齐设计稿 .brand);菜单随其右排。
    m_brand = new BrandBadge(q);
    const auto chrome = UiShellRegistry::windowChromeBridge();
    const bool nativeTitleFusion = chrome
        && chrome->usesCustomFramelessChrome()
        && chrome->usesNativeTrafficLights()
        && q->menuBar()->isNativeMenuBar()
        && QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0
        && (!m_ctx || !m_ctx->config()
            || m_ctx->config()->get(QStringLiteral("ui/macos/nativeTitleBarFusion"), true).toBool());

    if (nativeTitleFusion) {
        m_macTitleBar = new QToolBar(q);
        m_macTitleBar->setObjectName(QStringLiteral("macTitleBar"));
        m_macTitleBar->setMovable(false);
        m_macTitleBar->setFloatable(false);
        m_macTitleBar->setContextMenuPolicy(Qt::PreventContextMenu);
        m_macTitleBar->setFixedHeight(38);
        auto* row = new QWidget(m_macTitleBar);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(78, 0, 12, 0);
        layout->setSpacing(8);
        m_brand->setParent(row);
        layout->addWidget(m_brand, 0, Qt::AlignVCenter);
        layout->addStretch(1);
        // 居中文档标题:右侧配重块镜像左侧(红绿灯安全区 + 徽标)宽度,让标题落在
        // 整条顶栏的几何中心,而不是「徽标右缘到栏右缘」的中点。
        m_macTitleDoc = new QLabel(row);
        m_macTitleDoc->setObjectName(QStringLiteral("macTitleDoc"));
        m_macTitleDoc->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
        m_macTitleDoc->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(m_macTitleDoc, 0, Qt::AlignVCenter);
        layout->addStretch(1);
        m_macTitleRightPad = new QWidget(row);
        m_macTitleRightPad->setObjectName(QStringLiteral("macTitleRightPad"));
        m_macTitleRightPad->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(m_macTitleRightPad, 0, Qt::AlignVCenter);
        m_macTitleBar->addWidget(row);
        m_titleDrag = new WindowTitleDragController(
            q, [] { return UiShellRegistry::windowChromeBridge(); }, q);
        m_titleDrag->addDragArea(m_macTitleBar);
        m_titleDrag->addDragArea(row);
        m_titleDrag->addDragArea(m_brand);
        q->addToolBar(Qt::TopToolBarArea, m_macTitleBar);
        q->addToolBarBreak(Qt::TopToolBarArea);
        m_titleBarDecor = new MetalBarDecor(
            m_macTitleBar, MetalEdge::Bottom,
            janus::uikit::metalBarPalette(janus::uikit::MetalBar::Title, chromeThemeMode()));
        syncMacTitleBarText();
    } else {
        q->menuBar()->setCornerWidget(m_brand, Qt::TopLeftCorner);
        if (chrome && chrome->usesCustomFramelessChrome() && !chrome->usesNativeTrafficLights()) {
            auto* rightCluster = new QWidget(q);
            rightCluster->setObjectName(QStringLiteral("menuRightCluster"));
            auto* rcl = new QHBoxLayout(rightCluster);
            rcl->setContentsMargins(0, 0, 0, 0);
            rcl->setSpacing(2);
            m_winControls = new WindowControls(rightCluster);
            rcl->addWidget(m_winControls);
            connect(m_winControls, &WindowControls::minimizeRequested, q, &QWidget::showMinimized);
            connect(m_winControls, &WindowControls::maximizeToggleRequested, q,
                    [this] { if (q->isMaximized()) q->showNormal(); else q->showMaximized(); });
            connect(m_winControls, &WindowControls::closeRequested, q, &QWidget::close);
            q->menuBar()->setCornerWidget(rightCluster, Qt::TopRightCorner);
        }
        // 品牌色金属标题栏(B2-12):底色在 QMenuBar 自绘前铺,失焦叠层置顶。
        m_titleBarDecor = new MetalBarDecor(
            q->menuBar(), MetalEdge::Bottom,
            janus::uikit::metalBarPalette(janus::uikit::MetalBar::Title, chromeThemeMode()));
        // B4:非原生菜单栏模式下 macOS 仍是融合顶栏(原生红绿灯),但不装 CSD
        // 边缘过滤器;菜单栏空白区必须可拖,否则出现零拖拽处理器真空带。
        if (chrome && chrome->usesCustomFramelessChrome()
            && QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0) {
            if (!m_titleDrag) {
                m_titleDrag = new WindowTitleDragController(
                    q, [] { return UiShellRegistry::windowChromeBridge(); }, q);
            }
            m_titleDrag->addDragArea(q->menuBar());
        }
    }
    applyChromeTheme();
    // 菜单栏换字号 / 换主题后,窗控跟随菜单项高度(eventFilter → syncWindowControlsHeight)。
    q->menuBar()->installEventFilter(q);
}

void MainWindow::Impl::syncMacTitleBarText() {
    if (!m_macTitleDoc || !m_macTitleBar) return;
    QString text = q->windowTitle();
    text.remove(QStringLiteral("[*]"));
    const QString suffix = QStringLiteral(" — JanusPic");
    if (text.endsWith(suffix)) text.chop(suffix.size());
    if (text.isEmpty() || text == QLatin1String("JanusPic")) {
        text = qtTrId("看图工作台");
    } else if (q->isWindowModified()) {
        text += QStringLiteral(" ●");
    }
    if (m_macTitleDoc->text() != text) m_macTitleDoc->setText(text);
    if (m_macTitleRightPad && m_brand) {
        // 左起:78 安全区 + 徽标宽 + 2x8 间距;右止:配重 + 2x8 间距 + 12 边距。
        m_macTitleRightPad->setFixedWidth(74 + m_brand->sizeHint().width());
    }
    const auto bar = janus::uikit::metalBarPalette(janus::uikit::MetalBar::Title, chromeThemeMode());
    QColor ink = bar.ink;
    ink.setAlpha(190);
    const QString qss = QStringLiteral("background: transparent; color: %1; font-size: 12px;")
                            .arg(ink.name(QColor::HexArgb));
    if (m_macTitleDoc->styleSheet() != qss) m_macTitleDoc->setStyleSheet(qss);
}

void MainWindow::Impl::createTopLevelMenus() {
    // 菜单栏(设计稿 B2-04)是全部功能的骨架,不随使用模式变化。菜单与子菜单都用
    // MenuBarMenu:不画工具栏共用动作带来的图标,左侧统一留勾选列。
    const auto topMenu = [this](const QString& title) {
        auto* menu = new MenuBarMenu(title, q);
        q->menuBar()->addMenu(menu);
        return menu;
    };
    m_fileMenu     = topMenu(qtTrId("文件(&F)"));
    m_editMenu     = topMenu(qtTrId("编辑(&E)"));   // 片U1
    m_viewMenu     = topMenu(qtTrId("视图(&V)"));
    m_pluginMenu   = topMenu(qtTrId("插件(&P)"));
    m_settingsMenu = topMenu(qtTrId("设置(&S)"));
    m_helpMenu     = topMenu(qtTrId("帮助(&H)"));

    m_anchorMenus.insert(QStringLiteral("main_menu/file"),    m_fileMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/edit"),    m_editMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/view"),    m_viewMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/plugins"), m_pluginMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/help"),    m_helpMenu);
}

void MainWindow::Impl::populateSettingsAndEditMenus() {
    auto* settingsAct = m_settingsMenu->addAction(qtTrId("设置..."));
    settingsAct->setMenuRole(QAction::PreferencesRole);
    settingsAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
    connect(settingsAct, &QAction::triggered, q, &MainWindow::onSettings);

    // 片U1:全局编辑撤销/重做——编辑类插件统一经 applyImage 换帧,此处是
    // 用户侧唯一回撤入口;无历史时置灰(refreshUndoActions 联动)。
    m_editPanelAct = new QAction(qtTrId("编辑记录"), q);
    m_editPanelAct->setObjectName(QStringLiteral("actEditHistory"));
    m_editPanelAct->setCheckable(true);
    connect(m_editPanelAct, &QAction::toggled, q, [this](bool on) { showEditHistoryPanel(on); });
    m_undoAct = m_editMenu->addAction(qtTrId("撤销(&U)"));
    m_undoAct->setObjectName(QStringLiteral("actEditUndo"));
    m_undoAct->setShortcut(QKeySequence::Undo);   // Windows: Ctrl+Z
    m_undoAct->setEnabled(false);
    connect(m_undoAct, &QAction::triggered, q, &MainWindow::onEditUndo);
    m_redoAct = m_editMenu->addAction(qtTrId("重做(&R)"));
    m_redoAct->setObjectName(QStringLiteral("actEditRedo"));
    m_redoAct->setShortcut(QKeySequence::Redo);   // Windows: Ctrl+Y
    m_redoAct->setEnabled(false);
    connect(m_redoAct, &QAction::triggered, q, &MainWindow::onEditRedo);
    m_editMenu->addAction(m_editPanelAct);   // B7-T4 编辑记录
    m_rawDevelopAct = m_editMenu->addAction(qtTrId("RAW 显影…"));   // B7-T5,只对 RAW 可用
    m_rawDevelopAct->setObjectName(QStringLiteral("actRawDevelop"));
    m_rawDevelopAct->setEnabled(false);
    connect(m_rawDevelopAct, &QAction::triggered, q, [this] { onRawDevelop(); });

    // 片F3(P30):剪贴板互通。复制走显示帧(含已应用编辑,与保存链路同源),
    // 粘贴支持位图(截图)与文件/目录 URL;位图落临时 PNG 走常规打开。
    m_editMenu->addSeparator();
    m_copyImageAct = m_editMenu->addAction(qtTrId("复制图像(&C)"));
    m_copyImageAct->setObjectName(QStringLiteral("actEditCopyImage"));
    m_copyImageAct->setShortcut(QKeySequence::Copy);   // Windows: Ctrl+C
    m_copyImageAct->setEnabled(false);
    m_copyImageAct->setStatusTip(
        qtTrId("把当前显示图像复制到剪贴板（含已应用的编辑效果）"));
    connect(m_copyImageAct, &QAction::triggered, q, &MainWindow::onCopyImage);

    m_copyFileAct = m_editMenu->addAction(qtTrId("复制文件(&F)"));
    m_copyFileAct->setObjectName(QStringLiteral("actEditCopyFile"));
    m_copyFileAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
    m_copyFileAct->setEnabled(false);
    m_copyFileAct->setStatusTip(
        qtTrId("把当前图片文件复制到剪贴板（粘贴到资源管理器/聊天工具即为文件）"));
    connect(m_copyFileAct, &QAction::triggered, q, &MainWindow::onCopyFile);

    m_pasteAct = m_editMenu->addAction(qtTrId("粘贴(&P)"));
    m_pasteAct->setObjectName(QStringLiteral("actEditPaste"));
    m_pasteAct->setShortcut(QKeySequence::Paste);   // Windows: Ctrl+V
    m_pasteAct->setStatusTip(qtTrId("打开剪贴板中的图像（截图）或文件/文件夹"));
    connect(m_pasteAct, &QAction::triggered, q, &MainWindow::onPasteClipboard);
    // 可用态随剪贴板内容联动(本进程与外部进程的变更都经 dataChanged 到达)。
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged,
            q, [this] { if (!QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive) || QGuiApplication::focusWindow()) refreshPasteAction(); });
    refreshPasteAction();
}

void MainWindow::Impl::populatePluginAnchorMenus() {
    auto* pluginHubAct = m_pluginMenu->addAction(qtTrId("插件中心..."));
    connect(pluginHubAct, &QAction::triggered, q, &MainWindow::onPluginHub);
    auto* pluginManagerAct = m_pluginMenu->addAction(qtTrId("插件管理..."));
    connect(pluginManagerAct, &QAction::triggered, q, &MainWindow::onPluginManager);
    m_pluginMenu->addSeparator();

    // 插件命令分类子菜单:顶层只留固定项 + 4 组,不再平铺全部插件命令。
    // 锚点段为稳定英文 id(main_menu/plugins/<组>),显示名中文;
    // 归组映射见 groupedPluginAnchor(按命令 id 的插件段查表)。
    const struct { const char* seg; const char* objName; QString title; } kGroups[] = {
        {"adjust",    "pluginGroupAdjust",    qtTrId("调整增强(&A)")},
        {"decorate",  "pluginGroupDecorate",  qtTrId("修饰叠加(&D)")},
        {"transform", "pluginGroupTransform", qtTrId("变换尺寸(&T)")},
        {"tools",     "pluginGroupTools",     qtTrId("工具(&U)")},
    };
    for (const auto& g : kGroups) {
        QMenu* sub = addMenuBarSubmenu(m_pluginMenu, g.title);
        sub->setObjectName(QLatin1String(g.objName));
        m_anchorMenus.insert(QStringLiteral("main_menu/plugins/") + QLatin1String(g.seg), sub);
    }
}

void MainWindow::Impl::populateFileMenu() {

    auto* openAct = m_fileMenu->addAction(qtTrId("打开(&O)..."));
    openAct->setObjectName(QStringLiteral("daily.open"));
    m_dailyActions.insert(QStringLiteral("open"), openAct);
    openAct->setShortcut(QKeySequence::Open);
    connect(openAct, &QAction::triggered, q, &MainWindow::onActionOpen);

    auto* openDirAct = m_fileMenu->addAction(qtTrId("打开文件夹(&D)..."));
    openDirAct->setObjectName(QStringLiteral("daily.openFolder"));
    m_dailyActions.insert(QStringLiteral("openFolder"), openDirAct);
    openDirAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    connect(openDirAct, &QAction::triggered, q, &MainWindow::onActionOpenFolder);

    // F11(P42) 网络 URL 直接打开:输入/粘贴图片网址,下载到临时区走常规打开。
    // 快捷入口另有 Ctrl+V 粘贴链接(onPasteClipboard 识别 http/https 文本)。
    auto* openUrlAct = m_fileMenu->addAction(qtTrId("打开网络图片(&U)..."));
    openUrlAct->setObjectName(QStringLiteral("actFileOpenUrl"));
    openUrlAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_U));
    openUrlAct->setStatusTip(qtTrId("输入或粘贴图片网址，下载后直接查看"));
    connect(openUrlAct, &QAction::triggered, q, &MainWindow::onOpenFromUrl);
    q->addAction(openUrlAct);

    // F45: multi-tab menu actions (MenuBarMenu submenu keeps File menu compact
    // while exposing every tab action to shortcuts and Command Palette).
    QMenu* tabMenu = addMenuBarSubmenu(m_fileMenu, qtTrId("标签页(&B)"));
    tabMenu->setObjectName(QStringLiteral("menuFileTabs"));
    m_newTabAct = tabMenu->addAction(qtTrId("新建标签页"));
    m_newTabAct->setObjectName(QStringLiteral("actTabNew"));
    m_newTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_N));
    connect(m_newTabAct, &QAction::triggered, q, &MainWindow::onNewTab);
    q->addAction(m_newTabAct);

    m_openInNewTabAct = tabMenu->addAction(qtTrId("在新标签页中打开…"));
    m_openInNewTabAct->setObjectName(QStringLiteral("actTabOpenNew"));
    m_openInNewTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    connect(m_openInNewTabAct, &QAction::triggered, q, &MainWindow::onOpenInNewTab);
    q->addAction(m_openInNewTabAct);

    m_closeTabAct = tabMenu->addAction(qtTrId("关闭标签页"));
    m_closeTabAct->setObjectName(QStringLiteral("actTabClose"));
    m_closeTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_W));
    m_closeTabAct->setEnabled(false);
    connect(m_closeTabAct, &QAction::triggered, q, &MainWindow::onCloseCurrentTab);
    q->addAction(m_closeTabAct);

    m_closeOtherTabsAct = tabMenu->addAction(qtTrId("关闭其他标签页"));
    m_closeOtherTabsAct->setObjectName(QStringLiteral("actTabCloseOthers"));
    m_closeOtherTabsAct->setEnabled(false);
    connect(m_closeOtherTabsAct, &QAction::triggered, q, &MainWindow::onCloseOtherTabs);

    tabMenu->addSeparator();
    m_prevTabAct = tabMenu->addAction(qtTrId("上一个标签页"));
    m_prevTabAct->setObjectName(QStringLiteral("actTabPrev"));
    m_prevTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab));
    m_prevTabAct->setEnabled(false);
    connect(m_prevTabAct, &QAction::triggered, q, &MainWindow::onPrevTab);
    q->addAction(m_prevTabAct);

    m_nextTabAct = tabMenu->addAction(qtTrId("下一个标签页"));
    m_nextTabAct->setObjectName(QStringLiteral("actTabNext"));
    m_nextTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab));
    m_nextTabAct->setEnabled(false);
    connect(m_nextTabAct, &QAction::triggered, q, &MainWindow::onNextTab);
    q->addAction(m_nextTabAct);

    // 文件浏览窗：发 browseRequested 让 main 唤起/前置 FileBrowserWindow。
    auto* browseAct = m_fileMenu->addAction(qtTrId("浏览…"));
    browseAct->setObjectName(QStringLiteral("daily.browse"));
    m_dailyActions.insert(QStringLiteral("browse"), browseAct);
    connect(browseAct, &QAction::triggered, q, &MainWindow::browseRequested);

    m_recentMenu = addMenuBarSubmenu(m_fileMenu, qtTrId("最近文件(&R)"));
    connect(m_recentMenu, &QMenu::aboutToShow, q, [this]() {
        if (m_recentMenuDirty) rebuildRecentMenu();
    });

    // P09：按时间分组的浏览历史（最近文件只直显前若干条，完整历史在此）
    auto* historyAct = m_fileMenu->addAction(qtTrId("浏览历史(&Y)..."));
    historyAct->setObjectName(QStringLiteral("daily.history"));
    m_dailyActions.insert(QStringLiteral("history"), historyAct);
    historyAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H));
    connect(historyAct, &QAction::triggered, q, &MainWindow::onRecentHistory);
    q->addAction(historyAct);

    m_fileMenu->addSeparator();
    m_propertiesAct = m_fileMenu->addAction(qtTrId("属性(&I)..."));
    m_propertiesAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
    m_propertiesAct->setEnabled(false);
    connect(m_propertiesAct, &QAction::triggered, q, &MainWindow::onImageProperties);
    m_fileMenu->addSeparator();

    // P07：安全另存为——按配置策略擦除元数据，core::SafeSaver 原子写盘。
    m_safeSaveAct = m_fileMenu->addAction(qtTrId("安全另存为(&E)..."));
    m_safeSaveAct->setStatusTip(
        qtTrId("另存为新文件，清除文本、EXIF/GPS 等隐私信息，保留色彩与分辨率信息（策略可在设置菜单配置）"));
    m_safeSaveAct->setEnabled(false);
    connect(m_safeSaveAct, &QAction::triggered, q, &MainWindow::onSafeSaveAs);

    // F30：无损隐私元数据擦除与 EXIF 编辑（JPEG/PNG/WebP 不重编码像素）。
    m_metadataPrivacyAct = m_fileMenu->addAction(qtTrId("隐私擦除与 EXIF 编辑…"));
    m_metadataPrivacyAct->setObjectName(QStringLiteral("actMetadataPrivacy"));
    m_metadataPrivacyAct->setStatusTip(
        qtTrId("无损抹除 GPS/隐私元数据，或修改拍摄时间、方向、作者与版权信息"));
    m_metadataPrivacyAct->setEnabled(false);
    connect(m_metadataPrivacyAct, &QAction::triggered, q, &MainWindow::onMetadataPrivacy);
    m_dailyActions.insert(QStringLiteral("metadataPrivacy"), m_metadataPrivacyAct);

    // P10：免对话框快速另存为。QImage 写盘不带元数据；命名冲突自动追加 "(n)"。
    m_quickSaveMenu = addMenuBarSubmenu(m_fileMenu, qtTrId("快速另存为(&Q)"));
    m_quickSaveMenu->menuAction()->setStatusTip(
        qtTrId("免对话框按默认参数另存 PNG/JPG/WebP/TIFF（JPG q=92 / WebP q=85）"));
    m_quickSaveMenu->setEnabled(false);
    // B4-07:格式行带参数(无损 / 质量),上次用的格式打点;点格式即保存。
    const struct { const char* name; QString detail; const char* suffix; } kQuickFormats[] = {
        {"PNG", qtTrId("无损"), "png"},
        {"JPG", qtTrId("质量 %1").arg(92), "jpg"},
        {"WebP", qtTrId("质量 %1").arg(85), "webp"},
        {"TIFF", qtTrId("无损"), "tif"},
    };
    const QString lastFormat = (m_ctx && m_ctx->config())
        ? m_ctx->config()->get(QStringLiteral("ui/quickSaveFormat"), QStringLiteral("png")).toString()
        : QStringLiteral("png");
    auto* formatGroup = new QActionGroup(m_quickSaveMenu);
    formatGroup->setExclusive(true);
    for (const auto& f : kQuickFormats) {
        auto* act = m_quickSaveMenu->addAction(
            QStringLiteral("%1 · %2").arg(QString::fromLatin1(f.name), f.detail));
        const QString suffix = QString::fromLatin1(f.suffix);
        act->setCheckable(true);
        act->setChecked(suffix == lastFormat);
        formatGroup->addAction(act);
        connect(act, &QAction::triggered, q, [this, act, suffix]() {
            act->setChecked(true);
            if (m_ctx && m_ctx->config())
                m_ctx->config()->set(QStringLiteral("ui/quickSaveFormat"), suffix);
            q->onQuickSaveTo(suffix);
        });
    }
    m_quickSaveMenu->addSeparator();
    m_quickSaveDirMenu = addMenuBarSubmenu(m_quickSaveMenu, qtTrId("输出目录"));
    auto* quickDirMenu = m_quickSaveDirMenu;
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const QString curMode = cfg
            ? cfg->get(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same")).toString()
            : QStringLiteral("same");
        auto* group = new QActionGroup(quickDirMenu);
        auto addMode = [&](const QString& text, const QString& mode) {
            QAction* a = quickDirMenu->addAction(text);
            a->setCheckable(true);
            a->setChecked(curMode == mode);
            group->addAction(a);
            return a;
        };
        QAction* sameAct = addMode(qtTrId("与原图同目录"), QStringLiteral("same"));
        QAction* deskAct = addMode(qtTrId("桌面"),       QStringLiteral("desktop"));
        QAction* custAct = addMode(qtTrId("自定义..."),   QStringLiteral("custom"));
        // B4-07:截图在临时文件夹时「与原图同目录」给出提醒;自定义行带上所选路径。
        connect(quickDirMenu, &QMenu::aboutToShow, q, [this, sameAct, custAct] {
            const QString current = (m_ctx && m_ctx->document()) ? m_ctx->document()->currentPath() : QString();
            const QString tempShots = QDir::cleanPath(QDir::tempPath() + QStringLiteral("/JanusPic/screenshots"));
            const bool inTemp = !current.isEmpty()
                && QDir::cleanPath(QFileInfo(current).absolutePath())
                       .startsWith(tempShots, Qt::CaseInsensitive);
            sameAct->setText(inTemp ? qtTrId("与原图同目录（截图在临时文件夹，关闭后会被清理）")
                                    : qtTrId("与原图同目录"));
            const QString path = (m_ctx && m_ctx->config())
                ? m_ctx->config()->get(QStringLiteral("ui/quickSaveDirPath"), QString{}).toString()
                : QString{};
            custAct->setText(path.isEmpty() ? qtTrId("自定义...")
                                            : qtTrId("自定义…（%1）").arg(QDir::toNativeSeparators(path)));
        });
        if (!deskAct->isChecked() && !custAct->isChecked()) sameAct->setChecked(true);
        connect(sameAct, &QAction::triggered, q, [this]() {
            if (m_ctx && m_ctx->config())
                m_ctx->config()->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same"));
        });
        connect(deskAct, &QAction::triggered, q, [this]() {
            if (m_ctx && m_ctx->config())
                m_ctx->config()->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("desktop"));
        });
        connect(custAct, &QAction::triggered, q, [this, sameAct, deskAct, custAct]() {
            auto* cfg = m_ctx ? m_ctx->config() : nullptr;
            const QString prev = cfg
                ? cfg->get(QStringLiteral("ui/quickSaveDirPath"), QString{}).toString()
                : QString{};
            const QString picked = QFileDialog::getExistingDirectory(
                q, qtTrId("选择快速另存为输出目录"), prev);
            if (picked.isEmpty()) {
                // 取消选择：勾选回退到当前配置的模式
                const QString mode = cfg
                    ? cfg->get(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same")).toString()
                    : QStringLiteral("same");
                sameAct->setChecked(mode == QLatin1String("same"));
                deskAct->setChecked(mode == QLatin1String("desktop"));
                custAct->setChecked(mode == QLatin1String("custom"));
                return;
            }
            if (cfg) {
                cfg->set(QStringLiteral("ui/quickSaveDirPath"), picked);
                cfg->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("custom"));
            }
        });
    }

    m_printAct = m_fileMenu->addAction(qtTrId("打印..."));
    m_printAct->setEnabled(false);
    m_printAct->setStatusTip(
        qtTrId("打印当前图片（适配页面，原生预览可选纸张/方向/边距/份数）"));
    connect(m_printAct, &QAction::triggered, q, &MainWindow::onPrint);

    // Snow viewer parity: expose the Windows Share contract from the daily
    // More menu and the image canvas context menu. Keep the action out of
    // non-Windows menus because the platform API is not available there.
    const auto shellCaps = UiShellRegistry::shellCapabilities(); if (shellCaps.systemShare) {
    m_shareAct = m_fileMenu->addAction(qtTrId("分享"));
    m_shareAct->setObjectName(QStringLiteral("actFileShare"));
    m_shareAct->setEnabled(false);
    m_shareAct->setStatusTip(qtTrId("通过 Windows 分享当前图片文件"));
    connect(m_shareAct, &QAction::triggered, q, &MainWindow::onShareCurrent);
    } if (shellCaps.openWithChooser) {
    m_openWithAct = m_fileMenu->addAction(qtTrId("用其他程序打开..."));
    m_openWithAct->setObjectName(QStringLiteral("actFileOpenWith"));
    m_openWithAct->setEnabled(false);
    m_openWithAct->setStatusTip(qtTrId("使用 Windows 打开方式选择其他图片程序"));
    connect(m_openWithAct, &QAction::triggered, q, &MainWindow::onOpenWithCurrent);
    } if (shellCaps.fileManagerReveal) {
    m_revealInExplorerAct = m_fileMenu->addAction(qtTrId("在资源管理器中显示"));
    m_revealInExplorerAct->setObjectName(QStringLiteral("actFileRevealInExplorer"));
    m_revealInExplorerAct->setEnabled(false);
    m_revealInExplorerAct->setStatusTip(qtTrId("在 Windows 文件资源管理器中定位当前图片"));
    connect(m_revealInExplorerAct, &QAction::triggered,
            q, &MainWindow::onRevealCurrentInExplorer);
    }

    // 片F4(P31):设为壁纸三样式子菜单。显示帧(含已应用编辑)经降采样落
    // AppData 固定路径后交系统渲染;样式由注册表键控制,应用侧不合成。
    m_wallpaperMenu = addMenuBarSubmenu(m_fileMenu, qtTrId("设为壁纸(&W)"));
    m_wallpaperMenu->setObjectName(QStringLiteral("menuFileWallpaper"));
    m_wallpaperMenu->menuAction()->setStatusTip(
        qtTrId("把当前显示图像设为桌面壁纸（含已应用的编辑效果）"));
    m_wallpaperMenu->setEnabled(false);
    const struct { WallpaperStyle style; const char* objName; QString text; }
        kWallpaperStyles[] = {
            {WallpaperStyle::Fill,   "actFileWallpaperFill",   qtTrId("填充（推荐）")},
            {WallpaperStyle::Center, "actFileWallpaperCenter", qtTrId("居中")},
            {WallpaperStyle::Tile,   "actFileWallpaperTile",   qtTrId("平铺")},
        };
    for (const auto& s : kWallpaperStyles) {
        QAction* act = m_wallpaperMenu->addAction(s.text);
        act->setObjectName(QLatin1String(s.objName));
        connect(act, &QAction::triggered, q,
                [this, style = s.style]() { setWallpaperWithStyle(style); });
    }
    if (shellCaps.lockScreenWallpaper) {
    m_wallpaperMenu->addSeparator();
    m_lockScreenAct = m_wallpaperMenu->addAction(qtTrId("设置为锁屏背景"));
    m_lockScreenAct->setObjectName(QStringLiteral("actFileLockScreen"));
    m_lockScreenAct->setEnabled(false);
    m_lockScreenAct->setStatusTip(qtTrId("把当前显示图像设为 Windows 锁屏背景"));
    connect(m_lockScreenAct, &QAction::triggered,
            q, &MainWindow::onSetLockScreenBackground);
    }

    // 插件挂到「文件」的命令(收藏插件的 收藏 / 取消收藏、收藏夹…)排在这两条分隔线
    // 之间,不落到「退出」之后;没有插件时相邻分隔线由 QMenu 合并。
    m_fileMenu->addSeparator();
    m_anchorSlots.insert(m_fileMenu, m_fileMenu->addSeparator());

    // 片F2a:重命名当前文件。F2 对齐主流看图器;成功后无缝续看新路径。
    m_renameAct = m_fileMenu->addAction(qtTrId("重命名(&M)..."));
    m_renameAct->setObjectName(QStringLiteral("actFileRename"));
    m_renameAct->setShortcut(QKeySequence(Qt::Key_F2));
    m_renameAct->setEnabled(false);
    m_renameAct->setStatusTip(
        qtTrId("重命名当前图片文件（同名不覆盖，缩放/朝向随新名保持）"));
    connect(m_renameAct, &QAction::triggered, q, &MainWindow::onRenameCurrent);

    // 片F2b:复制到/移动到文件夹。目标经目录框选择并记住上次;同名冲突
    // 复用 P10 三选语义(confirmOverwrite 关时自动让位,永不覆盖)。
    m_copyToAct = m_fileMenu->addAction(qtTrId("复制到文件夹(&C)..."));
    m_copyToAct->setObjectName(QStringLiteral("actFileCopyTo"));
    m_copyToAct->setEnabled(false);
    m_copyToAct->setStatusTip(qtTrId("把当前图片复制到所选文件夹（原图不动）"));
    connect(m_copyToAct, &QAction::triggered, q, &MainWindow::onCopyToFolder);

    m_moveToAct = m_fileMenu->addAction(qtTrId("移动到文件夹(&V)..."));
    m_moveToAct->setObjectName(QStringLiteral("actFileMoveTo"));
    m_moveToAct->setEnabled(false);
    m_moveToAct->setStatusTip(qtTrId("把当前图片移动到所选文件夹（随后续看相邻图片）"));
    connect(m_moveToAct, &QAction::triggered, q, &MainWindow::onMoveToFolder);

    // A5:删除当前图。回收站/永久按 ui/general/deleteMode,删除后跳最近邻。
    m_deleteAct = m_fileMenu->addAction(qtTrId("删除(&T)"));
    m_deleteAct->setShortcut(QKeySequence::Delete);
    m_deleteAct->setEnabled(false);
    m_deleteAct->setStatusTip(
        qtTrId("删除当前图片（回收站或永久删除，可在设置▸常规配置）"));
    connect(m_deleteAct, &QAction::triggered, q, &MainWindow::onDeleteCurrent);

    m_fileMenu->addSeparator();
    // 不设 QKeySequence::Quit:Windows 上它是 PC 键盘没有的 Exit 键,菜单里只会多一个
    // 「Exit」读数;关窗仍是 Alt+F4。
    auto* quitAct = m_fileMenu->addAction(qtTrId("退出(&X)"));
    quitAct->setMenuRole(QAction::QuitRole);
    // F14 片6:显式退出走 requestQuit(close-to-tray 下 close 会驻留,
    // 「文件→退出」必须真退,设计 T5)。
    connect(quitAct, &QAction::triggered, q, &MainWindow::requestQuit);
}

void MainWindow::Impl::populateViewMenu() {
    // 视图 — 缩放
    auto* fitAct = m_viewMenu->addAction(qtTrId("适应窗口"));
    fitAct->setObjectName(QStringLiteral("daily.fit"));
    m_dailyActions.insert(QStringLiteral("fit"), fitAct);
    fitAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(fitAct, &QAction::triggered, m_view, &ImageView::fitToWindow);

    auto* actualAct = m_viewMenu->addAction(qtTrId("实际大小"));
    actualAct->setObjectName(QStringLiteral("daily.actual"));
    m_dailyActions.insert(QStringLiteral("actual"), actualAct);
    actualAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_1));
    connect(actualAct, &QAction::triggered, m_view, &ImageView::actualSize);

    auto* zoomInAct = m_viewMenu->addAction(qtTrId("放大"));
    zoomInAct->setObjectName(QStringLiteral("daily.zoomIn"));
    m_dailyActions.insert(QStringLiteral("zoomIn"), zoomInAct);
    zoomInAct->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Plus),
                             QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    connect(zoomInAct, &QAction::triggered, m_view, &ImageView::zoomIn);

    auto* zoomOutAct = m_viewMenu->addAction(qtTrId("缩小"));
    zoomOutAct->setObjectName(QStringLiteral("daily.zoomOut"));
    m_dailyActions.insert(QStringLiteral("zoomOut"), zoomOutAct);
    zoomOutAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    connect(zoomOutAct, &QAction::triggered, m_view, &ImageView::zoomOut);

    // 视图 — 旋转 / 翻转（显示级，不改源文件；快捷键对齐设计悬浮工具栏稿 Ctrl+L/R）
    auto* rotateRightAct = m_viewMenu->addAction(qtTrId("向右旋转 90°"));
    rotateRightAct->setObjectName(QStringLiteral("daily.rotateRight"));
    m_dailyActions.insert(QStringLiteral("rotateRight"), rotateRightAct);
    rotateRightAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    connect(rotateRightAct, &QAction::triggered, m_view, &ImageView::rotateRight);
    q->addAction(rotateRightAct);   // 全屏隐藏菜单时快捷键仍生效

    auto* rotateLeftAct = m_viewMenu->addAction(qtTrId("向左旋转 90°"));
    rotateLeftAct->setObjectName(QStringLiteral("daily.rotateLeft"));
    m_dailyActions.insert(QStringLiteral("rotateLeft"), rotateLeftAct);
    rotateLeftAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
    connect(rotateLeftAct, &QAction::triggered, m_view, &ImageView::rotateLeft);
    q->addAction(rotateLeftAct);

    auto* flipHAct = m_viewMenu->addAction(qtTrId("水平翻转"));
    connect(flipHAct, &QAction::triggered, m_view, &ImageView::flipHorizontal);

    auto* flipVAct = m_viewMenu->addAction(qtTrId("垂直翻转"));
    connect(flipVAct, &QAction::triggered, m_view, &ImageView::flipVertical);

    // P04 文件名搜索：Ctrl+F 唤出搜索栏（addAction 到窗口，全屏隐藏菜单时仍生效）
    auto* findAct = m_viewMenu->addAction(qtTrId("查找文件名(&F)..."));
    findAct->setObjectName(QStringLiteral("daily.find"));
    m_dailyActions.insert(QStringLiteral("find"), findAct);
    findAct->setShortcut(QKeySequence::Find);
    findAct->setStatusTip(qtTrId("按文件名过滤当前文件夹（支持子串/通配符/正则）"));
    connect(findAct, &QAction::triggered, q, &MainWindow::onFindToggle);
    q->addAction(findAct);

    // 视图 — 浏览（同时 addAction 到窗口，保证全屏隐藏菜单后快捷键仍生效）
    auto* prevAct = m_viewMenu->addAction(qtTrId("上一张"));
    prevAct->setObjectName(QStringLiteral("daily.prev"));
    m_dailyActions.insert(QStringLiteral("prev"), prevAct);
    prevAct->setShortcut(QKeySequence(Qt::Key_Left));
    connect(prevAct, &QAction::triggered, q, &MainWindow::onNavPrev);
    q->addAction(prevAct);

    auto* nextAct = m_viewMenu->addAction(qtTrId("下一张"));
    nextAct->setObjectName(QStringLiteral("daily.next"));
    m_dailyActions.insert(QStringLiteral("next"), nextAct);
    nextAct->setShortcut(QKeySequence(Qt::Key_Right));
    connect(nextAct, &QAction::triggered, q, &MainWindow::onNavNext);
    q->addAction(nextAct);

    auto* firstAct = m_viewMenu->addAction(qtTrId("第一张"));
    firstAct->setObjectName(QStringLiteral("daily.first"));
    m_dailyActions.insert(QStringLiteral("first"), firstAct);
    firstAct->setShortcut(QKeySequence(Qt::Key_Home));
    connect(firstAct, &QAction::triggered, q, &MainWindow::onNavFirst);
    q->addAction(firstAct);

    auto* lastAct = m_viewMenu->addAction(qtTrId("最后一张"));
    lastAct->setObjectName(QStringLiteral("daily.last"));
    m_dailyActions.insert(QStringLiteral("last"), lastAct);
    lastAct->setShortcut(QKeySequence(Qt::Key_End));
    connect(lastAct, &QAction::triggered, q, &MainWindow::onNavLast);
    q->addAction(lastAct);

    // T8.2:多页文档翻页(Ctrl+PgUp/PgDn,IrfanView/XnView 同键惯例)。
    // pageCount>1 才启用,边界方向禁用不循环(扫描件语义,设计 T8 §2.4)。
    m_prevPageAct = m_viewMenu->addAction(qtTrId("上一页"));
    m_prevPageAct->setObjectName(QStringLiteral("actPrevPage"));
    m_prevPageAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageUp));
    m_prevPageAct->setEnabled(false);
    connect(m_prevPageAct, &QAction::triggered, q, [this]() {
        if (auto* doc = m_ctx ? m_ctx->document() : nullptr;
            doc && confirmLeaveEditedImage())
            doc->setCurrentPage(doc->currentPage() - 1);
    });
    q->addAction(m_prevPageAct);

    m_nextPageAct = m_viewMenu->addAction(qtTrId("下一页"));
    m_nextPageAct->setObjectName(QStringLiteral("actNextPage"));
    m_nextPageAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageDown));
    m_nextPageAct->setEnabled(false);
    connect(m_nextPageAct, &QAction::triggered, q, [this]() {
        if (auto* doc = m_ctx ? m_ctx->document() : nullptr;
            doc && confirmLeaveEditedImage())
            doc->setCurrentPage(doc->currentPage() + 1);
    });
    q->addAction(m_nextPageAct);

    if (m_thumbDock) {
        QAction* toggleThumb = m_thumbDock->toggleViewAction();
        toggleThumb->setText(qtTrId("缩略图栏(&T)"));
        toggleThumb->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_T));
        m_viewMenu->addAction(toggleThumb);
        q->addAction(toggleThumb);
    }

    // 窗口悬浮工具栏开关:默认开,持久化;显隐还叠加「有图 && 非全屏」条件。
    m_floatBarAct = m_viewMenu->addAction(qtTrId("悬浮工具栏(&B)"));
    m_floatBarAct->setCheckable(true);
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        m_floatBarAct->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/floatToolbar/visible"), true).toBool());
    }
    connect(m_floatBarAct, &QAction::toggled, q, [this](bool on) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/floatToolbar/visible"), on);
        refreshFloatToolbar();
    });

    // 缩略图大小（P03）：四档预设，运行时生效并持久化
    auto* thumbSizeMenu = addMenuBarSubmenu(m_viewMenu, qtTrId("缩略图大小(&Z)"));
    const std::pair<int, QString> thumbnailSizes[] = {
        {48, qtTrId("小 (48px)")}, {96, qtTrId("中 (96px)")},
        {128, qtTrId("大 (128px)")}, {192, qtTrId("特大 (192px)")}};
    for (const auto& [px, label] : thumbnailSizes) {
        auto* act = thumbSizeMenu->addAction(label);
        connect(act, &QAction::triggered, q, [this, px]() { setThumbnailSize(px); });
    }

    m_hudAct = m_viewMenu->addAction(qtTrId("信息浮层(&H)"));   // 与「属性」对话框区分(简报附录 B #2)
    m_hudAct->setCheckable(true);
#ifdef Q_OS_MACOS
    m_hudAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
#else
    m_hudAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
#endif
    connect(m_hudAct, &QAction::toggled, q, &MainWindow::onHudToggled);
    q->addAction(m_hudAct);

    // P05 颜色拾取器
    m_pickerAct = m_viewMenu->addAction(qtTrId("颜色拾取(&P)"));
    m_pickerAct->setCheckable(true);
    m_pickerAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_P));
    m_pickerAct->setStatusTip(qtTrId("激活后移动鼠标查看像素颜色，左键点击复制到剪贴板"));
    connect(m_pickerAct, &QAction::toggled, q, &MainWindow::onPickerToggled);
    q->addAction(m_pickerAct);

    // 片G1(F04/P22) 画中画放大:常驻角落面板放大显示鼠标所在区域细节(修图审片)。
    m_magnifierAct = m_viewMenu->addAction(qtTrId("画中画放大(&M)"));
    m_magnifierAct->setObjectName(QStringLiteral("actMagnifierPanel"));
    m_magnifierAct->setCheckable(true);
#ifdef Q_OS_MACOS
    m_magnifierAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M));
#else
    m_magnifierAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_M));
#endif
    m_magnifierAct->setStatusTip(qtTrId("常驻小窗放大显示鼠标所在区域"));
    connect(m_magnifierAct, &QAction::toggled, q, &MainWindow::onMagnifierToggled);
    q->addAction(m_magnifierAct);   // 全屏隐藏菜单时快捷键仍生效
    // F04 片1:面板头部关闭钮 → 取消勾选(经 toggled 走同一关闭路径)。
    connect(m_view, &ImageView::magnifierCloseRequested, m_magnifierAct,
            [act = m_magnifierAct]() { act->setChecked(false); });
    // F04 片2:读数镜像到状态栏(无读数/关面板即清段)。
    connect(m_view, &ImageView::magnifierReadoutChanged, q,
            [this](bool valid, int zoomFactor, QPoint srcPixel, QColor c) {
                if (!m_statusBar) return;
                if (valid)
                    m_statusBar->setMagnifierInfo(zoomFactor, srcPixel, c,
                                                  m_view && m_view->magnifierPinned());
                else
                    m_statusBar->clearMagnifier();
            });
    // F04 片3:P/G 裸键(仅面板开启时启用;文本控件聚焦时经
    // ShortcutOverride 自然让位,同 F18 Space/,/. 模式)。
    // F04 终轮确认:P/G 不进快捷键表(Qt 对同时匹配的多上下文快捷键判
    // ambiguous 而非择优,插件命令重绑 P/G 即双双失效)——实际按键由
    // ImageView::keyPressEvent 处理;动作保留供程序触发/可发现性,
    // 提示文案标注键位。
    m_magnifierPinAct = new QAction(qtTrId("固定取样点 (P)"), q);
    m_magnifierPinAct->setObjectName(QStringLiteral("actMagnifierPin"));
    m_magnifierPinAct->setEnabled(false);
    connect(m_magnifierPinAct, &QAction::triggered, q, [this]() {
        if (auto* p = m_view->findChild<MagnifierPanel*>())
            p->setPinned(!p->isPinned());
    });
    m_magnifierGridAct = new QAction(qtTrId("像素网格 (G)"), q);
    m_magnifierGridAct->setObjectName(QStringLiteral("actMagnifierGrid"));
    m_magnifierGridAct->setEnabled(false);
    connect(m_magnifierGridAct, &QAction::triggered, q, [this]() {
        if (auto* p = m_view->findChild<MagnifierPanel*>())
            p->setPixelGridEnabled(!p->pixelGridEnabled());
    });
    // F04 片3:停靠角变化 → 信息 HUD 左上让位重算。
    connect(m_view, &ImageView::magnifierDockChanged, q,
            [this](int) { updateHud(); });

    m_overlayAct = m_viewMenu->addAction(qtTrId("鸟瞰图(&O)"));
    m_overlayAct->setCheckable(true);
    m_overlayAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    connect(m_overlayAct, &QAction::toggled, q, &MainWindow::onOverlayToggled);
    q->addAction(m_overlayAct);   // 全屏隐藏菜单时快捷键仍生效

    // 片F5(P24) 前后对比:把打开时原图按竖直分界叠在编辑结果左半,拖动揭示。
    // 仅在存在编辑历史(可撤销)时可用;快捷键 `\`(Lightroom 惯例)。
    m_beforeAfterAct = m_viewMenu->addAction(qtTrId("前后对比(&B)"));
    m_beforeAfterAct->setObjectName(QStringLiteral("actBeforeAfter"));
    m_beforeAfterAct->setCheckable(true);
    m_beforeAfterAct->setShortcut(QKeySequence(Qt::Key_Backslash));
    m_beforeAfterAct->setStatusTip(qtTrId("拖动分界线对比编辑前后（需有编辑历史）"));
    m_beforeAfterAct->setEnabled(false);
    connect(m_beforeAfterAct, &QAction::toggled, q, &MainWindow::onBeforeAfterToggled);
    q->addAction(m_beforeAfterAct);   // 全屏隐藏菜单时快捷键仍生效

    auto* fsAct = m_viewMenu->addAction(qtTrId("全屏"));
    fsAct->setObjectName(QStringLiteral("daily.fullscreen"));
    m_dailyActions.insert(QStringLiteral("fullscreen"), fsAct);
    fsAct->setShortcut(QKeySequence(Qt::Key_F11));
    connect(fsAct, &QAction::triggered, q, &MainWindow::onActionFullScreen);
    q->addAction(fsAct);

    auto* slideshowAct = m_viewMenu->addAction(qtTrId("幻灯片放映"));
    slideshowAct->setObjectName(QStringLiteral("daily.slideshow"));
    m_dailyActions.insert(QStringLiteral("slideshow"), slideshowAct);
    slideshowAct->setShortcut(QKeySequence(Qt::Key_F5));
    connect(slideshowAct, &QAction::triggered, q, &MainWindow::onSlideshow);
    q->addAction(slideshowAct);

    auto* compareAct = m_viewMenu->addAction(qtTrId("对比选片"));
    compareAct->setObjectName(QStringLiteral("actCompare"));
    connect(compareAct, &QAction::triggered, q, &MainWindow::onCompare);
    auto* screenshotLibAct = m_viewMenu->addAction(qtTrId("截屏专栏…"));
    screenshotLibAct->setObjectName(QStringLiteral("actScreenshotLibrary"));
    screenshotLibAct->setIconText(qtTrId("截屏专栏"));
    screenshotLibAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
    screenshotLibAct->setToolTip(QStringLiteral("%1 (%2)").arg(
        qtTrId("截屏专栏"),
        screenshotLibAct->shortcut().toString(QKeySequence::NativeText)));
    screenshotLibAct->setStatusTip(
        qtTrId("打开截屏专栏，集中查看、全文检索与再次编辑历史截屏"));
    connect(screenshotLibAct, &QAction::triggered, q, &MainWindow::onScreenshotLibrary);
    q->addAction(screenshotLibAct);
    auto* dupCleanerAct = m_viewMenu->addAction(qtTrId("重复与相似图片清理…"));
    dupCleanerAct->setObjectName(QStringLiteral("actDuplicateCleaner"));
    connect(dupCleanerAct, &QAction::triggered, q, &MainWindow::onDuplicateCleaner);
    auto* dualPageAct = m_viewMenu->addAction(qtTrId("双页阅读"));
    dualPageAct->setObjectName(QStringLiteral("actDualPage"));
    connect(dualPageAct, &QAction::triggered, q, &MainWindow::onDualPage);
    // 使用模式的专属工具按键名复用这些动作(UsageModes.h),不另建同快捷键副本。
    m_dailyActions.insert(QStringLiteral("compare"), compareAct);
    m_dailyActions.insert(QStringLiteral("screenshotLibrary"), screenshotLibAct);
    m_dailyActions.insert(QStringLiteral("duplicates"), dupCleanerAct);
    m_dailyActions.insert(QStringLiteral("dualPage"), dualPageAct);
    m_dailyActions.insert(QStringLiteral("paste"), m_pasteAct);
    m_dailyActions.insert(QStringLiteral("copyImage"), m_copyImageAct);
    m_dailyActions.insert(QStringLiteral("copyFile"), m_copyFileAct);
    m_dailyActions.insert(QStringLiteral("print"), m_printAct);
    m_dailyActions.insert(QStringLiteral("undo"), m_undoAct);
    m_dailyActions.insert(QStringLiteral("redo"), m_redoAct);
    m_dailyActions.insert(QStringLiteral("beforeAfter"), m_beforeAfterAct);
    // B2 切片 B:模式专属工具需要、此前没有的命令(漫画与长图 / 整理与选片)。
    m_openBookAct = new QAction(qtTrId("打开书册…"), q);
    m_openBookAct->setObjectName(QStringLiteral("actOpenBook"));
    connect(m_openBookAct, &QAction::triggered, q, [this] { onOpenBook(); });
    m_dailyActions.insert(QStringLiteral("openBook"), m_openBookAct);
    m_readDirAct = new QAction(qtTrId("阅读方向"), q);
    m_readDirAct->setObjectName(QStringLiteral("actReadDirection"));
    connect(m_readDirAct, &QAction::triggered, q, [this] { toggleReadDirection(); });
    m_dailyActions.insert(QStringLiteral("readDirection"), m_readDirAct);
    m_coverAloneAct = new QAction(qtTrId("封面单页"), q);
    m_coverAloneAct->setObjectName(QStringLiteral("actCoverAlone"));
    m_coverAloneAct->setCheckable(true);
    connect(m_coverAloneAct, &QAction::toggled, q, [this](bool on) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("dualPage/coverAlone"), on);
    });
    m_dailyActions.insert(QStringLiteral("coverAlone"), m_coverAloneAct);
    m_goToPageAct = new QAction(qtTrId("跳页…"), q);
    m_goToPageAct->setObjectName(QStringLiteral("actGoToPage"));
    connect(m_goToPageAct, &QAction::triggered, q, [this] { onGoToPage(); });
    m_dailyActions.insert(QStringLiteral("goToPage"), m_goToPageAct);
    m_cull = std::make_unique<CullStore>(m_ctx ? m_ctx->config() : nullptr);
    for (int rating = 0; rating <= 5; ++rating) {
        auto* rate = new QAction(rating == 0 ? qtTrId("清除评分") : qtTrId("%1 星").arg(rating), q);
        rate->setObjectName(QStringLiteral("actRate%1").arg(rating));
        rate->setCheckable(rating > 0);
        connect(rate, &QAction::triggered, q, [this, rating] { setCurrentRating(rating); });
        m_dailyActions.insert(QStringLiteral("rate%1").arg(rating), rate);
        m_rateActs.append(rate);
    }
    refreshReaderActions();

    m_paletteAct = m_viewMenu->addAction(qtTrId("命令面板..."));
    // Ctrl+K 为主(既有习惯);Ctrl+Shift+P 对齐设计快捷键表(P25)。
    m_paletteAct->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_K),
                                QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P)});
    connect(m_paletteAct, &QAction::triggered, q, &MainWindow::onCommandPalette);
    q->addAction(m_paletteAct);   // 菜单未弹也生效（historyAct 先例）

    auto* escAct = new QAction(q);
    escAct->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(escAct, &QAction::triggered, q, [this]() {
        // B3-04:取色中先退出取色,再按一次才退出全屏。
        if (m_pickerAct && m_pickerAct->isChecked()) {
            m_pickerAct->setChecked(false);
            return;
        }
        if (q->isFullScreen()) q->onActionFullScreen();
    });
    q->addAction(escAct);

    m_safeSaveAct->setShortcut(QKeySequence::Save);
    m_safeSaveAct->setObjectName(QStringLiteral("daily.saveCopy"));
    m_dailyActions.insert(QStringLiteral("saveCopy"), m_safeSaveAct);
    m_dailyActions.insert(QStringLiteral("properties"), m_propertiesAct);
    auto* themeAct = m_viewMenu->addAction(qtTrId("切换深/浅主题"));
    m_dailyActions.insert(QStringLiteral("theme"), themeAct);
    connect(themeAct, &QAction::triggered, q, [this] { toggleThemeMode(); });
    auto* restoreAct = m_viewMenu->addAction(qtTrId("恢复日常看图布局"));
    restoreAct->setObjectName(QStringLiteral("actRestoreDailyLayout"));
    m_dailyActions.insert(QStringLiteral("restoreDaily"), restoreAct);
    connect(restoreAct, &QAction::triggered, q, [this] { restoreDailyLayout(); });

    // 视图 ▸ 主题:跟随使用模式(默认)/ 绿白 / 红黑 / 跟随系统,与设置 ▸ 外观同一配置;
    // 手选颜色即退出跟随。
    m_themeMenu = addMenuBarSubmenu(m_viewMenu, qtTrId("主题"));
    m_themeMenu->setObjectName(QStringLiteral("menuViewTheme"));
    {
        auto* group = new QActionGroup(m_themeMenu);
        const struct { const char* name; QString text; ThemeChoice choice; } kThemes[] = {
            {"actThemeMode",   qtTrId("跟随使用模式"), ThemeChoice::Mode},
            {"actThemeLight",  qtTrId("绿白"),     ThemeChoice::Light},
            {"actThemeDark",   qtTrId("红黑"),     ThemeChoice::Dark},
            {"actThemeSystem", qtTrId("跟随系统"), ThemeChoice::System},
        };
        for (const auto& theme : kThemes) {
            QAction* act = m_themeMenu->addAction(theme.text);
            act->setObjectName(QLatin1String(theme.name));
            act->setCheckable(true);
            group->addAction(act);
            connect(act, &QAction::triggered, q,
                    [this, choice = theme.choice] { setThemeChoice(choice); });
        }
        connect(m_themeMenu, &QMenu::aboutToShow, q, [this] { syncThemeMenu(); });
        syncThemeMenu();
    }

    // 视图菜单次序(设计稿 B2-04):缩放、旋转与翻转 ▸、导航与翻页 ▸、查找 | 浮层与面板
    // 开关 | 全屏与放映 | 全部功能、主题 ▸、恢复布局。动作在上面按功能分块创建,这里只
    // 定次序;「切换深/浅主题」留在「更多」与命令面板,菜单栏用「主题」子菜单。
    auto* turnMenu = addMenuBarSubmenu(m_viewMenu, qtTrId("旋转与翻转"));
    auto* navMenu = addMenuBarSubmenu(m_viewMenu, qtTrId("导航与翻页"));
    const auto arrange = [](QMenu* menu, const QList<QAction*>& order) {
        for (QAction* action : menu->actions()) menu->removeAction(action);   // 只摘不删
        for (QAction* action : order) {
            if (action) menu->addAction(action);
            else menu->addSeparator();
        }
    };
    arrange(turnMenu, {rotateRightAct, rotateLeftAct, flipHAct, flipVAct});
    arrange(navMenu, {prevAct, nextAct, firstAct, lastAct, nullptr, m_prevPageAct, m_nextPageAct});
    QList<QAction*> viewOrder{zoomInAct, zoomOutAct, fitAct, actualAct,
                              turnMenu->menuAction(), navMenu->menuAction(), findAct, nullptr,
                              m_hudAct, m_overlayAct, m_floatBarAct, m_pickerAct, m_magnifierAct,
                              m_beforeAfterAct};
    if (m_thumbDock) viewOrder.append(m_thumbDock->toggleViewAction());
    viewOrder << thumbSizeMenu->menuAction() << nullptr
              << fsAct << slideshowAct << compareAct << screenshotLibAct << dualPageAct << nullptr
              << m_paletteAct << m_themeMenu->menuAction() << restoreAct;
    arrange(m_viewMenu, viewOrder);
}

void MainWindow::Impl::populateHelpMenu() {
    // F34 片4:默认查看器引导常驻入口(直达设置→文件关联)。
    auto* setDefaultAct = m_helpMenu->addAction(
        qtTrId("设为默认看图器…"));
    setDefaultAct->setObjectName(QStringLiteral("actSetDefaultViewer"));
    connect(setDefaultAct, &QAction::triggered, q,
            [this]() { q->openSettingsPage(qtTrId("文件关联")); });

    // B11-T1:版本、程序路径与各扩展名打开路径的只读诊断(可修复旧路径残留)。
    auto* diagAct = m_helpMenu->addAction(qtTrId("版本与打开路径诊断…"));
    diagAct->setObjectName(QStringLiteral("actDiagnostics"));
    connect(diagAct, &QAction::triggered, q, &MainWindow::onDiagnostics);

    m_helpMenu->addSeparator();
    auto* aboutAct = m_helpMenu->addAction(qtTrId("关于 JanusPic"));
    aboutAct->setMenuRole(QAction::AboutRole);
    connect(aboutAct, &QAction::triggered, q, &MainWindow::onActionAbout);
}


QMenu* MainWindow::Impl::ensureMenuForAnchor(const QString& anchor) {
    if (anchor.isEmpty()) return m_pluginMenu;
    if (auto it = m_anchorMenus.constFind(anchor); it != m_anchorMenus.constEnd())
        return *it;

    const QStringList parts = anchor.split('/', Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.first() != QStringLiteral("main_menu"))
        return m_pluginMenu;

    QMenu* parent = nullptr;
    QString runningPath;
    for (int i = 0; i < parts.size(); ++i) {
        if (i == 0) { runningPath = parts.first(); continue; }
        runningPath += QLatin1Char('/');
        runningPath += parts.at(i);
        if (auto it = m_anchorMenus.constFind(runningPath); it != m_anchorMenus.constEnd()) {
            parent = *it;
        } else {
            QMenu* base = parent ? parent : m_pluginMenu;
            QMenu* sub  = addMenuBarSubmenu(base, parts.at(i));
            m_anchorMenus.insert(runningPath, sub);
            parent = sub;
        }
    }
    return parent ? parent : m_pluginMenu;
}


void MainWindow::Impl::rebuildRecentMenu() {
    m_recentMenuDirty = false;
    if (!m_recentMenu) return;
    m_recentMenu->clear();
    const QStringList items = m_recent ? m_recent->items() : QStringList{};
    if (m_stateView) m_stateView->setRecentFiles(items);   // 同步欢迎屏 chips（含清空路径）
    if (items.isEmpty()) {
        auto* empty = m_recentMenu->addAction(qtTrId("(无)"));
        empty->setEnabled(false);
        return;
    }
    int i = 1;
    for (const QString& path : items) {
        if (i > kRecentMenuMax) break;   // 超出部分走"浏览历史"
        auto* act = m_recentMenu->addAction(
            QStringLiteral("&%1  %2").arg(i++).arg(QFileInfo(path).fileName()));
        act->setToolTip(path);
        connect(act, &QAction::triggered, q, [this, path]() { openPath(path); });
    }
    m_recentMenu->addSeparator();
    auto* clearAct = m_recentMenu->addAction(qtTrId("清除最近记录"));
    connect(clearAct, &QAction::triggered, q, [this]() {
        if (m_recent) m_recent->clear();
        rebuildRecentMenu();
    });
}


void MainWindow::onRecentHistory() { d->openInfoManager(1); }


void MainWindow::Impl::buildPaletteCommands() {
    if (m_palette) m_palette->setCommands(paletteCommands());
}


QList<PaletteCommand> MainWindow::Impl::paletteCommands() {
    refreshQuickEditActions();
    // 插件命令 QAction*→id 反向表（内置动作不在表内，靠合成 id 兜底）。
    QHash<QAction*, QString> idByAction;
    for (auto it = m_commandActions.constBegin(); it != m_commandActions.constEnd(); ++it)
        idByAction.insert(it.value(), it.key());
    QSet<QMenu*> exMenus;
    if (m_recentMenu)       exMenus.insert(m_recentMenu);
    if (m_quickSaveDirMenu) exMenus.insert(m_quickSaveDirMenu);
    if (m_themeMenu)        exMenus.insert(m_themeMenu);
    QSet<QAction*> exActions;
    if (m_paletteAct) exActions.insert(m_paletteAct);
    auto commands = collectCommandsFromMenuBar(q->menuBar(), idByAction, exMenus, exActions);
    const struct { const char* key; const char* keywords; } aliases[] = {
        {"open", "打开 图片 open image file"},
        {"openFolder", "打开文件夹 open folder directory"},
        {"browse", "浏览 文件夹 browser folder"},
        {"history", "最近 历史 recent history"},
        {"fit", "适应窗口 fit window"}, {"actual", "实际大小 原尺寸 actual size 100%"},
        {"zoomIn", "放大 zoom in"}, {"zoomOut", "缩小 zoom out"},
        {"rotateLeft", "左旋转 rotate left"}, {"rotateRight", "右旋转 rotate right"},
        {"find", "查找 文件名 search find filename"},
        {"prev", "上一张 previous image"}, {"next", "下一张 next image"},
        {"first", "第一张 first image"}, {"last", "最后一张 last image"},
        {"fullscreen", "全屏 fullscreen"}, {"slideshow", "幻灯片 放映 slideshow play"},
        {"theme", "主题 深色 浅色 theme dark light"},
        {"saveCopy", "保存 副本 安全另存 save copy export"},
        {"properties", "属性 信息 拍摄参数 properties info exif metadata"},
        {"metadataPrivacy", "隐私 擦除 GPS EXIF 元数据 编辑 privacy strip metadata gps exif"},
        {"screenshotLibrary", "截屏专栏 截屏仓库 截图历史 贴图 screenshot library history gallery"},
        {"duplicates", "重复 相似 清理 去重 duplicate similar cleaner dedupe"},
        {"restoreDaily", "日常看图 恢复布局 daily view restore layout"},
    };
    QList<PaletteAction> extra;
    for (const auto& entry : aliases)
        extra.append({QStringLiteral("builtin/") + QLatin1String(entry.key),
                      m_dailyActions.value(QLatin1String(entry.key)),
                      // 「切换深/浅主题」不在菜单栏里,面板里仍归「视图」组
                      qstrcmp(entry.key, "theme") == 0 ? qtTrId("视图") : QString(),
                      QString::fromUtf8(entry.keywords)});
    // Reuse the registered plugin action, not the quick-menu proxy. This keeps
    // its shortcut, lifecycle and one execution route across all entry points.
    const struct { const char* id; const char* keywords; } editAliases[] = {
        {"com.janus.geometry.crop-rotate", "裁剪 剪裁 crop trim"},
        {"com.janus.resize.dialog", "调整尺寸 改大小 缩放尺寸 resize size"},
        {"com.janus.annotation.workbench", "标注 文字 箭头 annotate annotation text arrow"},
        {"com.janus.mosaic.workbench", "马赛克 打码 模糊 mosaic redact blur"},
        {"com.janus.ocr.extract", "提取文字 识别文字 OCR text recognize"},
        {"com.janus.screenshot.capture-region", "截图 截屏 区域 窗口 屏幕 screenshot capture snip region window"},
    };
    for (const auto& entry : editAliases)
        extra.append({QString::fromLatin1(entry.id),
                      m_commandActions.value(QString::fromLatin1(entry.id)), {},
                      QString::fromUtf8(entry.keywords)});
    extra.append({QStringLiteral("builtin/animationToggle"), m_animToggleAct, qtTrId("视图"),
                  QString::fromUtf8("动图 播放 暂停 animation play pause")});
    extra.append({QStringLiteral("builtin/animationPreviousFrame"), m_animStepBackAct, qtTrId("视图"),
                  QString::fromUtf8("动图 上一帧 animation previous frame")});
    extra.append({QStringLiteral("builtin/animationNextFrame"), m_animStepFwdAct, qtTrId("视图"),
                  QString::fromUtf8("动图 下一帧 animation next frame")});
    appendPaletteActions(commands, extra);
    // The menu stays reachable for recovery. The per-tool proxy guards only
    // availability; command execution and shortcut ownership stay unchanged.
    for (auto& command : commands) {
        if (auto* availability = m_quickEditActions.value(command.id))
            command.enabledActions.append(availability);
    }
    // B10-01:插件没加载(已禁用 / 待重启 / 加载失败 / 找不到)的编辑工具也列出来,
    // 写明原因;执行 = 打开插件中心并定位到那个插件。
    {
        const auto plugins = m_pluginManager ? toHubItems(m_pluginManager->entries())
                                             : QVector<HubItem>{};
        QSet<QString> seen;
        for (const auto tools : {std::span<const QuickEditTool>(kQuickEditTools),
                                 std::span<const QuickEditTool>(kCreateEditTools)})
            for (const auto& tool : tools) {
                const QString id = QString::fromLatin1(tool.commandId);
                if (seen.contains(id) || m_commandActions.value(id)) continue;
                seen.insert(id);
                const HubItem* plugin = nullptr;
                for (const auto& item : plugins)
                    if (item.id == QLatin1String(tool.pluginId)) { plugin = &item; break; }
                const auto availability =
                    editToolAvailability(plugin, EditDocumentState::Ready, false, false);
                if (availability.available()) continue;
                QAction*& fix = m_paletteFixActions[id];
                if (!fix) {
                    fix = new QAction(q);
                    const QString pluginId = QString::fromLatin1(tool.pluginId);
                    connect(fix, &QAction::triggered, q, [this, pluginId, fix] {
                        if (fix->property("janusRestartFix").toBool())
                            QTimer::singleShot(0, q, &MainWindow::requestRestart);
                        else
                            openQuickEditToolManager(pluginId);
                    });
                }
                // B10-01:已设为启用、只差重启的,下一步就是重启本身。
                const bool restartFix = availability.blocker == EditToolBlocker::RestartRequired;
                fix->setProperty("janusRestartFix", restartFix);
                fix->setText(qtTrId(tool.title));
                PaletteCommand c;
                c.id = id;
                c.action = fix;
                c.title = cleanCommandTitle(fix->text());
                c.category = mapCategory(id, {});
                designMetaFor(c.title, &c.keywords, &c.pluginCode);
                c.unavailableReason = availability.summary;
                c.fixLabel = restartFix ? qtTrId("立即重启") : qtTrId("去插件中心");
                c.followsActionState = true;
                refreshCommandActionState(c);
                commands.append(c);
            }
    }
    return commands;
}


// 设计 B10-10:「「水印」不是偏好设置。……在 编辑 ▸ 添加水印；这个插件现在已禁用。」
// 位置取动作所在的菜单链(不在菜单里的取面板分类);不可用时接上原因。
QString MainWindow::Impl::settingsCommandHint(const QString& query) {
    if (query.isEmpty()) return {};
    for (const PaletteCommand& c : paletteCommands()) {
        if (!c.title.contains(query, Qt::CaseInsensitive)
            && !c.keywords.contains(query, Qt::CaseInsensitive))
            continue;
        QStringList path;
        QAction* inner = c.action;
        for (int depth = 0; depth < 4 && inner; ++depth) {
            QMenu* holder = nullptr;
            for (QObject* o : inner->associatedObjects())
                if ((holder = qobject_cast<QMenu*>(o))) break;
            if (!holder) break;
            path.prepend(cleanCommandTitle(holder->title()));
            inner = holder->menuAction();
        }
        path.removeAll(QString());
        const QString where = path.isEmpty()
            ? qtTrId("全部功能 ▸ %1").arg(c.category)
            : path.join(QStringLiteral(" ▸ ")) + QStringLiteral(" ▸ ") + c.title;
        QString text = qtTrId("「%1」不是偏好设置。「%2」在 %3。").arg(query, c.title, where);
        if (!c.unavailableReason.isEmpty())
            text += qtTrId("现在不可用：%1。").arg(c.unavailableReason);
        return text;
    }
    return {};
}


void MainWindow::onCommandPalette() { showCommandPalette({}); }


void MainWindow::showCommandPalette(const QString& query) {
    if (!d->m_ctx) return;
    if (!d->m_palette) {
        d->m_palette = new CommandPalette(d->m_ctx, this);
        connect(d->m_palette, &CommandPalette::commandExecuted, this, [this](const QString& id) {
            auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
            if (!cfg) return;
            const QStringList mru =
                cfg->get(QStringLiteral("ui/palette/recentIds"), QStringList{}).toStringList();
            cfg->set(QStringLiteral("ui/palette/recentIds"), pushRecent(mru, id, 8));
        });
    }
    d->buildPaletteCommands();
    auto* cfg = d->m_ctx->config();
    const QStringList mru = cfg
        ? cfg->get(QStringLiteral("ui/palette/recentIds"), QStringList{}).toStringList()
        : QStringList{};
    d->m_palette->setRecentIds(mru);
    d->m_palette->popup(query);
}


// 插件命令归组:落在 main_menu/plugins 顶层的命令按 com.janus.<插件> 前缀
// 查表映射到分类子锚点(动作段不参与);不在表内的(如第三方插件)保持顶层
// 直接可见。插件也可直接声明 main_menu/plugins/<组> 锚点命中同一分类。
// 分类子菜单在 buildMenus 预建。
static QString groupedPluginAnchor(const QString& commandId) {
    static const QHash<QString, QString> kGroupByPlugin = {
        {QStringLiteral("auto-enhance"), QStringLiteral("adjust")},
        {QStringLiteral("ai-matting"),   QStringLiteral("adjust")},
        {QStringLiteral("ai-upscale"),   QStringLiteral("adjust")},
        {QStringLiteral("ai-inpaint"),   QStringLiteral("adjust")},
        {QStringLiteral("ai-models"),    QStringLiteral("tools")},   // B7-T1
        {QStringLiteral("lens-correction"), QStringLiteral("adjust")},   // B7-T6
        {QStringLiteral("color-adjust"), QStringLiteral("adjust")},
        {QStringLiteral("filters"),      QStringLiteral("adjust")},
        {QStringLiteral("redeye"),       QStringLiteral("adjust")},
        {QStringLiteral("annotation"),   QStringLiteral("decorate")},
        {QStringLiteral("watermark"),    QStringLiteral("decorate")},
        {QStringLiteral("mosaic"),       QStringLiteral("decorate")},
        {QStringLiteral("frame"),        QStringLiteral("decorate")},
        {QStringLiteral("geometry"),     QStringLiteral("transform")},
        {QStringLiteral("resize"),       QStringLiteral("transform")},
        {QStringLiteral("convert"),      QStringLiteral("transform")},
        {QStringLiteral("magnifier"),    QStringLiteral("tools")},
        {QStringLiteral("keybindings"),  QStringLiteral("tools")},
        {QStringLiteral("batch"),        QStringLiteral("tools")},
        {QStringLiteral("screenshot"),   QStringLiteral("tools")},
        {QStringLiteral("ocr"),          QStringLiteral("tools")},
        {QStringLiteral("qrcode"),       QStringLiteral("tools")},
        {QStringLiteral("image-to-pdf"), QStringLiteral("tools")},
        {QStringLiteral("long-image-split"), QStringLiteral("tools")},   // F09/P26
        {QStringLiteral("collage"),          QStringLiteral("tools")},   // F10/P27
        {QStringLiteral("palette"),          QStringLiteral("tools")},   // B2-04:插件菜单顶层只留四组
    };
    const QStringList parts = commandId.split(QLatin1Char('.'));
    if (parts.size() < 3 || parts.at(0) != QLatin1String("com")
        || parts.at(1) != QLatin1String("janus"))
        return QStringLiteral("main_menu/plugins");
    const QString group = kGroupByPlugin.value(parts.at(2));
    if (group.isEmpty()) return QStringLiteral("main_menu/plugins");
    return QStringLiteral("main_menu/plugins/") + group;
}


void MainWindow::Impl::flushPendingCommands() {
    std::vector<PendingCommandEvent> batch;
    {
        const std::lock_guard<std::mutex> lock(m_pendingCommandsMutex);
        m_commandFlushQueued = false;
        batch.swap(m_pendingCommands);
    }
    if (batch.empty()) return;

    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    bool modeToolsDirty = false;
    bool quickEditDirty = false;
    QPointer<MainWindow> self(q);

    QHash<QString, QAction*> removedInBatch;
    for (const auto& ev : batch) {
        if (!ev.registerCmd) {
            if (QAction* act = m_commandActions.take(ev.id))
                removedInBatch.insert(ev.id, act);
            modeToolsDirty = true;
            quickEditDirty = true;
            continue;
        }
        if (ev.anchor.startsWith(QLatin1String("internal"))) {
            if (QAction* act = m_commandActions.take(ev.id))
                removedInBatch.insert(ev.id, act);
            continue;
        }
        QMenu* menu = ensureMenuForAnchor(ev.anchor);
        const QString effective = cfg
            ? cfg->get(QStringLiteral("keybindings/overrides/") + ev.id, ev.shortcut).toString()
            : ev.shortcut;
        const QKeySequence seq = effective.isEmpty() ? QKeySequence() : QKeySequence::fromString(effective);
        QAction* reuse = removedInBatch.take(ev.id);
        if (!reuse) reuse = m_commandActions.take(ev.id);
        if (reuse && qobject_cast<QMenu*>(reuse->parent()) == menu) {
            if (reuse->text() != ev.title) reuse->setText(ev.title);
            if (reuse->shortcut() != seq) reuse->setShortcut(seq);
            m_commandActions.insert(ev.id, reuse);
            modeToolsDirty = true;
            if (m_quickEditActions.contains(ev.id)) quickEditDirty = true;
            continue;
        }
        if (reuse) {
            if (auto* oldMenu = qobject_cast<QMenu*>(reuse->parent()))
                oldMenu->removeAction(reuse);
            q->removeAction(reuse);
            reuse->deleteLater();
        }
        auto* act = new QAction(ev.title, menu);
        if (QAction* slot = m_anchorSlots.value(menu))
            menu->insertAction(slot, act);
        else
            menu->addAction(act);
        if (!seq.isEmpty())
            act->setShortcut(seq);
        q->addAction(act);
        m_commandActions.insert(ev.id, act);
        modeToolsDirty = true;
        if (m_quickEditActions.contains(ev.id)) {
            QObject::connect(act, &QAction::changed, q,
                             [self] { if (self) self->d->refreshQuickEditActions(); });
            quickEditDirty = true;
        }
        const QString id = ev.id;
        QObject::connect(act, &QAction::triggered, q,
                         [self, id]() { if (self) self->onPluginCommand(id); });
    }
    for (auto it = removedInBatch.cbegin(); it != removedInBatch.cend(); ++it) {
        QAction* act = it.value();
        if (auto* menu = qobject_cast<QMenu*>(act->parent()))
            menu->removeAction(act);
        q->removeAction(act);
        act->deleteLater();
    }

    if (modeToolsDirty) refreshModeTools();
    if (quickEditDirty) refreshQuickEditActions();
}


void MainWindow::Impl::wireCommandRegistry() {
    auto* reg = m_ctx ? m_ctx->commands() : nullptr;
    if (!reg) return;
    QPointer<MainWindow> self(q);
    const auto enqueue = [self](PendingCommandEvent ev) {
        if (!self) return;
        bool shouldSchedule = false;
        {
            const std::lock_guard<std::mutex> lock(self->d->m_pendingCommandsMutex);
            self->d->m_pendingCommands.push_back(std::move(ev));
            if (!self->d->m_commandFlushQueued) {
                self->d->m_commandFlushQueued = true;
                shouldSchedule = true;
            }
        }
        if (shouldSchedule) {
            QMetaObject::invokeMethod(
                self.data(),
                [self]() { if (self) self->d->flushPendingCommands(); },
                Qt::QueuedConnection);
        }
    };
    reg->onCommandRegistered([enqueue](const janus::plugin::Command& cmd) {
        PendingCommandEvent ev;
        ev.registerCmd = true;
        ev.id = cmd.id;
        ev.title = cmd.title.isEmpty() ? cmd.id : cmd.title;
        ev.anchor = cmd.anchor.isEmpty() ? QStringLiteral("main_menu/plugins") : cmd.anchor;
        if (ev.anchor == QLatin1String("main_menu/plugins"))
            ev.anchor = groupedPluginAnchor(cmd.id);   // 归组收纳,降低顶层密度
        ev.shortcut = cmd.shortcut;
        enqueue(std::move(ev));
    });
    reg->onCommandUnregistered([enqueue](const QString& id) {
        PendingCommandEvent ev;
        ev.registerCmd = false;
        ev.id = id;
        enqueue(std::move(ev));
    });
}


void MainWindow::onPluginCommand(QString commandId) {
    if (isResident()
        && commandId != QLatin1String("com.janus.screenshot.capture-region-instant")) {
        leaveResidencyAndShow();
    }
    if (d->m_ctx && d->m_ctx->commands()) d->m_ctx->commands()->trigger(commandId);
}


QString MainWindow::commandShortcutText(const QString& commandId) const {
    const QAction* action = d->m_commandActions.value(commandId);
    return action ? action->shortcut().toString(QKeySequence::NativeText) : QString();
}

}  // namespace janus::ui
