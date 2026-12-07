#include <QCoreApplication>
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
#include <QAbstractButton>
#include <QEvent>
#include <algorithm>
#include <functional>   // std::function（qbar 动作回调）
#include <utility>      // std::exchange（T9.2 pending 动作排水）

#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"
//
//
//
//
//
//
//
//
//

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
#include <QScrollArea>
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

namespace mw_detail {
QList<QRect> availableScreenGeometries() {
    QList<QRect> geometries;
    const QScreen* primary = QGuiApplication::primaryScreen();
    if (primary) geometries.push_back(primary->availableGeometry());
    for (const QScreen* screen : QGuiApplication::screens()) {
        if (!screen || screen == primary) continue;
        geometries.push_back(screen->availableGeometry());
    }
    return geometries;
}
}  // namespace mw_detail

// Ensure shell services are populated even when MainWindow is constructed directly in tests.
MainWindow::MainWindow(janus::core::ICoreContext* ctx,
                       janus::plugin::IPluginManager* pluginManager,
                       QWidget* parent)
    : QMainWindow(parent), d(std::make_unique<Impl>(this, ctx, pluginManager)) {
    UiShellRegistry::initializeDefaults();
    setWindowTitle(QStringLiteral("JanusPic[*]"));
    // 初始尺寸夹到当前屏可用区:4K 下作参考尺寸,小屏(如 1366×768 笔记本,
    // 工作区约 1366×728)下不超出而使标题栏/窗控出屏。
    {
        const QScreen* scr = screen();
        const QSize avail = scr ? scr->availableGeometry().size() : QSize(1200, 800);
        resize(qMin(1200, avail.width()), qMin(800, avail.height()));
    }
    setAcceptDrops(true);
    d->m_editorSession = std::make_unique<janus::core::EditorSession>();
    d->m_tabModel = std::make_unique<ViewerTabModel>();

    const bool gpuCanvas = d->m_ctx && d->m_ctx->config()
        && d->m_ctx->config()->get(QStringLiteral("perf/gpuCanvas"), false).toBool();
    if (gpuCanvas && ImageView::rhiCanvasSupported()) {
        d->m_view = new ImageView(this);
        d->m_view->setRhiCanvasEnabled(true);
    } else {
        const bool glCanvas = gpuCanvas && !GpuProbe::usesDirect3D11Platform()
            && !GpuProbe::isSoftwareBackendOverride() && GpuProbe::supported();
        d->m_view = new ImageView(this, glCanvas ? new QOpenGLWidget : nullptr);
        if (glCanvas)
            d->m_view->setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    }
    connect(d->m_view, &ImageView::animationFrameChanged, this, [this](const QImage& frame) {
        auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
        if (doc) d->m_editorSession->animationFrame(frame, doc->stateRevision());
    });
    d->m_view->setObjectName(QStringLiteral("imageCanvas"));   // F35:E2E 反射定位
    if (d->m_ctx && d->m_ctx->services()) {                // 画布舞台底色随主题
        if (auto* ts = d->m_ctx->services()->get<janus::plugin::IThemeService>())
            d->m_view->setThemeService(ts);
    }
    setCentralWidget(d->m_view);   // 中央始终是 ImageView（测试/插件据此 qobject_cast）
    setStatusBar(d->m_statusBar = new JanusStatusBar(this));   // 定制状态栏（对齐设计稿）
    d->setupFramelessWindow();     // 无边框 + DWM 阴影(标题栏由 nativeEvent 抹除,自绘窗口控制接管)
    d->buildFindBar();             // P04 文件名搜索栏：顶部可隐藏工具条，默认隐藏
    connect(d->m_view, &ImageView::zoomChanged, this, &MainWindow::onZoomChanged);
    // F18 HUD 片2:播放体装/卸 → HUD 动画行重算;并重挂 playStateChanged
    // (live 点随播放/暂停)。适配器随播放体销毁,连接经收敛点重建,
    // 不缓存跨换图。
    connect(d->m_view, &ImageView::animationChanged, this, [this]() {
        disconnect(d->m_animHudConn);
        disconnect(d->m_animHudFpsConn);
        if (auto* ctrl = d->m_view->animPlayback()) {
            d->m_animHudConn = connect(
                ctrl, &AnimPlaybackController::playStateChanged, this,
                [this]() { d->updateHud(); });
            // 联审修正:变帧率动画的 HUD 帧率要随帧——但逐帧重建富文本太
            // 贵,仅当前帧名义延时变化才刷。
            d->m_animHudFpsConn = connect(
                ctrl, &AnimPlaybackController::frameIndexChanged, this,
                [this]() {
                    AnimPlaybackController* c =
                        d->m_view ? d->m_view->animPlayback() : nullptr;
                    if (!c) return;
                    const int delayMs = c->currentDelayMs();
                    if (delayMs != d->m_lastHudDelayMs) {
                        d->m_lastHudDelayMs = delayMs;
                        d->updateHud();
                    }
                });
        }
        d->m_lastHudDelayMs = -1;
        d->updateHud();
    });

    // P05 取色画布浮层(.pick-readout):色板 + X,Y/RGB/HEX/HSL 四行,
    // 跟随光标(右下偏移,越界翻转),仅取色悬停时可见。
    d->m_pickReadout = new QLabel(d->m_view->viewport());
    d->m_pickReadout->setObjectName(QStringLiteral("pickReadout"));
    d->m_pickReadout->setTextFormat(Qt::RichText);
    // B3-04:画布浮层深底卡片(rgba(18,20,23,.88)、10 圆角、10 内距)。
    d->m_pickReadout->setStyleSheet(QStringLiteral(
        "QLabel#pickReadout { color:#F2F2F4; background:rgba(18,20,23,224); padding:10px;"
        " border-radius:10px; }"));
    d->m_pickReadout->hide();

    // P05 颜色拾取器信号
    connect(d->m_view, &ImageView::colorHovered, this,
            [this](const QColor& c, const QPoint& p, const QPoint& viewPos) {
        // 悬停去重:同像素同色跳过(高频 mouseMove 下避免 RichText 重排)。
        static QPoint lastPos(-1, -1);
        static QRgb lastRgb = 0;
        if (p == lastPos && c.rgba() == lastRgb) return;
        lastPos = p;
        lastRgb = c.rgba();
        if (d->m_statusBar) d->m_statusBar->setReadout(p, c);   // 右侧常驻读出（色板+颜色）
        d->m_pickColor = c;
        d->m_pickPixel = p;
        d->m_pickViewPos = viewPos;
        d->showPickCard(false);
        // 消息区保留文件信息行(B3-10):颜色读数只在右侧取色段与取色卡片上。
    });
    connect(d->m_view, &ImageView::colorPicked, this, [this](const QColor& c, const QPoint& p) {
        const QString hex = QStringLiteral("#%1").arg(c.rgba() & 0xFFFFFF, 6, 16, QLatin1Char('0')).toUpper();
        // B3-04:16 位图按住 Shift 单击复制 16 位原值,否则复制 HEX。
        const bool raw16 = (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier)
            && janus::core::isDeepColor(d->m_view->currentSourceImage());
        d->m_pickCopied = raw16
            ? QStringLiteral("%1 %2 %3").arg(c.rgba64().red()).arg(c.rgba64().green()).arg(c.rgba64().blue())
            : hex;
        QGuiApplication::clipboard()->setText(d->m_pickCopied);
        d->notify(qtTrId("已复制到剪贴板：%1").arg(d->m_pickCopied));
        // B3-04:卡片留着,底行换成「✓ 已复制 #HEX」(下次移动鼠标恢复读数)。
        d->m_pickColor = c;
        d->m_pickPixel = p;
        d->showPickCard(true);
    });

    // P06 HUD：半透明文字悬浮层，位于图像左上角
    d->m_hudLabel = new QLabel(d->m_view->viewport());
    d->m_hudLabel->setObjectName(QStringLiteral("hudLabel"));
    d->m_hudLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    d->m_hudLabel->setWordWrap(false);
    d->m_hudLabel->setTextFormat(Qt::RichText);   // P06 键值行
    // B3-01:画布浮层深底(overlay.canvas,不随主题)、10 圆角、12/14 内距,离左上 16。
    d->m_hudLabel->setStyleSheet(QStringLiteral(
        "QLabel#hudLabel { color:#F2F2F4; background:rgba(18,20,23,204);"
        " padding:12px 14px; border-radius:10px; }"));
    d->m_hudLabel->move(16, 16);
    d->m_hudLabel->hide();
    d->m_hudLabel->raise();

    // 状态栏「相机 · 日期」常驻组(设计主界面稿,exifSummary 同源)。
    if (d->m_statusBar) d->m_statusBar->setCameraInfo(QString());

    // 全屏悬浮控制条(对齐设计稿 .fs-bar):挂画布视口,仅全屏时显示。
    d->m_fsBar = new FullScreenBar(d->m_view->viewport());
    d->m_fsBar->hide();
    connect(d->m_fsBar, &FullScreenBar::prevRequested,   this, &MainWindow::onNavPrev);
    connect(d->m_fsBar, &FullScreenBar::nextRequested,   this, &MainWindow::onNavNext);
    connect(d->m_fsBar, &FullScreenBar::fitRequested,    this,
            [this] { if (d->m_view) d->m_view->fitToWindow(); });
    connect(d->m_fsBar, &FullScreenBar::actualRequested, this,
            [this] { if (d->m_view) d->m_view->actualSize(); });
    connect(d->m_fsBar, &FullScreenBar::rotateRequested, this,
            [this] { if (d->m_view) d->m_view->rotateRight(); });
    connect(d->m_fsBar, &FullScreenBar::infoRequested,   this,
            [this] { d->openInfoManager(0); });
    connect(d->m_fsBar, &FullScreenBar::exitRequested,   this, &MainWindow::onActionFullScreen);
    // 自动收起 / 唤回时,手势结果浮层的底部让位跟着变。
    connect(d->m_fsBar, &FullScreenBar::shownChanged, this, [this] { d->updateGestureOverlayInset(); });
    d->retintFullScreenBar();

    // B2-10:模式切换后画布底部「已切换到…  撤销」;撤销静默切回,不再提示。
    d->m_modeToast = new CanvasToast(d->m_view->viewport());
    connect(d->m_modeToast, &CanvasToast::actionTriggered, this, [this] {
        if (!d->m_customModeBeforeSwitch.isEmpty())
            d->setCustomUsageMode(d->m_customModeBeforeSwitch);
        else
            d->setUsageMode(d->m_modeBeforeSwitch);
    });
    // 后台任务在跑时一并弹出的任务卡;「查看任务」= 再触发任务自己的命令(把它的窗口提到前面)。
    d->m_taskCard = new TaskCard(d->m_view->viewport());
    connect(d->m_taskCard, &TaskCard::viewRequested, this, [this] {
        const QString id = d->m_backgroundTask.value(QStringLiteral("commandId")).toString();
        if (auto* commands = d->m_ctx ? d->m_ctx->commands() : nullptr; commands && !id.isEmpty())
            commands->trigger(id);
    });
    // B4-08 截图反馈。objectName 保持 canvasToast(样式表按 #canvasToast 上色,改名会掉样式);
    // 建在模式提示之后,按名字找 canvasToast 的地方仍先拿到模式提示。
    // B7-T4:重开时「上次的 N 步编辑仍可调整」;超大图的「恢复」在这里接。
    d->m_editRecordToast = new CanvasToast(d->m_view->viewport());
    d->m_editRecordToast->setTopAnchored(true);
    connect(d->m_editRecordToast, &CanvasToast::actionTriggered, this, [this] {
        if (!d->m_editToastRestores) {
            d->showEditHistoryPanel(true);
            return;
        }
        auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
        if (!doc || !d->m_editHistory) return;
        const auto full = ensureFullCurrentImage();
        if (!full.fullAvailable) return;
        janus::core::EditRecordStore store(d->m_editHistory->renderContext().storeRoot);
        if (const auto record = store.find(doc->currentPath(), doc->currentPage())) d->restoreEditRecord(*record, true);
    });
    d->m_captureToast = new CanvasToast(d->m_view->viewport());
    d->m_captureToast->setProperty("captureToast", true);
    connect(d->m_captureToast, &CanvasToast::actionTriggered, this, [this] {
        // 打开截图:走正常的切换流程(有未保存编辑会再问一次)。
        if (QFileInfo(d->m_keptCapturePath).isFile()) d->openPath(d->m_keptCapturePath);
    });
    connect(d->m_captureToast, &CanvasToast::secondaryTriggered, this, [this] {
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(d->m_keptCapturePath));
        d->notify(qtTrId("已复制路径"));
    });
    // B6-09 一键命令反馈:画布顶部居中;「撤销」走编辑历史,「重新框选」重跑命令。
    d->m_editToast = new CanvasToast(d->m_view->viewport());
    d->m_editToast->setProperty("editToast", true);
    d->m_editToast->setTopAnchored(true);
    connect(d->m_editToast, &CanvasToast::actionTriggered, this, [this] {
        if (!d->m_editToastCommand.isEmpty()) {
            if (QAction* command = d->m_commandActions.value(d->m_editToastCommand)) command->trigger();
        } else if (d->m_undoAct && d->m_undoAct->isEnabled()) {
            d->m_undoAct->trigger();
        }
    });
    // B3-12:编辑中的源文件被移走时,画布顶部常驻提示,直到另存 / 放弃 / 换图。
    d->m_sourceBanner = new CanvasBanner(d->m_view->viewport());
    connect(d->m_sourceBanner, &CanvasBanner::secondaryTriggered, this, &MainWindow::onCopyImage);
    connect(d->m_sourceBanner, &CanvasBanner::primaryTriggered, this, &MainWindow::onSafeSaveAs);
    // B3-07:多页文档的画布页码胶囊;两个箭头走与 Ctrl+PgUp / PgDn 相同的动作。
    d->m_pagePill = new PagePill(d->m_view->viewport());
    connect(d->m_pagePill, &PagePill::prevRequested, this,
            [this] { if (d->m_prevPageAct && d->m_prevPageAct->isEnabled()) d->m_prevPageAct->trigger(); });
    connect(d->m_pagePill, &PagePill::nextRequested, this,
            [this] { if (d->m_nextPageAct && d->m_nextPageAct->isEnabled()) d->m_nextPageAct->trigger(); });
    // B8-04:压缩包停在封面时的书册信息卡。
    d->m_bookInfo = new BookInfoCard(d->m_view->viewport());
    connect(d->m_bookInfo, &BookInfoCard::readRequested, this, [this] { onDualPage(); });
    connect(d->m_bookInfo, &BookInfoCard::continueRequested, this, [this](int page) {
        d->m_dualPageStart = page;
        onDualPage();
    });
    // B8-05:单张长图的缩放胶囊(画布顶部居中;左上角留给信息浮层 / 画中画)与键位提示。
    {
        auto* modes = new QFrame(d->m_view->viewport());
        modes->setObjectName(QStringLiteral("longImageModes"));
        modes->setAccessibleName(qtTrId("缩放"));
        auto* row = new QHBoxLayout(modes);
        row->setContentsMargins(2, 2, 2, 2);
        row->setSpacing(2);
        const auto modeButton = [&](const QString& name, const QString& text, auto apply) {
            auto* b = new QPushButton(text, modes);
            b->setObjectName(name);
            b->setCheckable(true);
            b->setFocusPolicy(Qt::NoFocus);
            b->setCursor(Qt::PointingHandCursor);
            connect(b, &QPushButton::clicked, this, [this, apply] {
                if (d->m_view) apply();
                d->refreshLongImageUi();
            });
            row->addWidget(b);
            return b;
        };
        d->m_longFitWidth = modeButton(QStringLiteral("longFitWidth"), qtTrId("适应宽度"),
                                    [this] { d->m_view->fitToWidth(); });
        d->m_longFitWindow = modeButton(QStringLiteral("longFitWindow"), qtTrId("适应窗口"), [this] {
            d->m_view->fitToWindow();
            const QSize size = d->m_view->imageSize();
            d->showLongImageHint(qtTrId("整张 %1 px 高").arg(size.height()) + QStringLiteral(" · <b>%1</b> %2")
                                  .arg(qtTrId("双击"), qtTrId("回到适应宽度")));
        });
        d->m_longActual = modeButton(QStringLiteral("longActual"), qtTrId("实际大小"), [this] { d->m_view->actualSize(); });
        modes->hide();
        d->m_longModes = modes;
        d->m_longHint = new QLabel(d->m_view->viewport());
        d->m_longHint->setObjectName(QStringLiteral("longImageHint"));
        d->m_longHint->setTextFormat(Qt::RichText);
        d->m_longHint->setAttribute(Qt::WA_TransparentForMouseEvents);
        d->m_longHint->hide();
        d->m_longHintTimer = new QTimer(this);
        d->m_longHintTimer->setSingleShot(true);
        d->m_longHintTimer->setInterval(4000);
        connect(d->m_longHintTimer, &QTimer::timeout, d->m_longHint, &QWidget::hide);
        connect(d->m_view, &ImageView::viewMoved, this, [this] { d->refreshLongImageUi(); });
    }
    // B3-T2/R30: 专业格式浮条(PSD/PSB 合成预览限制标识; EXR 通道选择 + EV 曝光调节)。
    {
        auto* bar = new QFrame(d->m_view->viewport());
        bar->setObjectName(QStringLiteral("proFormatBar"));
        bar->setAccessibleName(qtTrId("专业格式预览"));
        auto* row = new QHBoxLayout(bar);
        row->setContentsMargins(12, 4, 12, 4);
        row->setSpacing(8);
        d->m_proFormatLabel = new QLabel(bar);
        d->m_proFormatLabel->setObjectName(QStringLiteral("proFormatLabel"));
        row->addWidget(d->m_proFormatLabel);

        d->m_proChannelCombo = new QComboBox(bar);
        d->m_proChannelCombo->setObjectName(QStringLiteral("proFormatChannelCombo"));
        d->m_proChannelCombo->setAccessibleName(qtTrId("EXR 通道"));
        d->m_proChannelCombo->addItem(QStringLiteral("RGB"), int(core::PreviewChannel::Rgb));
        d->m_proChannelCombo->addItem(QStringLiteral("R"), int(core::PreviewChannel::Red));
        d->m_proChannelCombo->addItem(QStringLiteral("G"), int(core::PreviewChannel::Green));
        d->m_proChannelCombo->addItem(QStringLiteral("B"), int(core::PreviewChannel::Blue));
        d->m_proChannelCombo->addItem(QStringLiteral("A"), int(core::PreviewChannel::Alpha));
        d->m_proChannelCombo->addItem(qtTrId("亮度"), int(core::PreviewChannel::Luminance));
        row->addWidget(d->m_proChannelCombo);

        d->m_proExposureSlider = new QSlider(Qt::Horizontal, bar);
        d->m_proExposureSlider->setObjectName(QStringLiteral("proFormatExposureSlider"));
        d->m_proExposureSlider->setAccessibleName(qtTrId("EXR 曝光"));
        d->m_proExposureSlider->setRange(-60, 60);
        d->m_proExposureSlider->setValue(0);
        d->m_proExposureSlider->setFixedWidth(120);
        row->addWidget(d->m_proExposureSlider);

        d->m_proExposureLabel = new QLabel(QStringLiteral("0.0 EV"), bar);
        d->m_proExposureLabel->setObjectName(QStringLiteral("proFormatExposureLabel"));
        row->addWidget(d->m_proExposureLabel);

        auto* resetBtn = new QPushButton(qtTrId("重置"), bar);
        resetBtn->setObjectName(QStringLiteral("proFormatResetButton"));
        resetBtn->setAccessibleName(qtTrId("重置 EXR 通道与曝光"));
        resetBtn->setFocusPolicy(Qt::NoFocus);
        resetBtn->setCursor(Qt::PointingHandCursor);
        row->addWidget(resetBtn);
        d->m_proResetBtn = resetBtn;

        connect(d->m_proChannelCombo, &QComboBox::currentIndexChanged, this,
                [this](int) { d->applyExrPreviewControls(); });
        connect(d->m_proExposureSlider, &QSlider::valueChanged, this,
                [this](int) { d->applyExrPreviewControls(); });
        connect(resetBtn, &QPushButton::clicked, this, [this] {
            if (d->m_proChannelCombo) { QSignalBlocker b(d->m_proChannelCombo); d->m_proChannelCombo->setCurrentIndex(0); }
            if (d->m_proExposureSlider) { QSignalBlocker b(d->m_proExposureSlider); d->m_proExposureSlider->setValue(0); }
            d->applyExrPreviewControls();
        });
        bar->hide();
        d->m_proFormatBar = bar;
    }
    d->retintCanvasToast();

    // 窗口悬浮工具栏(设计稿 .float-tools):竖向可拖拽,默认贴画布左缘。
    // 与全屏 fs-bar 互斥;有图且非全屏才显示(refreshFloatToolbar 集中判定)。
    d->m_floatBar = new FloatToolbar(d->m_view->viewport());
    d->m_floatBar->hide();
    connect(d->m_floatBar, &FloatToolbar::fitRequested,    this,
            [this] { if (d->m_view) d->m_view->fitToWindow(); });
    connect(d->m_floatBar, &FloatToolbar::actualRequested, this,
            [this] { if (d->m_view) d->m_view->actualSize(); });
    connect(d->m_floatBar, &FloatToolbar::zoomInRequested,  this,
            [this] { if (d->m_view) d->m_view->zoomIn(); });
    connect(d->m_floatBar, &FloatToolbar::zoomOutRequested, this,
            [this] { if (d->m_view) d->m_view->zoomOut(); });
    connect(d->m_floatBar, &FloatToolbar::rotateLeftRequested,  this,
            [this] { if (d->m_view) d->m_view->rotateLeft(); });
    connect(d->m_floatBar, &FloatToolbar::rotateRightRequested, this,
            [this] { if (d->m_view) d->m_view->rotateRight(); });
    connect(d->m_floatBar, &FloatToolbar::infoRequested,   this,
            [this] { d->openInfoManager(0); });
    connect(d->m_floatBar, &FloatToolbar::fullscreenRequested, this,
            &MainWindow::onActionFullScreen);
    // 位置记忆:相对画布比例持久化;-1 表示默认位(左缘垂直居中)。
    if (auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr) {
        const double rx = cfg->get(QStringLiteral("ui/floatToolbar/relX"), -1.0).toDouble();
        const double ry = cfg->get(QStringLiteral("ui/floatToolbar/relY"), -1.0).toDouble();
        if (rx >= 0 && ry >= 0) d->m_floatBar->setRelativePos(QPointF(rx, ry));
    }
    connect(d->m_floatBar, &FloatToolbar::placementChanged, this, [this] {
        auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
        if (!cfg || !d->m_floatBar) return;
        // 复位后 relativePos() 为 (-1,-1):哨兵语义与上方读入端的 -1=默认约定配对。
        const QPointF rel = d->m_floatBar->relativePos();
        cfg->set(QStringLiteral("ui/floatToolbar/relX"), rel.x());
        cfg->set(QStringLiteral("ui/floatToolbar/relY"), rel.y());
        d->refreshNavArrows();   // 工具栏拖动落点后,边缘箭头避让重评估
    });
    d->retintFloatToolbar();

    // 片F6b:前后对比悬浮控制条(挂画布视口;对比激活时贴下缘居中显示)。
    // 变更发信号→转调 ImageView setter;ImageView::compareChanged→refreshCompareBar 回写同步。
    d->m_compareBar = new CompareBar(d->m_view->viewport());
    d->m_compareBar->hide();
    connect(d->m_compareBar, &CompareBar::styleChanged, this, [this](int i) {
        if (d->m_view) d->m_view->setCompareStyle(i == 0 ? ImageView::CompareStyle::Split
                                                   : ImageView::CompareStyle::Fade);
    });
    connect(d->m_compareBar, &CompareBar::axisChanged, this, [this](int i) {
        if (d->m_view) d->m_view->setCompareAxis(i == 0 ? ImageView::CompareAxis::Vertical
                                                  : ImageView::CompareAxis::Horizontal);
    });
    connect(d->m_compareBar, &CompareBar::exitRequested, this, [this] {   // B3-05「退出对比 \」
        if (d->m_beforeAfterAct) d->m_beforeAfterAct->setChecked(false);
    });
    connect(d->m_compareBar, &CompareBar::fadeChanged, this, [this](int v) {
        if (d->m_view) d->m_view->setCompareFade(v);
    });
    connect(d->m_view, &ImageView::compareChanged, this, [this] { d->refreshCompareBar(); });
    d->retintCompareBar();

    // F18 片3:动图 playbar(设计 动图播放.dc #playbar)。三角接线仿
    // CompareBar:bar 发请求 → 此处转调统一控制器 → 控制器信号回来
    // syncFrom(适配器随播放体销毁,一律现取 animPlayback() 不缓存)。
    d->m_playbackBar = new PlaybackBar(d->m_view->viewport());
    d->retintFullScreenBar();   // B3-06:播放条随全屏条一起取浮层强调色
    const auto animCtrl = [this]() -> AnimPlaybackController* {
        return d->m_view ? d->m_view->animPlayback() : nullptr;
    };
    connect(d->m_playbackBar, &PlaybackBar::playToggleRequested, this,
            [animCtrl]() { if (auto* c = animCtrl()) c->togglePlay(); });
    connect(d->m_playbackBar, &PlaybackBar::seekRequested, this,
            [this, animCtrl](int f) {
        // 联审修正:scrub 拖拽逐像素发请求,同步 jumpToFrame 会在 GUI 线程
        // 连续解码——33ms 节流合并,窗口内只应用最新目标帧。
        d->m_pendingSeekFrame = f;
        d->m_pendingSeekCtrl = animCtrl();   // 终轮中2:尾巴绑发起时的控制器
        if (d->m_seekThrottle.isValid()
            && d->m_seekThrottle.elapsed() < 33) {
            if (!d->m_seekFlushQueued) {
                d->m_seekFlushQueued = true;
                QTimer::singleShot(33, this, [this, animCtrl]() {
                    d->m_seekFlushQueued = false;
                    d->m_seekThrottle.restart();
                    AnimPlaybackController* c = animCtrl();
                    // 33ms 内换图/换控制器 → 旧尾请求作废,不落错目标。
                    if (c && c == d->m_pendingSeekCtrl.data())
                        c->seek(d->m_pendingSeekFrame);
                });
            }
            return;
        }
        d->m_seekThrottle.restart();
        if (auto* c = animCtrl()) c->seek(f);
    });
    connect(d->m_playbackBar, &PlaybackBar::scrubPressed, this,
            [animCtrl]() { if (auto* c = animCtrl()) c->pause(); });
    connect(d->m_playbackBar, &PlaybackBar::stepRequested, this,
            [this, animCtrl](int dir) {
                d->m_pendingSeekCtrl = nullptr;   // 显式跳转作废节流尾巴
                if (auto* c = animCtrl())
                    dir > 0 ? c->stepForward() : c->stepBackward();
            });
    connect(d->m_playbackBar, &PlaybackBar::firstFrameRequested, this,
            [this, animCtrl]() {
                d->m_pendingSeekCtrl = nullptr;
                if (auto* c = animCtrl()) { c->pause(); c->seek(0); }
            });
    connect(d->m_playbackBar, &PlaybackBar::lastFrameRequested, this,
            [this, animCtrl]() {
                d->m_pendingSeekCtrl = nullptr;
                if (auto* c = animCtrl()) {
                    c->pause();
                    if (c->frameCount() > 0) c->seek(c->frameCount() - 1);
                }
            });
    connect(d->m_playbackBar, &PlaybackBar::speedPercentRequested, this,
            [animCtrl](int p) { if (auto* c = animCtrl()) c->setSpeedPercent(p); });
    connect(d->m_playbackBar, &PlaybackBar::loopToggleRequested, this,
            [this, animCtrl](bool on) {
                if (auto* c = animCtrl()) c->setLoopEnabled(on);
                d->updateHud();   // HUD 循环字段同步(setLoop 不发状态信号)
            });
    connect(d->m_playbackBar, &PlaybackBar::exportFrameRequested, this,
            [this]() { d->exportCurrentAnimFrame(); });
    connect(d->m_view, &ImageView::animationChanged, this,
            [this] { d->refreshPlaybackBar(); });
    // F18 片4:动图键位(设计 空格=播放暂停,,/.=逐帧)。仅动画在场启用;
    // Home/End 保留给首末图导航(既有肌肉记忆),首末帧走 playbar 键——
    // 与设计稿的偏差记录在案。
    d->m_animToggleAct = new QAction(qtTrId("动图播放/暂停"), this);
    d->m_animToggleAct->setObjectName(QStringLiteral("actAnimTogglePlay"));
    d->m_animToggleAct->setShortcut(QKeySequence(Qt::Key_Space));
    d->m_animToggleAct->setEnabled(false);
    connect(d->m_animToggleAct, &QAction::triggered, this,
            [animCtrl]() { if (auto* c = animCtrl()) c->togglePlay(); });
    addAction(d->m_animToggleAct);
    d->m_animStepBackAct = new QAction(qtTrId("动图上一帧"), this);
    d->m_animStepBackAct->setObjectName(QStringLiteral("actAnimStepBack"));
    d->m_animStepBackAct->setShortcut(QKeySequence(Qt::Key_Comma));
    d->m_animStepBackAct->setEnabled(false);
    connect(d->m_animStepBackAct, &QAction::triggered, this,
            [this, animCtrl]() {
                d->m_pendingSeekCtrl = nullptr;   // 复核加固低1:键位步进同 playbar
                if (auto* c = animCtrl()) c->stepBackward();   // 键,作废节流尾巴
            });
    addAction(d->m_animStepBackAct);
    d->m_animStepFwdAct = new QAction(qtTrId("动图下一帧"), this);
    d->m_animStepFwdAct->setObjectName(QStringLiteral("actAnimStepFwd"));
    d->m_animStepFwdAct->setShortcut(QKeySequence(Qt::Key_Period));
    d->m_animStepFwdAct->setEnabled(false);
    connect(d->m_animStepFwdAct, &QAction::triggered, this,
            [this, animCtrl]() {
                d->m_pendingSeekCtrl = nullptr;   // 复核加固低1:同上
                if (auto* c = animCtrl()) c->stepForward();
            });
    addAction(d->m_animStepFwdAct);

    // 显示区边缘导航箭头(用户需求):骑 viewport 左右缘垂直居中,点击与
    // 菜单「上一张/下一张」同链路切图;无图隐藏(画布让给状态页),全屏
    // 保留(fs-bar 贴底自动隐藏时两侧仍可单手切图)。glyph 品牌双色恒定,
    // 底盘随主题令牌换肤(retintNavArrows)。
    d->m_navPrev = new NavEdgeArrow(NavEdgeArrow::Direction::Prev, d->m_view->viewport());
    d->m_navNext = new NavEdgeArrow(NavEdgeArrow::Direction::Next, d->m_view->viewport());
    d->m_navPrev->hide();
    d->m_navNext->hide();
    connect(d->m_navPrev, &QAbstractButton::clicked, this, &MainWindow::onNavPrev);
    connect(d->m_navNext, &QAbstractButton::clicked, this, &MainWindow::onNavNext);
    d->retintNavArrows();

    // 看图态状态覆盖层（欢迎/加载/错误），覆盖画布视口。
    d->m_stateView = new StateView(d->m_ctx, d->m_view->viewport());
    d->m_stateView->setGeometry(d->m_view->viewport()->rect());
    d->m_stateView->raise(); d->m_stateView->installEventFilter(this);
    d->installCsdEdgeFilters();
    d->m_view->viewport()->installEventFilter(this);   // 视口 resize → 同步几何
    // R1/T3.1:未命中缓存不再立即清屏——旧帧保留 150ms,超时仍未 opened/error
    // 才显示加载指示(短解码无白屏闪烁)。成员单定时器 + stop/start 串行于 GUI
    // 线程,天然无「旧定时器晚触发盖新图」竞态(设计门二轮采纳的 token 语义)。
    d->m_loadingDelayTimer = new QTimer(this);
    d->m_loadingDelayTimer->setSingleShot(true);
    d->m_loadingDelayTimer->setInterval(150);
    connect(d->m_loadingDelayTimer, &QTimer::timeout,
            this, &MainWindow::applyDeferredLoadingVisuals);
    // R1/T2.5:放大回清晰防抖——滚轮连缩放只触发一次全尺寸重解。
    d->m_zoomSharpenTimer = new QTimer(this);
    d->m_zoomSharpenTimer->setSingleShot(true);
    d->m_zoomSharpenTimer->setInterval(400);
    connect(d->m_zoomSharpenTimer, &QTimer::timeout, this, [this]() {
        auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
        if (doc && doc->currentIsDownscaled() && d->m_view && !d->m_view->hasPyramid() && d->m_view->zoom() > 1.0)
            doc->requestFullResolution();
    });
    connect(d->m_stateView, &StateView::openRequested,       this, &MainWindow::onActionOpen);
    connect(d->m_stateView, &StateView::openFolderRequested, this, &MainWindow::onActionOpenFolder);
    connect(d->m_stateView, &StateView::recentActivated,     this, [this](const QString& p){ d->openPath(p); });
    connect(d->m_stateView, &StateView::openContainingFolderRequested, this,
            [this](const QString& p) {
                const QString dir = QFileInfo(p).absolutePath();
                if (QFileInfo(dir).isDir()) d->openPath(dir);
                else onActionOpenFolder();   // 文件夹也不在了:让用户自己挑
            });
    connect(d->m_stateView, &StateView::removeRecentRequested, this, [this](const QString& p) {
        if (d->m_recent) d->m_recent->remove(p);
        d->rebuildRecentMenu();
        d->m_stateView->showWelcome();
        d->setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));
    });
    connect(d->m_stateView, &StateView::dailyModeSelected, this, [this]() {
        d->setUsageMode(UsageMode::Daily);
        if (d->m_statusBar)
            d->notify(qtTrId("已选择日常看图模式"));
    });
    connect(d->m_stateView, &StateView::usageModeSkipped, this, [this]() {
        if (auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr) {
            cfg->set(QStringLiteral("ui/usageMode"), QStringLiteral("daily"));
            cfg->set(QStringLiteral("ui/usageModeOnboardingDone"), true);
        }
    });
    connect(d->m_stateView, &StateView::cancelRequested, this, [this]() {
        // 加载态取消：关文档回欢迎页（closed 事件自动切换）。
        d->closeCurrentDocumentGuarded();
    });
    // 压缩包错误页的「跳到下一个」:包里没有可翻的页,跳到同文件夹里的下一个文件。
    connect(d->m_stateView, &StateView::skipRequested, this, [this] {
        if (d->m_stateView->kind() == StateView::Kind::Archive && !d->m_lastOpenPath.isEmpty())
            d->openNextSiblingOf(d->m_lastOpenPath);
        else
            onNavNext();
    });
    connect(d->m_stateView, &StateView::revealRequested, this, &MainWindow::onRevealCurrentInExplorer);
    connect(d->m_stateView, &StateView::openWithRequested,
            this, &MainWindow::onOpenWithCurrent);
    connect(d->m_stateView, &StateView::retryRequested,      this, [this]() {
        if (!d->m_lastOpenPath.isEmpty()) d->openPath(d->m_lastOpenPath); else onActionOpen();
    });

    d->setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));

    if (d->m_ctx && d->m_ctx->config())
        d->m_recent = std::make_unique<janus::core::RecentFiles>(d->m_ctx->config(), 100);   // P09：保留最近 100 条
    if (d->m_stateView) d->m_stateView->setRecentFiles(d->m_recent ? d->m_recent->items() : QStringList{});

    // 底部缩略图条
    d->m_thumbModel = new ThumbnailModel(d->m_ctx ? d->m_ctx->imageSources() : nullptr, this);
    d->m_thumbView  = new QListView(this);
    d->m_thumbView->setModel(d->m_thumbModel);
    d->m_thumbView->setViewMode(QListView::IconMode);
    d->m_thumbView->setFlow(QListView::LeftToRight);
    d->m_thumbView->setWrapping(false);
    d->m_thumbView->setMovement(QListView::Static);
    d->m_thumbDelegate = createThumbnailDelegate(d->m_thumbView);
    d->m_thumbView->setItemDelegate(d->m_thumbDelegate);
    d->m_thumbView->viewport()->setAttribute(Qt::WA_Hover);   // 悬停格换描边(B3-09)
    d->retintThumbDelegate();
    d->m_thumbView->setFixedHeight(kThumbSizeDefault + 16);   // 初始；setThumbnailSize 会更新
    d->m_thumbView->setSelectionMode(QAbstractItemView::SingleSelection);
    d->m_thumbView->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    d->m_thumbView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(d->m_thumbView, &QListView::clicked, this, [this](const QModelIndex& idx) {
        if (idx.isValid()) d->openPath(d->m_thumbModel->pathAt(idx.row()));
    });
    // P03 完成：Ctrl+滚轮调节缩略图大小（步长 16px，范围同 setThumbnailSize）
    d->m_thumbView->setContextMenuPolicy(Qt::NoContextMenu);
    d->m_thumbView->installEventFilter(this);
    d->installCsdEdgeFilters();

    // P10: 图像区域右键上下文菜单
    d->m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(d->m_view, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) {
                auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
                const bool hasImage = doc && doc->isOpen() && !doc->currentImage().isNull();

                QMenu menu(this);
                menu.setObjectName(QStringLiteral("imageContextMenu"));
                d->refreshQuickEditActions();
                if (d->m_quickEditMenu) {
                    menu.addActions(d->m_quickEditMenu->actions());
                    menu.addSeparator();
                }
                // 设计稿 B2-09:固定编辑区段之后是当前模式的动作(至多 3 项,只列
                // 已注册的),分隔线隔开即可,不加区段标题(AGENTS.md 规则 6)。
                if (const auto modeActions = d->modeContextActions(); !modeActions.isEmpty()) {
                    menu.addActions(modeActions);
                    menu.addSeparator();
                }
                const auto addDailyAction = [&menu, this](const QString& key) {
                    QAction* action = d->m_dailyActions.value(key);
                    if (action) menu.addAction(action);
                    return action;
                };
                addDailyAction(QStringLiteral("fit"));
                addDailyAction(QStringLiteral("actual"));
                menu.addSeparator();
                addDailyAction(QStringLiteral("zoomIn"));
                addDailyAction(QStringLiteral("zoomOut"));
                menu.addSeparator();
                auto* saveAct = menu.addAction(qtTrId("安全另存为..."));
                saveAct->setEnabled(hasImage);
                if (d->m_quickSaveMenu) menu.addMenu(d->m_quickSaveMenu);   // P10 快速另存为
                if (d->m_shareAct) menu.addAction(d->m_shareAct);           // Snow:系统分享
                if (d->m_openWithAct) menu.addAction(d->m_openWithAct);
                if (d->m_revealInExplorerAct) menu.addAction(d->m_revealInExplorerAct);
                if (d->m_wallpaperMenu) menu.addMenu(d->m_wallpaperMenu);   // 片F4 设为壁纸
                //
                if (d->m_lockScreenAct) menu.addAction(d->m_lockScreenAct);
                //
                menu.addSeparator();
                auto* propAct = menu.addAction(qtTrId("属性..."));
                propAct->setEnabled(hasImage);

                // These actions are already connected to ImageView and share
                // the toolbar/menu enabled state; do not create context-only
                // copies that can drift from the daily viewing controls.
                connect(saveAct, &QAction::triggered, this,   &MainWindow::onSafeSaveAs);
                connect(propAct, &QAction::triggered, this,   &MainWindow::onImageProperties);

                menu.exec(d->m_view->mapToGlobal(pos));
            });

    d->m_thumbDock = new QDockWidget(qtTrId("缩略图栏"), this);
    d->m_thumbHost = new QWidget(this);
    auto* thumbLayout = new QVBoxLayout(d->m_thumbHost);
    thumbLayout->setContentsMargins(0, 0, 0, 0);
    thumbLayout->setSpacing(0);
    d->m_thumbControls = new QWidget(d->m_thumbHost);
    // S-MAIN 坞控制条形态(新稿 app.css .dock-controls):行底 hairline 分线
    // (QSS janusDockControls 段;plain QWidget 画边框须 StyledBackground),
    // 内边距按字高派生(设计 7px/16px @13)。
    d->m_thumbControls->setProperty("janusDockControls", true);
    d->m_thumbControls->setAttribute(Qt::WA_StyledBackground, true);
    // 控制条高度固定为自身所需:缩略图调小时坞跟着变矮,多出来的高度不能
    // 被这一栏吃掉(原先首选策略会把它撑高)。
    d->m_thumbControls->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    d->m_thumbControlsLayout = new QHBoxLayout(d->m_thumbControls);
    d->updateDockControlsMetrics();   // 复核修正(低2):边距字高派生,FontChange 重算
    d->m_thumbControlsLayout->setSpacing(8);
    // 领字「缩略图栏」(设计 .dock-controls .label:text-xs faint)。
    auto* dockLabel = new QLabel(qtTrId("缩略图栏"), d->m_thumbControls);
    dockLabel->setObjectName(QStringLiteral("dockControlsLabel"));
    dockLabel->setProperty("janusRole", QStringLiteral("dockLabel"));
    d->m_thumbControlsLayout->addWidget(dockLabel);
    d->m_thumbControlsLayout->addStretch(1);   // 插件排序控件插在 stretch 左侧
    // 右侧常驻:尺寸步进器(B3-09 不再放「缩略图大小」小字,名字留在读屏上)。
    d->m_thumbSizeSel = new ThumbSizeSelector(kThumbSizeMin, kThumbSizeMax, 16, d->m_thumbControls);
    d->m_thumbSizeSel->setAccessibleName(qtTrId("缩略图大小"));
    d->m_thumbControlsLayout->addWidget(d->m_thumbSizeSel);
    connect(d->m_thumbSizeSel, &ThumbSizeSelector::sizeChanged, this,
            [this](int px) { d->setThumbnailSize(px); });
    // 尾端「文件浏览」入口(设计 .dock-controls 右缘 minisel):与 文件▸浏览…
    // 同链发 browseRequested,由 main 唤起/前置 FileBrowserWindow。
    d->m_dockBrowseBtn = new QToolButton(d->m_thumbControls);
    d->m_dockBrowseBtn->setObjectName(QStringLiteral("dockBrowseBtn"));
    d->m_dockBrowseBtn->setProperty("janusMiniSel", true);
    d->m_dockBrowseBtn->setText(qtTrId("文件浏览"));
    d->m_dockBrowseBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    d->m_dockBrowseBtn->setCursor(Qt::PointingHandCursor);
    d->m_dockBrowseBtn->setFocusPolicy(Qt::NoFocus);
    connect(d->m_dockBrowseBtn, &QToolButton::clicked,
            this, &MainWindow::browseRequested);
    d->m_thumbControlsLayout->addWidget(d->m_dockBrowseBtn);
    d->m_thumbControls->setVisible(true);      // 含常驻尺寸选择器,始终可见
    thumbLayout->addWidget(d->m_thumbControls);
    thumbLayout->addWidget(d->m_thumbView);

    d->m_thumbDock->setObjectName(QStringLiteral("thumbnailDock"));
    d->m_thumbDock->setTitleBarWidget(new QWidget(d->m_thumbDock));   // 去标题栏，更紧凑（开关走 Ctrl+T/菜单）
    d->m_thumbDock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);
    d->m_thumbDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    d->m_thumbDock->setWidget(d->m_thumbHost);
    // S-SETTINGS 片2:初始停靠边缘按 ui/thumbStripArea(设置页「缩略图栏
    // 位置」);随后 restoreWindowSession 的 restoreState 可按上次拖拽结果
    // 复位,拖拽/恢复引发的 dockLocationChanged 会把 config 同步回真值,
    // 两个入口(设置段/拖坞)共享单一真源。
    const bool thumbTop = (d->m_ctx && d->m_ctx->config())
        && d->m_ctx->config()->get(QStringLiteral("ui/thumbStripArea"),
                                QStringLiteral("bottom")).toString()
               == QLatin1String("top");
    addDockWidget(thumbTop ? Qt::TopDockWidgetArea : Qt::BottomDockWidgetArea,
                  d->m_thumbDock);
    connect(d->m_thumbDock, &QDockWidget::dockLocationChanged, this,
            [this](Qt::DockWidgetArea a) {
        // 复核修正(中4):restoreState 恢复期不回写——windowState 可能陈旧
        // (异常退出未保存最新拖拽),config 是真源,只认用户动作。
        if (d->m_restoringLayout) return;
        if (!d->m_ctx || !d->m_ctx->config()) return;
        if (a != Qt::TopDockWidgetArea && a != Qt::BottomDockWidgetArea) return;
        d->m_ctx->config()->set(QStringLiteral("ui/thumbStripArea"),
                             a == Qt::TopDockWidgetArea
                                 ? QStringLiteral("top")
                                 : QStringLiteral("bottom"));
    });

    const bool thumbVisible = (d->m_ctx && d->m_ctx->config())
        ? d->m_ctx->config()->get(QStringLiteral("ui/thumbStripVisible"), true).toBool()
        : true;
    d->m_thumbDock->setVisible(thumbVisible);
    connect(d->m_thumbDock, &QDockWidget::visibilityChanged, this, [this](bool v) {
        // 仅持久化用户主动切换：关窗/隐藏主窗口时 Qt 会联动隐藏子 dock 并发
        // visibilityChanged(false)，此时主窗口已不可见，忽略以免把状态误存为隐藏。
        if (!isVisible()) return;
        if (d->m_ctx && d->m_ctx->config())
            d->m_ctx->config()->set(QStringLiteral("ui/thumbStripVisible"), v);
    });

    // 片2(app.html .dock-toggle):坞折叠手柄骑在坞上缘正中,点击与 Ctrl+T
    // 同链路(toggleViewAction),状态经上面的 visibilityChanged 持久化;坞收起
    // 后手柄贴 central 底缘留守,可再展开。
    d->m_dockHandle = new DockToggleHandle(this);
    connect(d->m_dockHandle, &QAbstractButton::clicked, this, [this] {
        d->m_peekShowTimer->stop();
        if (d->m_thumbPeek && d->m_thumbPeek->isVisible()) {   // 浮出时点手柄 = 钉住
            d->hideThumbPeek();
            if (d->m_thumbDock) d->m_thumbDock->show();
            return;
        }
        if (d->m_thumbDock) d->m_thumbDock->toggleViewAction()->trigger();
    });
    // 收起后悬停手柄浮出:稍等一下再出,免得指针只是路过去状态栏时闪一下。
    d->m_dockHandle->installEventFilter(this);
    d->m_peekShowTimer = new QTimer(this);
    d->m_peekShowTimer->setSingleShot(true);
    d->m_peekShowTimer->setInterval(150);
    connect(d->m_peekShowTimer, &QTimer::timeout, this, [this] { d->showThumbPeek(); });
    d->m_peekHideTimer = new QTimer(this);
    d->m_peekHideTimer->setSingleShot(true);
    d->m_peekHideTimer->setInterval(300);
    connect(d->m_peekHideTimer, &QTimer::timeout, this, [this] {
        if (d->thumbPeekShouldStay()) d->m_peekHideTimer->start();   // 下拉框开着 / 还在输入:再等等
        else d->hideThumbPeek();
    });
    d->m_thumbDock->installEventFilter(this);   // 坞 Resize/Move(拖分隔条)→ 手柄重定位
    // 坞显隐后 central 的扩张/收缩发生在下一轮布局,visibilityChanged 时刻
    // 读到的是过期几何(手柄会悬在原坞顶位置)→ 监听 central 的 Resize/Move
    // 在布局真正收敛时重定位。
    if (centralWidget()) centralWidget()->installEventFilter(this);
    connect(d->m_thumbDock, &QDockWidget::visibilityChanged, this, [this](bool shown) {
        if (shown) d->hideThumbPeek();   // Ctrl+T / 菜单展开时把借走的内容还给坞
        d->refreshDockToggle();
    });
    connect(d->m_thumbDock, &QDockWidget::dockLocationChanged, this,
            [this](Qt::DockWidgetArea) { d->refreshDockToggle(); });
    connect(d->m_thumbDock, &QDockWidget::topLevelChanged, this,
            [this](bool) { d->refreshDockToggle(); });
    d->retintDockToggle();

    d->installHostServices();
    // B7-T4 编辑记录:默认存在 %LOCALAPPDATA%\JanusPic\JanusPic\edits;edit/recordDir 可改。
    // 不是正式程序(测试)又没指定目录时只记不落盘,免得测试之间按内容指纹串记录。
    {
        auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
        const QString recordDir = janus::core::EditRecordStore::resolveRoot(
            cfg ? cfg->get(QStringLiteral("edit/recordDir"), QString()).toString() : QString());
        d->m_editHistory = new EditHistory(recordDir, this);
        if (cfg) d->m_editHistory->setCapBytes(cfg->get(QStringLiteral("edit/recordCapMB"), 2048).toLongLong() * 1048576);
        connect(d->m_editHistory, &EditHistory::changed, this, [this] { d->refreshEditHistoryPanel(); });
        if (d->m_ctx && d->m_ctx->services())
            d->m_ctx->services()->registerService<IEditOperationRegistry>(d->m_editHistory);
    }

    // 缩略图大小 debounce 持久化定时器（fix #7）
    d->m_thumbSizePersistTimer = new QTimer(this);
    d->m_thumbSizePersistTimer->setSingleShot(true);
    d->m_thumbSizePersistTimer->setInterval(400);
    connect(d->m_thumbSizePersistTimer, &QTimer::timeout, this, [this]() {
        if (d->m_ctx && d->m_ctx->config())
            d->m_ctx->config()->set(QString::fromLatin1(kThumbSizeKey), d->thumbnailSize());
    });

    d->buildMenus();
    d->buildTabBar();
    d->rebuildRecentMenu();
    d->wireBusSubscriptions();
    d->wireCommandRegistry();
    // Apply persisted thumbnail size (P03) after menus are built
    {
        const int savedSize = (d->m_ctx && d->m_ctx->config())
            ? d->m_ctx->config()->get(QString::fromLatin1(kThumbSizeKey), kThumbSizeDefault).toInt()
            : kThumbSizeDefault;
        d->setThumbnailSize(savedSize);
    }
    d->applyMemoryBudgetFromConfig();
    d->applyOverlayFromConfig();
    // Restore HUD toggle state
    if (d->m_hudAct && d->m_ctx && d->m_ctx->config()) {
        const bool on = d->m_ctx->config()->get(
            QString::fromLatin1(kHudEnabledKey), false).toBool();
        QSignalBlocker block(d->m_hudAct);
        d->m_hudAct->setChecked(on);
    }

    // 当前目录文件监控：外部增删/重命名后自动 refresh navigator + 缩略图条。
    // 多次 directoryChanged 防抖合并（保存图片常会连续触发）。
    d->m_dirWatcher = new QFileSystemWatcher(this);
    d->m_dirRefreshTimer = new QTimer(this);
    d->m_dirRefreshTimer->setSingleShot(true);
    d->m_dirRefreshTimer->setInterval(200);
    connect(d->m_dirWatcher, &QFileSystemWatcher::directoryChanged,
            d->m_dirRefreshTimer, qOverload<>(&QTimer::start));
    connect(d->m_dirRefreshTimer, &QTimer::timeout,
            this, &MainWindow::onDirectoryChanged);

    d->restoreWindowSession();
    if (d->m_findBar) d->m_findBar->hide();   // 搜索栏永远默认隐藏，不随窗口状态恢复显示

    // P25 设置项启动应用:字号缩放/状态栏可见/滚轮模式/循环浏览/跟随系统主题。
    if (auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr) {
        const int fontScale = qBound(85,
            cfg->get(QStringLiteral("ui/appearance/fontScale"), 100).toInt(), 130);
        if (fontScale != 100) d->applyFontScale(fontScale);
        statusBar()->setVisible(
            cfg->get(QStringLiteral("ui/appearance/statusBar"), true).toBool());
        if (d->m_view) {
            // 出厂默认滚轮=缩放(用户反馈,看图器常规预期);设置页可切回切图。
            d->m_view->setWheelNavigatesImages(
                cfg->get(QStringLiteral("ui/general/wheelNavigates"), false).toBool());
            // P13 视图锁定:切图保持缩放/平移,默认开启。
            d->m_view->setLockZoom(
                cfg->get(QStringLiteral("ui/viewer/lockZoom"), true).toBool());
            d->m_view->setLockPan(
                cfg->get(QStringLiteral("ui/viewer/lockPan"), true).toBool());
            d->m_view->setUpscaleSmallFit(
                cfg->get(QStringLiteral("ui/viewer/upscaleSmall"), false).toBool());
            d->m_view->setViewMemoryEnabled(
                cfg->get(QStringLiteral("ui/viewer/perImageView"), true).toBool());
            // 片2:透明背景棋盘格(默认关;设置页即时生效同键)。
            d->m_view->setCheckerboardEnabled(
                cfg->get(QStringLiteral("ui/appearance/checkerboard"), false)
                    .toBool());
        }
        d->applyDisplayColorConfig();
        d->m_wrapAround = cfg->get(QStringLiteral("ui/general/wrapAround"), true).toBool();
        const auto applySystemScheme = [this]() {
            const bool dark = QGuiApplication::styleHints()->colorScheme()
                              == Qt::ColorScheme::Dark;
            if (auto* t = (d->m_ctx && d->m_ctx->services())
                    ? d->m_ctx->services()->get<janus::plugin::IThemeService>()
                    : nullptr)
                t->setMode(dark ? janus::plugin::ThemeMode::Dark
                                : janus::plugin::ThemeMode::Light);
        };
        // 跟随使用模式优先:旧配置里的「跟随系统」只在用户之后明确选它时才生效。
        if (d->themeFollowsUsageMode())
            d->applyUsageModeTheme();   // 默认主题跟着上次的使用模式
        else if (cfg->get(QStringLiteral("ui/theme/followSystem"), false).toBool())
            applySystemScheme();
        // 监听无条件建立:lambda 每次读最新 config,运行期在设置中开启
        // 跟随后同样联动(Codex review 高级项)。
        connect(QGuiApplication::styleHints(),
                &QStyleHints::colorSchemeChanged, this,
                [this, applySystemScheme](Qt::ColorScheme) {
            if (auto* c = d->m_ctx ? d->m_ctx->config() : nullptr)
                if (!d->themeFollowsUsageMode()
                    && c->get(QStringLiteral("ui/theme/followSystem"), false).toBool())
                    applySystemScheme();
        });
    }
    if (d->m_view)
        connect(d->m_view, &ImageView::wheelNavigateRequested, this, [this](int step) {
            step > 0 ? onNavNext() : onNavPrev();
        });

    QTimer::singleShot(0, this, [this]() {
        // S-SETTINGS 片2:启动三选(restore/blank/folder)。旧档只有
        // restoreSession 布尔:true→restore / false→blank(迁移口径与
        // 设置页一致)。
        // 复核修正(中3):CLI/外呼已请求打开(含压缩包/目录 seed 的异步
        // 扫描期,此刻文档尚未 open)→ 三模式统一让位,不作废扫描、
        // 不盖加载态。
        if (d->m_startupOpenRequested) return;
        // F14 片6(二审高1):`--tray-start` 静默冷启——restore 会后台解码
        // 上次图片、folder 会目录扫描,全部让位;呼出后画布空态即欢迎页。
        if (d->m_startupIntent == StartupIntent::TrayStart) return;
        auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
        const bool legacyRestore = !cfg
            || cfg->get(QStringLiteral("ui/general/restoreSession"), true).toBool();
        const QString mode = cfg
            ? cfg->get(QStringLiteral("ui/general/startupMode"),
                       legacyRestore ? QStringLiteral("restore")
                                     : QStringLiteral("blank")).toString()
            : QStringLiteral("restore");
        if (mode == QLatin1String("folder")) {
            const QString dir = cfg
                ? cfg->get(QStringLiteral("ui/general/startupFolder")).toString()
                : QString();
            if (!dir.isEmpty() && QFileInfo(dir).isDir()
                && d->m_ctx && d->m_ctx->navigator()) {
                // 与「打开文件夹」菜单同链:目录 seed 异步受理,首图/空目录态
                // 由 onDirectoryScanCompleted 接管。
                d->m_pendingScanActions.clear();
                d->m_ctx->navigator()->setCurrent(dir);
                return;
            }
            // 目录缺失/失效 → 空白起始页兜底(设置页行描述同口径)。
            if (d->m_stateView) d->m_stateView->showWelcome();
            return;
        }
        const bool restore = mode != QLatin1String("blank");
        if (!(restore && d->restoreLastDocument()) && d->m_stateView)
            d->m_stateView->showWelcome();
    });

    // 片3:启动后延迟静默检查更新(配置判断在 slot 内,默认关)。
    // 延迟避开启动解码/网络会话竞争;QNAM 惰性建在 slot 里。
    QTimer::singleShot(3000, this, &MainWindow::onLaunchUpdateCheck);

    // F14 片6(一审高2/二审中1):Windows 注销/关机——保存必须在信号内完成
    // (注销后 exec() 之后代码不保证执行);**不置退出旗标**(注销可取消,
    // isSavingSession 快照已足以让 closeEvent 走 QuitNow)。
    connect(qApp, &QGuiApplication::commitDataRequest, this,
            [this](QSessionManager&) { d->saveWindowSession(); },
            Qt::DirectConnection);

    // F35 片5:手势装配。派发走「Direct 抓快照 → singleShot(0) 排队 → 执行
    // 前比对」(设计 T6:手势按住期间异步换图后,排队的 delete 不得错删新
    // 图;不一致丢弃,导航/缩放同规则,语义统一)。
    d->m_gestureMap = std::make_unique<GestureMap>(d->m_ctx ? d->m_ctx->config() : nullptr);
    if (d->m_view) {
        connect(d->m_view, &ImageView::gestureTriggered, this,
                [this](const QString& actionId) {
                    // 双快照(一审高2 完整口径):shownPath=帧就绪身份,
                    // currentPath=文档层身份——手势按住期间异步打开 B 时
                    // currentPath 先变而旧帧还显示着 A,单看 shownPath 会
                    // 把 delete 落在 B 上。任一漂移即丢弃。
                    const QString snapShown = d->m_editorSession->path();
                    const auto editorVersion = d->m_editorSession->version();
                    const QString snapCur =
                        (d->m_ctx && d->m_ctx->document())
                            ? d->m_ctx->document()->currentPath() : QString();
                    // 片4/5 复核修正(高):入队时两身份已不一致 = 换图在飞
                    // (画布显 A、文档已是 B),此态到执行仍可能双双未变而
                    // 放行,close/refresh 会作用 B——直接拒绝,不入队。
                    if (!snapShown.isEmpty() && !snapCur.isEmpty()
                        && snapShown != snapCur) {
                        if (d->m_ctx && d->m_ctx->logger())
                            d->m_ctx->logger()->info(
                                "janus.ui.gesture",
                                QStringLiteral("dropped '%1': document "
                                               "transition in flight")
                                    .arg(actionId));
                        return;
                    }
                    QTimer::singleShot(0, this,
                                       [this, actionId, snapShown, snapCur, editorVersion]() {
                        const QString curNow =
                            (d->m_ctx && d->m_ctx->document())
                                ? d->m_ctx->document()->currentPath() : QString();
                        if (d->m_editorSession->path() != snapShown || curNow != snapCur
                            || d->m_editorSession->version() != editorVersion
                            || (d->m_ctx && d->m_ctx->document() && !snapCur.isEmpty()
                                && !d->m_editorSession->isCurrent(editorVersion,
                                                    d->m_ctx->document()->stateRevision()))) {
                            if (d->m_ctx && d->m_ctx->logger())
                                d->m_ctx->logger()->info(
                                    "janus.ui.gesture",
                                    QStringLiteral("dropped '%1': document "
                                                   "changed during dispatch")
                                        .arg(actionId));
                            return;
                        }
                        d->dispatchGestureAction(actionId);
                        // B3-08:状态栏临时消息「手势 → 下一张」。
                        if (const auto* info = GestureActions::find(actionId))
                            d->notify(qtTrId("手势 → %1").arg(info->title));
                    });
                });
    }
    d->applyGestureConfig();
    d->configurePixelResidency();
}


MainWindow::~MainWindow() {
    // QObject children otherwise outlive the EditorSession member they use.
    delete std::exchange(d->m_pixelResidency, nullptr);
    d->m_compareReopenRequested = false;
    // Child destruction happens after our members are gone. In particular it
    // must not enqueue a compare reopen or access the archive lease map then.
    if (d->m_compare) d->m_compare->disconnect(this);
    // Save active slideshow preferences while this window and its config
    // context are still alive. QObject child destruction does not close it.
    if (d->m_slideshow) d->m_slideshow->close();
    // F18 片3c(六审中3):关窗即取消在途 APNG 解码——context 绑定与
    // shared_ptr 令牌保证无悬挂,但不取消的话 worker 会解完全部帧,
    // 空耗 CPU/内存并拖延进程退出。
    d->invalidateApngCandidate();
    // 片2:先断坞→本窗的信号与事件过滤。子控件在 ~QObject 阶段按任意顺序
    // 删除,坞拆除中仍会发 visibilityChanged/事件,而此时 QMainWindow 布局
    // 已亡,refreshDockToggle 里的 dockWidgetArea() 会踩悬垂布局崩溃。
    if (d->m_thumbDock) {
        d->m_thumbDock->disconnect(this);
        d->m_thumbDock->removeEventFilter(this);
    }
    if (d->m_tabBar) d->m_tabBar->disconnect(this);
    if (centralWidget()) centralWidget()->removeEventFilter(this);
    for (QWidget* w : std::as_const(d->m_thumbControlWidgets)) {
        if (w) w->disconnect(this);
    }
    for (QObject* descendant : findChildren<QObject*>()) {
        if (descendant) {
            descendant->disconnect(this);
            descendant->removeEventFilter(this);
        }
    }
    if (d->m_watchedWindow) d->m_watchedWindow->disconnect(this);
    if (auto* hints = QGuiApplication::styleHints()) hints->disconnect(this);
    if (qApp) qApp->disconnect(this);
    d->m_dockHandle = nullptr;
    d->uninstallHostServices();
}

MainWindow::Impl::Impl(MainWindow* qPtr,
                       janus::core::ICoreContext* ctx,
                       janus::plugin::IPluginManager* pluginManager)
    : q(qPtr), m_ctx(ctx), m_pluginManager(pluginManager) {}

MainWindow::Impl::~Impl() = default;


void MainWindow::closeEvent(QCloseEvent* e) {
    // F14 片6:驻留/退出决策集中在 Coordinator(设计 T5,真值表单测)。
    TrayLifecycleCoordinator::Inputs in;
    in.closeToTraySetting = d->m_ctx && d->m_ctx->config()
        && d->m_ctx->config()->get(QStringLiteral("ui/tray/closeToTray"), false)
               .toBool();
    in.trayAvailable = d->m_trayAvailabilityProbe && d->m_trayAvailabilityProbe();
    in.quitRequested = d->m_quitting;
    in.savingSession = qApp->isSavingSession();
    if (TrayLifecycleCoordinator::decideOnClose(in)
        == TrayLifecycleCoordinator::Decision::EnterResidency) {
        d->m_compareReopenRequested = false;
        d->saveWindowSession();   // 驻留前存几何(恒做,与退出路径同口径)
        d->enterResidency();
        e->ignore();
        return;
    }
    if (!(d->m_quitting && d->m_updateExitApproved)) {
        if (!d->confirmLeaveEditedImage()) {
            e->ignore();
            return;
        }
        if (d->m_tabModel) {
            const QList<int> dirtyBg = d->m_tabModel->dirtyTabIndices(d->m_tabModel->activeIndex());
            for (const int idx : dirtyBg) {
                if (!d->confirmDiscardBackgroundTab(idx)) {
                    e->ignore();
                    return;
                }
            }
        }
    }
    d->m_compareReopenRequested = false;
    d->saveWindowSession();
    if (d->m_slideshow) d->m_slideshow->close();
    QMainWindow::closeEvent(e);
    // QuitNow 显式退出(一审高1):qOLWC 可能为 false(驻留能力开且此次是
    // 降级/注销路径),accept 不会隐式退——排队显式 quit。requestQuit 路径
    // 自带 quit,不重复。
    if (!QApplication::quitOnLastWindowClosed() && !d->m_quitting)
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}


void MainWindow::setTrayAvailabilityProbe(std::function<bool()> probe) {
    d->m_trayAvailabilityProbe = std::move(probe);
}


void MainWindow::requestQuit() {
    if (d->m_editPromptActive || d->m_saveInProgress) return;
    const QPointer<MainWindow> self(this);
    d->m_quitting = true;
    d->updatePixelResidency();
    const bool accepted = close();
    if (!self) return;
    if (accepted) qApp->quit();
    else {
        d->m_quitting = false;
        d->updatePixelResidency();
    }
}


void MainWindow::requestRestart() {
    d->m_restartRequested = true;
    requestQuit();
    if (!d->m_quitting) d->m_restartRequested = false;   // 在未保存提示里取消了,或正忙
}


// ---- F35 片5:手势装配/派发(设计 T6/T7) ----

void MainWindow::Impl::applyGestureConfig() {
    if (!m_view) return;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool enabled =
        cfg ? cfg->get(QStringLiteral("ui/gestures/enabled"), true).toBool()
            : true;
    const Qt::MouseButton btn =
        (cfg && cfg->get(QStringLiteral("ui/gestures/triggerButton"),
                         QStringLiteral("right")).toString()
                    == QLatin1String("middle"))
            ? Qt::MiddleButton : Qt::RightButton;
    const int sens =
        cfg ? cfg->get(QStringLiteral("ui/gestures/sensitivity"), 1).toInt() : 1;
    if (m_gestureMap) m_gestureMap->reload();   // 设置页映射变更即时生效
    m_view->setGestureConfig(enabled, btn,
                             GestureRecognizer::minSegForSensitivity(sens));
    m_view->setGestureMapLookup([this](const QString& seq) {
        return m_gestureMap ? m_gestureMap->actionFor(seq) : QString();
    });
    m_view->setGestureActionTitleLookup([](const QString& id) {
        const auto* info = GestureActions::find(id);
        return info ? info->title : id;
    });
    updateGestureOverlayInset();
}


// HUD 底部让位 = 可见底部工具条的真实占位(一审中6:bar 尺寸随字体动态
// 派生,固定值必失准;fs-bar/playbar parent 均为 viewport,y 即视口坐标)。
void MainWindow::Impl::updateGestureOverlayInset() {
    if (!m_view) return;
    int inset = 0;
    const int vh = m_view->viewport()->height();
    if (m_fsBar && m_fsBar->barShown())   // 落定位置:进场浮起途中也按最终占位让
        inset = std::max(inset, vh - m_fsBar->restingTop());
    if (m_playbackBar && m_playbackBar->isVisible())
        inset = std::max(inset, vh - m_playbackBar->y());
    if (m_compareBar && m_compareBar->isVisible())   // 片4/5 复核修正(中1)
        inset = std::max(inset, vh - m_compareBar->y());
    if (m_modeToast) m_modeToast->setBottomInset(std::max(0, inset));   // B2-10 提示站在底部浮条上面
    if (m_captureToast) m_captureToast->setBottomInset(std::max(0, inset));
    m_view->setGestureBottomInset(std::max(0, inset));
}


void MainWindow::Impl::closeCurrentDocumentGuarded() {
    // 二审中2:关闭图片无成员 QAction(菜单是 lambda 直调)——守卫函数
    // 替门控:doc 存在且 open 才执行,否则 no-op。
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (doc && doc->isOpen() && confirmLeaveEditedImage()) doc->close();
}


void MainWindow::Impl::refreshCurrentDocumentGuarded() {
    // 二审中3:直接再 open 会命中帧缓存不重解——invalidate+close+open 正规
    // 链;多页图刷新后回第 1 页(文件已被外部改写,页数可能已变,保守);
    // archive 上下文 no-op(临时抽取页无重载语义)。
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    if (m_ctx->navigator() && m_ctx->navigator()->isArchiveContext()) {
        if (m_ctx->logger())
            m_ctx->logger()->info("janus.ui.gesture",
                                  QStringLiteral("refresh: archive context, "
                                                 "no-op"));
        return;
    }
    const QString path = doc->currentPath();
    if (path.isEmpty()) return;
    if (!confirmLeaveEditedImage()) return;
    doc->invalidate(path);
    doc->close();
    doc->open(path);
}


void MainWindow::Impl::dispatchGestureAction(const QString& actionId) {
    if (actionId == QLatin1String("next")) { q->onNavNext(); return; }
    if (actionId == QLatin1String("prev")) { q->onNavPrev(); return; }
    if (!m_view) return;
    if (actionId == QLatin1String("zoom-in"))  { m_view->zoomIn();  return; }
    if (actionId == QLatin1String("zoom-out")) { m_view->zoomOut(); return; }
    if (actionId == QLatin1String("fit"))      { m_view->fitToWindow(); return; }
    if (actionId == QLatin1String("rotate-cw"))  { m_view->rotateRight(); return; }
    if (actionId == QLatin1String("rotate-ccw")) { m_view->rotateLeft();  return; }
    if (actionId == QLatin1String("fullscreen")) { q->onActionFullScreen(); return; }
    if (actionId == QLatin1String("refresh")) {
        refreshCurrentDocumentGuarded();
        return;
    }
    if (actionId == QLatin1String("close")) {
        closeCurrentDocumentGuarded();
        return;
    }
    if (actionId == QLatin1String("delete")) {
        // 破坏性:走 QAction 门控(disabled 时 trigger 内部 no-op,加载期
        // 禁用态天然生效,设计 T6)。
        if (m_deleteAct) m_deleteAct->trigger();
        return;
    }
    if (m_ctx && m_ctx->logger())
        m_ctx->logger()->warn("janus.ui.gesture",
                              QStringLiteral("unknown action '%1'").arg(actionId));
}


// 恢复 perf 预算——与启动应用/设置页同口径(memory/cacheBudgetMB ×1MiB,
// maxFrameMP × kFrameBudgetBytesPerMegapixel)。
void MainWindow::Impl::applyCacheBudgetFromConfig() {
    if (!m_ctx || !m_ctx->config() || !m_ctx->document()) return;
    const int mb =
        m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt();
    const int mp =
        m_ctx->config()->get(QStringLiteral("memory/maxFrameMP"), 32).toInt();
    m_ctx->document()->setCacheBudget(
        qint64(mb) * 1048576,
        qint64(mp) * janus::core::kFrameBudgetBytesPerMegapixel);
}


// F14 片6:进驻留(设计 T7 policy:可再生缓存清/用户状态留/周期活动停)。
void MainWindow::Impl::enterResidency() {
    if (m_resident) return;   // 幂等:重复 enter 不覆盖播放态快照(二审中2)
    m_resident = true;
    emit q->residencyChanged(true);   // hide 前发:app 层销毁浏览窗+托盘显图标
    // 可见次级顶层窗随隐(放映/对比/双页等走各自 close 语义;Popup/ToolTip
    // 瞬态除外;浏览窗 close=hide,销毁由 residencyChanged 在 app 层完成)。
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (w == q || !w->isVisible()) continue;
        const Qt::WindowType t = w->windowType();
        if (t == Qt::Popup || t == Qt::ToolTip) continue;
        w->close();
    }
    // 预读预算钳零:既存帧全逐出 + 在飞预读完成后回填被拒(竞态闭合)。
    if (m_ctx && m_ctx->document()) m_ctx->document()->setCacheBudget(0, 0);
    if (m_thumbModel) m_thumbModel->clearPixmapCache();
    // 动画:帧序列保留(用户状态),仅停计时器;记播放态供呼出恢复。
    AnimPlaybackController* ctrl = m_view ? m_view->animPlayback() : nullptr;
    m_animWasPlayingBeforeResidency =
        ctrl && ctrl->state() == AnimPlaybackController::State::Playing;
    if (ctrl) ctrl->pause();
    q->hide();
}


void MainWindow::leaveResidencyAndShow() {
    const bool wasResident = d->m_resident;
    if (wasResident) {
        d->m_resident = false;
        d->applyCacheBudgetFromConfig();
        AnimPlaybackController* ctrl = d->m_view ? d->m_view->animPlayback() : nullptr;
        if (ctrl && d->m_animWasPlayingBeforeResidency) ctrl->resume();
        d->m_animWasPlayingBeforeResidency = false;
        if (d->m_deferredLaunchChecks) {   // TrayStart 挂起的启动期检查补跑(T9)
            d->m_deferredLaunchChecks = false;
            QTimer::singleShot(0, this, &MainWindow::onLaunchUpdateCheck);
            scheduleAssocOnboardingHint();
        }
    }
    show();
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
    if (wasResident) emit residencyChanged(false);   // show 后发(§3)
}


void MainWindow::toggleMainWindowVisibility() {
    // 片6 复核修正(中2):契约=「可见**且前台**才隐」——主窗在后台时按
    // 热键是想呼到前台,原实现漏 isActiveWindow 会反把它藏进驻留。
    if (isVisible() && !isMinimized() && isActiveWindow()) {
        // 热键隐藏不经 closeEvent 决策,但同样受「不可达」保护:托盘不可用
        // 时退化最小化,绝不藏进程(设计 §6-1)。
        if (d->m_trayAvailabilityProbe && d->m_trayAvailabilityProbe())
            d->enterResidency();
        else
            showMinimized();
        return;
    }
    leaveResidencyAndShow();
}


void MainWindow::startInTrayResidency() {
    // `--tray-start` 主实例:本就未 show,仅置驻留位并广播(托盘图标可见性
    // 由 app 层 residencyChanged 接线决定;预算本空,无收敛动作)。
    if (d->m_resident) return;
    d->m_resident = true;
    emit residencyChanged(true);
}


void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange) {
        d->applyChromeTheme();      // 金属栏随主题换材质(标题栏本主题色,状态栏另一色)
        d->retintQuickBar();        // 主题切换重渲图标(DPR 自愈复用)
        d->retintFloatToolbar();    // 悬浮工具栏随主题令牌换肤
        d->retintCompareBar();      // 片F6b:对比控制条面板随主题换肤
        d->retintDockToggle();      // 片2:坞折叠手柄随主题令牌换肤
        d->retintNavArrows();       // 边缘导航箭头底盘随主题令牌换肤
        d->retintFullScreenBar();
        d->retintCanvasToast();
        d->retintThumbDelegate();
        if (d->m_dualPage) d->m_dualPage->setThemeMode(d->chromeThemeMode());
        d->m_bookInfoSig.clear();   // 卷号段的强调色随主题
        d->refreshBookInfo();
    }
    else if (e->type() == QEvent::ActivationChange && isActiveWindow()) {
        d->refreshPasteAction();
    } else if (e->type() == QEvent::WindowStateChange) {
        if (d->m_winControls) d->m_winControls->setMaximized(isMaximized());   // 同步最大化/还原图标
        d->refreshFloatToolbar();   // 系统级全屏还原(非 F11 路径)也保持显隐一致
        d->refreshCompareBar();     // 片F6b:同上,系统级全屏切换保持控制条显隐一致
        d->refreshDockToggle();     // 片2:全屏 chrome 让位/还原时手柄跟随
        d->refreshPlaybackBar();    // 复核加固低2:非 F11 全屏路径 playbar 同口径
                                 // 收敛(本体已全屏感知:进隐/退按动画在场恢复)
        // 边缘箭头经上面 refreshFloatToolbar 末尾统一收敛(避让以工具栏落位为准)
    }
    else if (e->type() == QEvent::FontChange) {
        // 片2 Codex 复核低级:字体缩放(设置页 applyFontScale/任意来源)后手柄
        // 尺寸由字高派生须跟随。字体传播父先于子:此刻手柄自身 fontMetrics
        // 还是旧值,队列化到事件级联收尾后再刷新(this 亡则自动取消)。
        QMetaObject::invokeMethod(this, [this] { d->refreshDockToggle(); },
                                  Qt::QueuedConnection);
        // S-MAIN 复核修正(中2/低2):浏览入口图标尺寸与坞控制条边距同为
        // 字高派生——级联收尾后重打/重算(retintDockToggle 兼管该图标)。
        QMetaObject::invokeMethod(this, [this] { d->retintDockToggle(); },
                                  Qt::QueuedConnection);
        QMetaObject::invokeMethod(this, [this] { d->updateDockControlsMetrics(); },
                                  Qt::QueuedConnection);
        // 箭头尺寸同样由字高派生,同款队列化跟随。
        QMetaObject::invokeMethod(this, [this] { d->refreshNavArrows(); },
                                  Qt::QueuedConnection);
    }
}


void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    if (isVisible() && !(windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen))) {
        if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive) && d->m_lastNormalWindowGeometry.isValid())
            d->m_lastNormalWindowGeometry.setSize(geometry().size());
        else
            d->m_lastNormalWindowGeometry = geometry();
    }
    d->refreshDockToggle();   // 片2:窗口尺寸变化,手柄保持居中骑坞
}


void MainWindow::moveEvent(QMoveEvent* e) {
    QMainWindow::moveEvent(e);
    if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive)) return;
    if (isVisible() && !(windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
        d->m_lastNormalWindowGeometry = geometry();
}


bool MainWindow::event(QEvent* e) {
    // DevicePixelRatioChange 不经 changeEvent 派发(QWidget::event 内部消化后 break),
    // 须在 event() 拦截:运行期热插更高 DPI 屏 / 系统缩放调高时重渲顶栏快捷条图标,
    // 令 IconRepository 按新最高屏 DPR 供给保持锐利(F16/P58;悬浮条/窗控/徽标各自
    // 覆写 event() 独立自愈,此处只补 MainWindow 直属的 qbar QToolButton)。
    const bool handled = QMainWindow::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) {
        d->retintQuickBar();
        d->retintDockToggle();     // S-MAIN 复核修正(中2):浏览入口图标按新 DPR 重打
        updateViewportHint();   // R1/T2.3:DPR 变化 → 物理像素预算随之更新
    }
    return handled;
}


void MainWindow::Impl::setupFramelessWindow() {
    const auto chrome = UiShellRegistry::windowChromeBridge();
    if (!chrome || !chrome->usesCustomFramelessChrome()) return;
    if (chrome->usesNativeTrafficLights() && m_ctx && m_ctx->config()
        && !m_ctx->config()->get(QStringLiteral("ui/macos/nativeTitleBarFusion"), true).toBool()) {
        return;
    }
#if !defined(Q_OS_WIN)
    if (!chrome->usesNativeTrafficLights()) {
        if (!q->windowFlags().testFlag(Qt::FramelessWindowHint)) q->setWindowFlag(Qt::FramelessWindowHint, true);
        q->setAttribute(Qt::WA_Hover, true);
        q->setMouseTracking(true);
        q->installEventFilter(q);
        if (m_statusBar) m_statusBar->installEventFilter(q);
        if (m_view) { m_view->installEventFilter(q); if (m_view->viewport()) m_view->viewport()->installEventFilter(q); }
        installCsdEdgeFilters();
    }
#endif
    const WId wid = q->winId();
    if (!wid) return;
    chrome->applyFramelessChrome(
        platform::makeNativeWindowHandle(wid),
        chromeThemeMode() == janus::plugin::ThemeMode::Dark);
}


void MainWindow::Impl::installCsdEdgeFilters() {
#if !defined(Q_OS_WIN)
    const auto chrome = UiShellRegistry::windowChromeBridge();
    if (!chrome || !chrome->usesCustomFramelessChrome() || chrome->usesNativeTrafficLights()) return;
    const auto registerTarget = [this](QWidget* w) {
        if (!w) return;
        w->setAttribute(Qt::WA_Hover, true);
        w->setMouseTracking(true);
        if (!m_csdChildTargets.contains(w)) {
            w->installEventFilter(q);
            m_csdChildTargets.append(w);
        }
    };
    if (m_thumbView) {
        registerTarget(m_thumbView->viewport());
        registerTarget(m_thumbView->horizontalScrollBar());
    }
    if (m_stateView) {
        for (QScrollArea* sa : m_stateView->findChildren<QScrollArea*>(QStringLiteral("stateScroll"))) {
            if (!sa) continue;
            registerTarget(sa);
            registerTarget(sa->viewport());
            registerTarget(sa->verticalScrollBar());
            registerTarget(sa->horizontalScrollBar());
        }
    }
#endif
}


bool MainWindow::Impl::isInTitleBar(const QPoint& local) const {
    if (!q->menuBar()) return false;
    if (!q->menuBar()->geometry().contains(local)) return false;   // 仅菜单栏纵向带
    QWidget* w = const_cast<MainWindow*>(q)->childAt(local);
    if (!w || w == q->menuBar()) {
        // 空白菜单栏区可拖;但菜单项位置让出(以便点开菜单)。
        const QPoint mbLocal = q->menuBar()->mapFrom(const_cast<MainWindow*>(q), local);
        return q->menuBar()->actionAt(mbLocal) == nullptr;
    }
    // 交互按钮(qbar/winctrls)不可拖;品牌等非交互可拖。
    return qobject_cast<QAbstractButton*>(w) == nullptr;
}


bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
    const auto chrome = UiShellRegistry::windowChromeBridge();
    if (chrome && chrome->usesCustomFramelessChrome()
        && eventType == "windows_generic_MSG" && message && result) {
        struct MainWindowHitHost final : janus::spi::IWindowChromeBridge::FramelessHitHost {
            MainWindow* self = nullptr;
            bool queryHitTest(int32_t clientX, int32_t clientY, double /*dpr*/, int32_t& outHitCode) override {
                const qreal dpr = self->devicePixelRatioF();
                const QPoint local(qFloor(clientX / dpr), qFloor(clientY / dpr));
                TitleHitQuery query;
                query.local = local;
                query.size = self->size();
                query.border = std::max(1, qRound(std::max(4.0, 8 * dpr) / dpr));
                query.resizable = !self->isMaximized() && !self->isFullScreen();
                if (self->d->m_winControls && self->menuBar()->isVisible())
                    query.maxButton = self->d->m_winControls->maxButtonRect(self);
                query.onButton = qobject_cast<QAbstractButton*>(self->childAt(local)) != nullptr;
                query.inCaption = self->d->isInTitleBar(local);
                outHitCode = static_cast<int32_t>(titleBarHit(query));
                return true;
            }
            bool isMaximized() const override { return self->isMaximized(); }
            void setMaxHover(bool hover) override {
                if (self->d->m_winControls) self->d->m_winControls->setMaxHover(hover);
            }
            void setMaxPressed(bool pressed) override {
                if (self->d->m_winControls) self->d->m_winControls->setMaxPressed(pressed);
            }
            bool maxPressed() const override {
                return self->d->m_winControls && self->d->m_winControls->maxPressed();
            }
            void triggerMax() override {
                if (self->d->m_winControls) self->d->m_winControls->triggerMax();
            }
        } host; host.self = this;

        const auto handle = platform::makeNativeWindowHandle(internalWinId());
        intptr_t nativeRes = 0;
        if (chrome->handleNativeWindowMessage(handle, message, &nativeRes, &host)) {
            *result = qintptr(nativeRes);
            return true;
        }
    }
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    return QMainWindow::nativeEvent(eventType, message, result);
}


void MainWindow::Impl::restoreWindowSession() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    if (!cfg) return;

    // Validate first: applying a legacy fullscreen blob just to inspect its
    // state would create native state-change events before the normal restore.
    const auto document = QJsonDocument::fromJson(
        cfg->get(QString::fromLatin1(kWindowGeometryPolicyKey)).toByteArray());
    auto persisted = parseWindowGeometry(document.object());
    if (!persisted) {
        const QByteArray geometryBytes =
            cfg->get(QString::fromLatin1(kWindowGeometryKey)).toByteArray();
        if (!geometryBytes.isEmpty() && q->restoreGeometry(geometryBytes)) {
            const QRect normal = q->normalGeometry().isEmpty() ? q->geometry() : q->normalGeometry();
            persisted = PersistedWindowGeometry{normal, q->isMaximized(), q->isFullScreen()};
        }
    }
    if (persisted) {
        const auto fitted = fitPersistedWindowGeometry(*persisted,
            q->minimumSizeHint().expandedTo(q->minimumSize()), availableScreenGeometries());
        m_pendingWindowGeometry = fitted.normalGeometry;
        m_pendingWindowState = fitted.maximized ? Qt::WindowMaximized : Qt::WindowNoState;
        if (fitted.fullscreen) m_pendingWindowState |= Qt::WindowFullScreen;
        // Apply state after the first Show, when Qt has a native normal rect.
        // Setting maximized before Show loses that rect on some platforms.
        q->setWindowState(Qt::WindowNoState);
        if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive)) q->resize(fitted.normalGeometry.size());
        else q->setGeometry(fitted.normalGeometry);
    }

    // 复核修正(中4):恢复期间阻断坞位置回写,恢复后按 config 重施——
    // windowState 只在正常关闭时保存,异常退出后是陈旧快照;若任其回写,
    // 用户在设置页刚改的 ui/thumbStripArea 会被旧 state 覆盖回去。
    m_restoringLayout = true;
    const QByteArray state = cfg->get(QString::fromLatin1(kWindowStateKey)).toByteArray();
    if (!state.isEmpty()) q->restoreState(state, kWindowStateVersion);
    m_restoringLayout = false;
    if (m_thumbDock) {
        const bool top =
            cfg->get(QStringLiteral("ui/thumbStripArea"),
                     QStringLiteral("bottom")).toString() == QLatin1String("top");
        const Qt::DockWidgetArea want =
            top ? Qt::TopDockWidgetArea : Qt::BottomDockWidgetArea;
        if (q->dockWidgetArea(m_thumbDock) != want)
            q->addDockWidget(want, m_thumbDock);   // 重施仅在背离时,避免无谓重排
        // 确认轮修正(中):可见性同为 config 真源(ui/thumbStripVisible)——
        // 陈旧 windowState 同样会盖掉它;回写侧本有 isVisible() 闸不污染
        // config,此处补「视觉跟 config」的另一半。无条件 setVisible:构造期
        // 主窗未 show,isVisible() 恒 false,不可用作差异判断(幂等无副作用)。
        m_thumbDock->setVisible(
            cfg->get(QStringLiteral("ui/thumbStripVisible"), true).toBool());
    }
    syncTabBarUi();
}


void MainWindow::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    if (const auto chrome = UiShellRegistry::windowChromeBridge();
        chrome && chrome->usesCustomFramelessChrome() && chrome->usesNativeTrafficLights()) {
        d->setupFramelessWindow();
    }
    if (QWindow* wh = windowHandle(); wh && d->m_watchedWindow != wh) {
        d->m_watchedWindow = wh;
        connect(wh, &QWindow::screenChanged, this,
                [this](QScreen*) { d->refreshDisplayColorProfile(); });
    }
    d->refreshDisplayColorProfile();
    d->updatePixelResidency();
    if (d->m_pendingWindowGeometry.isEmpty()) {
        if (!(windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen))) {
            if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive) && d->m_lastNormalWindowGeometry.isValid())
                d->m_lastNormalWindowGeometry.setSize(geometry().size());
            else
                d->m_lastNormalWindowGeometry = geometry();
        }
        return;
    }
    // A tray-only startup may wait hours before Show; screens can change meanwhile.
    const QRect normal = fitPersistedWindowGeometry(
        {std::exchange(d->m_pendingWindowGeometry, QRect()), false},
        minimumSizeHint().expandedTo(minimumSize()), availableScreenGeometries())
        .normalGeometry;
    // Explicit launch intent (e.g. --fullscreen) wins over a saved normal state.
    const Qt::WindowStates state = d->m_pendingWindowState
        | (windowState() & (Qt::WindowFullScreen | Qt::WindowMaximized));
    setWindowState(Qt::WindowNoState);
    if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive)) resize(normal.size());
    else setGeometry(normal);
    d->m_lastNormalWindowGeometry = normal;
    if (state.testFlag(Qt::WindowMaximized))
        setWindowState(Qt::WindowMaximized);
    if (state.testFlag(Qt::WindowFullScreen))
        onActionFullScreen(); // Restore the fullscreen chrome as well as its flag.
}


bool MainWindow::Impl::restoreLastDocument() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    if (!cfg) return false;

    // 片H1 顺修:命令行带图冷启动(main.cpp 同步 openImage 在先,本函数经
    // singleShot(0) 在后)必须让位——否则上次会话盖掉用户双击的文件。
    // 返回 true:文档已在,不落欢迎屏。
    if (m_ctx->document() && m_ctx->document()->isOpen()) return true;

    // F45: restore multi-tab session when >= 2 valid files were persisted.
    // Background tabs stay lazy (zero eager decode on startup); only the active tab decodes.
    if (m_tabModel) {
        const QByteArray tabsBytes = cfg->get(QString::fromLatin1(kOpenTabsKey)).toByteArray();
        if (!tabsBytes.isEmpty()) {
            const QJsonDocument tabsDoc = QJsonDocument::fromJson(tabsBytes);
            if (tabsDoc.isObject()) {
                const PersistedTabSession parsed = ViewerTabModel::fromSessionJson(tabsDoc.object());
                QList<PersistedTabEntry> existing;
                int mappedActive = 0;
                bool activeFound = false;
                for (int i = 0; i < parsed.tabs.size(); ++i) {
                    const auto& entry = parsed.tabs.at(i);
                    if (!QFileInfo(entry.path).isFile()) continue;
                    if (i == parsed.activeIndex) {
                        mappedActive = existing.size();
                        activeFound = true;
                    }
                    existing.append(entry);
                }
                if (existing.size() >= 2) {
                    m_tabModel = std::make_unique<ViewerTabModel>();
                    for (int i = 0; i < existing.size(); ++i) {
                        const auto& entry = existing.at(i);
                        ViewerTabState state;
                        state.path = entry.path;
                        state.activeFilePath = entry.path;
                        state.title = QFileInfo(entry.path).fileName();
                        state.page = entry.page;
                        if (entry.zoom > 0.0) {
                            state.hasViewState = true;
                            state.zoom = entry.zoom;
                            state.rotation = entry.rotation;
                            state.flipH = entry.flipH;
                            state.flipV = entry.flipV;
                        }
                        if (i == 0) {
                            state.id = m_tabModel->activeId();
                            m_tabModel->activeTab() = std::move(state);
                        } else {
                            m_tabModel->addTab(std::move(state), false);
                        }
                    }
                    m_tabModel->setActiveIndex(activeFound ? mappedActive : 0);
                    restoreActiveTabState();
                    return true;
                }
            }
        }
    }

    const QString path = cfg->get(QString::fromLatin1(kLastDocumentKey)).toString();
    if (path.isEmpty()) return false;

    if (!QFileInfo(path).isFile()) {
        cfg->remove(QString::fromLatin1(kLastDocumentKey));
        cfg->sync();
        // B3-11:上次的图片找不到了——说清楚并给去向,而不是默默回到欢迎页。
        if (!m_stateView) return false;
        m_stateView->showMissing(path);
        setStatusInfo(qtTrId("上次打开的文件不存在 — 已保留在最近列表，可手动移除"));
        return true;
    }
    // 暂存视图状态，待该文档在 kDocumentOpened 中实际加载后施加一次（fitInView
    // 会先覆盖缩放，所以恢复必须发生在 setImage 之后）。
    const qreal savedZoom = cfg->get(QString::fromLatin1(kLastZoomKey), 0.0).toReal();
    if (savedZoom > 0.0) {
        m_pendingRestorePath = path;
        m_pendingZoom        = savedZoom;
        m_pendingRotation    = cfg->get(QString::fromLatin1(kLastRotationKey), 0).toInt();
        m_pendingFlipH       = cfg->get(QString::fromLatin1(kLastFlipHKey), false).toBool();
        m_pendingFlipV       = cfg->get(QString::fromLatin1(kLastFlipVKey), false).toBool();
    }
    openPath(path);
    return true;
}


void MainWindow::Impl::saveWindowSession() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    if (!cfg) return;

    // Do not replace an unshown tray startup's saved max/fullscreen session
    // with the temporary normal state used while restoration is pending.
    if (m_pendingWindowGeometry.isEmpty()) {
        const bool maximized = q->isMaximized();
        // Custom Windows non-client frames can distort Qt's normalGeometry()
        // while maximized. Keep the last actual normal move/resize snapshot.
        const bool isWayland = QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive);
        QRect normal = (q->windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen))
            ? m_lastNormalWindowGeometry
            : ((isWayland && m_lastNormalWindowGeometry.isValid())
                   ? QRect(m_lastNormalWindowGeometry.topLeft(), q->geometry().size())
                   : q->geometry());
        if (normal.isEmpty()) normal = q->normalGeometry();
        if (normal.isEmpty()) normal = q->geometry();
        cfg->set(QString::fromLatin1(kWindowGeometryKey), q->saveGeometry());
        cfg->set(QString::fromLatin1(kWindowGeometryPolicyKey),
                 QJsonDocument(windowGeometryToJson(normal, maximized, q->isFullScreen()))
                     .toJson(QJsonDocument::Compact));
        cfg->set(QString::fromLatin1(kWindowStateKey), q->saveState(kWindowStateVersion));
    }
    captureActiveTabState(/*stashEditor=*/false);
    saveCurrentViewState();
    if (m_tabModel && m_tabModel->count() > 1) {
        const QJsonObject tabsObj = m_tabModel->toSessionJson();
        if (tabsObj.value(QStringLiteral("tabs")).toArray().size() >= 2) {
            cfg->set(QString::fromLatin1(kOpenTabsKey),
                     QJsonDocument(tabsObj).toJson(QJsonDocument::Compact));
        } else {
            cfg->remove(QString::fromLatin1(kOpenTabsKey));
        }
    } else {
        cfg->remove(QString::fromLatin1(kOpenTabsKey));
    }
    cfg->sync();
}


void MainWindow::Impl::saveCurrentViewState() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    auto* doc = (m_ctx ? m_ctx->document() : nullptr);
    if (!cfg || !m_view || !doc || !doc->isOpen()) return;   // 无图时不覆盖既有记录
    // isOpen() 只表示 open() 已受理，不代表解码成功。加载中/解码失败时关窗会把
    // 目标 path 配上空视图或上一张图残留的 zoom 写进存档，恢复时就会错位。
    // 仅当确有已解码图像、且视图确有像素尺寸时才保存这份快照。
    if (doc->currentImage().isNull() || m_view->imageSize().isEmpty()) return;
    // 路径与视图状态作为一个快照原子写入：任何持久化的 lastDocument 一定配套
    // 同一文档的 zoom/rotation/flip，杜绝"A 的缩放配 B 的路径"错位。
    // F21:archive 模式 currentPath 是临时页——记**压缩包路径**,重启恢复重开压缩包
    // 首页(否则记临时路径,下次启动即失效,片3复审高2)。
    const bool inArchive =
        m_ctx && m_ctx->navigator() && m_ctx->navigator()->isArchiveContext();
    cfg->set(QString::fromLatin1(kLastDocumentKey),
             inArchive ? m_lastOpenPath : doc->currentPath());
    cfg->set(QString::fromLatin1(kLastZoomKey), m_view->zoom());
    cfg->set(QString::fromLatin1(kLastRotationKey), m_view->rotation());
    cfg->set(QString::fromLatin1(kLastFlipHKey), m_view->flippedH());
    cfg->set(QString::fromLatin1(kLastFlipVKey), m_view->flippedV());
}


bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    // 菜单栏换字号 / 换主题(含首次 QSS polish 设字体)/ 增删菜单:同步重算窗控高度。
    if (watched == d->m_dailyToolbar && event->type() == QEvent::Resize)
        d->updateModeToolOverflow();
    if (d->m_winControls && watched == menuBar()) {
        switch (event->type()) {
        case QEvent::FontChange:
        case QEvent::StyleChange:
        case QEvent::ActionAdded:
        case QEvent::ActionChanged:
        case QEvent::ActionRemoved:
            d->syncWindowControlsHeight();
            break;
        default:
            break;
        }
    }
    // 片2:坞尺寸/位置变化(拖分隔条等)、central 布局收敛(坞显隐后的
    // 扩张/收缩)→ 折叠手柄跟随重定位;查找栏贴着画布顶边跟随。
    if ((watched == d->m_thumbDock || watched == centralWidget())
        && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        if (watched == centralWidget()) d->placeThumbPeek();
        d->refreshDockToggle();
        if (watched == centralWidget()) d->placeFindBar();
    }
    // 收起的缩略图栏:指针进手柄 → 稍后浮出;离开手柄和浮层 → 稍后收回。
    if (d->m_dockHandle && (watched == d->m_dockHandle || (d->m_thumbPeek && watched == d->m_thumbPeek))) {
        const bool peeking = d->m_thumbPeek && d->m_thumbPeek->isVisible();
        if (event->type() == QEvent::Enter) {
            d->m_peekHideTimer->stop();
            if (watched == d->m_dockHandle && !peeking && d->m_thumbDock && !d->m_thumbDock->isVisible())
                d->m_peekShowTimer->start();
        } else if (event->type() == QEvent::Leave) {
            if (watched == d->m_dockHandle) d->m_peekShowTimer->stop();
            if (peeking) d->m_peekHideTimer->start();
        }
    }
    // P03 完成：Ctrl+滚轮调节缩略图大小
    if (watched == d->m_thumbView && event->type() == QEvent::Wheel) {
        auto* we = static_cast<QWheelEvent*>(event);
        if (we->modifiers() & Qt::ControlModifier) {
            const int delta = we->angleDelta().y() > 0 ? 16 : -16;
            d->setThumbnailSize(d->thumbnailSize() + delta);
            we->accept();
            return true;
        }
    }
    if (d->m_editPanel && d->m_editPanel->isVisible() && watched == d->m_view->viewport()
        && event->type() == QEvent::Resize)
        d->placeEditHistoryPanel();
    if (d->m_stateView && watched == d->m_view->viewport() && event->type() == QEvent::Resize)
        d->m_stateView->setGeometry(d->m_view->viewport()->rect());
    // R1/T2.5:hint 以 viewport 自身 Resize 为准——MainWindow::resizeEvent
    // 先于子布局完成会读到旧 viewport 尺寸(构造期极小值曾把 4000×3000
    // 降到 125×94,AerialOverlayE2E 实证);此处是 viewport 实际尺寸变化点。
    if (d->m_view && watched == d->m_view->viewport() && event->type() == QEvent::Resize)
        updateViewportHint();
    if (d->m_floatBar && d->m_floatBar->isVisible() && watched == d->m_view->viewport()
        && event->type() == QEvent::Resize)
        d->m_floatBar->relayout();   // 画布尺寸变化按比例位置重排
    if (d->m_compareBar && d->m_compareBar->isVisible() && watched == d->m_view->viewport()
        && event->type() == QEvent::Resize)
        d->m_compareBar->relayout();   // 片F6b:对比控制条随画布尺寸变化贴底居中
    if (d->m_playbackBar && !d->m_playbackBar->isHidden()
        && watched == d->m_view->viewport() && event->type() == QEvent::Resize)
        d->m_playbackBar->relayout();   // F18 片3:playbar 随画布尺寸贴底居中
                                     //(显式态口径:隐藏窗内 resize 也重排)
    if (watched == d->m_view->viewport() && event->type() == QEvent::Resize) {
        d->refreshNavArrows();         // 画布尺寸变化(含全屏进出)箭头跟随居中
        d->refreshLongImageUi();       // 长图胶囊居中 / 提示贴底
        d->refreshProFormatBar();      // B3-T2 专业格式浮条居中
    }
#if !defined(Q_OS_WIN)
    const bool isCsdChild = std::any_of(
        d->m_csdChildTargets.cbegin(), d->m_csdChildTargets.cend(),
        [watched](const QPointer<QObject>& ptr) { return ptr.data() == watched; });
    if (watched == this || watched == menuBar() || watched == d->m_statusBar
        || watched == d->m_view || (d->m_view && watched == d->m_view->viewport())
        || watched == d->m_stateView || watched == d->m_thumbDock || isCsdChild) {
        const auto chrome = UiShellRegistry::windowChromeBridge();
        if (chrome && chrome->usesCustomFramelessChrome() && !chrome->usesNativeTrafficLights()) {
            const QEvent::Type et = event->type();
            if (et == QEvent::MouseButtonPress || et == QEvent::MouseButtonDblClick
                || et == QEvent::MouseMove || et == QEvent::HoverMove) {
                QWidget* src = qobject_cast<QWidget*>(watched);
                QPoint local;
                if (et == QEvent::HoverMove) {
                    const auto* he = static_cast<QHoverEvent*>(event);
                    local = (src && src != this) ? src->mapTo(this, he->position().toPoint())
                                                 : he->position().toPoint();
                } else {
                    const auto* me = static_cast<QMouseEvent*>(event);
                    local = (src && src != this) ? src->mapTo(this, me->position().toPoint())
                                                 : me->position().toPoint();
                }
                const bool inMainViewport = d->m_view && watched == d->m_view->viewport();
                const bool inViewport = inMainViewport || isCsdChild;
                TitleHitQuery query;
                query.local = local;
                query.size = size();
                query.border = 8;
                query.resizable = !isMaximized() && !isFullScreen();
                if (d->m_winControls && menuBar() && menuBar()->isVisible())
                    query.maxButton = d->m_winControls->maxButtonRect(this);
                query.onButton = qobject_cast<QAbstractButton*>(childAt(local)) != nullptr;
                query.inCaption = !inViewport && d->isInTitleBar(local);
                const TitleHit hit = titleBarHit(query);

                Qt::Edges edges;
                switch (hit) {
                case TitleHit::Left:        edges = Qt::LeftEdge; break;
                case TitleHit::Right:       edges = Qt::RightEdge; break;
                case TitleHit::Top:         edges = Qt::TopEdge; break;
                case TitleHit::Bottom:      edges = Qt::BottomEdge; break;
                case TitleHit::TopLeft:     edges = Qt::TopEdge | Qt::LeftEdge; break;
                case TitleHit::TopRight:    edges = Qt::TopEdge | Qt::RightEdge; break;
                case TitleHit::BottomLeft:  edges = Qt::BottomEdge | Qt::LeftEdge; break;
                case TitleHit::BottomRight: edges = Qt::BottomEdge | Qt::RightEdge; break;
                default: break;
                }

                if (et == QEvent::HoverMove || et == QEvent::MouseMove) {
                    if (edges != 0) {
                        if (hit == TitleHit::Left || hit == TitleHit::Right) setCursor(Qt::SizeHorCursor);
                        else if (hit == TitleHit::Top || hit == TitleHit::Bottom) setCursor(Qt::SizeVerCursor);
                        else if (hit == TitleHit::TopLeft || hit == TitleHit::BottomRight) setCursor(Qt::SizeFDiagCursor);
                        else setCursor(Qt::SizeBDiagCursor);
                    } else if (!inMainViewport && cursor().shape() != Qt::ArrowCursor) {
                        unsetCursor();
                    }
                } else if (et == QEvent::MouseButtonPress) {
                    const auto* me = static_cast<QMouseEvent*>(event);
                    if (me->button() == Qt::LeftButton) {
                        if (QWindow* wh = windowHandle()) {
                            if (edges != 0) {
                                wh->startSystemResize(edges);
                                return true;
                            }
                            if (hit == TitleHit::Caption) {
                                wh->startSystemMove();
                                return true;
                            }
                        }
                    }
                } else if (et == QEvent::MouseButtonDblClick && !inViewport) {
                    const auto* me = static_cast<QMouseEvent*>(event);
                    if (me->button() == Qt::LeftButton && hit == TitleHit::Caption) {
                        if (isMaximized()) showNormal();
                        else showMaximized();
                        return true;
                    }
                }
            }
        }
    }
#endif
    return QMainWindow::eventFilter(watched, event);
}


void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) {
        e->acceptProposedAction();
        // S-STATES 片4:欢迎屏 dropzone 拖入高亮(纯视觉;落地仍走 dropEvent)。
        if (d->m_stateView) d->m_stateView->setDropHover(true);
    }
}


void MainWindow::dragLeaveEvent(QDragLeaveEvent* e) {
    if (d->m_stateView) d->m_stateView->setDropHover(false);
    QMainWindow::dragLeaveEvent(e);
}


void MainWindow::dropEvent(QDropEvent* e) {
    if (d->m_stateView) d->m_stateView->setDropHover(false);   // 片4:落下即恢复
    const auto urls = e->mimeData()->urls();
    if (urls.isEmpty()) return;
    QStringList localPaths;
    for (const QUrl& url : urls) {
        const QString local = url.toLocalFile();
        if (!local.isEmpty()) localPaths << local;
    }
    if (localPaths.isEmpty()) return;
    if (localPaths.size() == 1) {
        d->openIncomingTarget(localPaths.first());
        return;
    }
    const bool activeBlank = d->m_tabModel && d->m_tabModel->activeTab().isBlank()
        && !(d->m_ctx && d->m_ctx->document() && d->m_ctx->document()->isOpen())
        && !(d->m_ctx && d->m_ctx->navigator() && d->m_ctx->navigator()->isScanning());
    qsizetype startIdx = 0;
    if (activeBlank) {
        d->openIncomingTarget(localPaths.first());
        startIdx = 1;
    }
    for (qsizetype i = startIdx; i < localPaths.size(); ++i)
        openImageInNewTab(localPaths.at(i));
}


void MainWindow::setStartupIntent(StartupIntent intent) { d->m_startupIntent = intent; }
bool MainWindow::restartRequested() const noexcept { return d->m_restartRequested; }
bool MainWindow::isResident() const noexcept { return d->m_resident; }
bool MainWindow::residentForTest() const { return isResident(); }
QString MainWindow::shownPathForTest() const { return d->m_editorSession->path(); }
UsageMode MainWindow::usageModeForTest() const { return d->m_usageMode; }
QString MainWindow::customUsageModeIdForTest() const { return d->m_customModeId; }
void MainWindow::applyDisplayColorConfigForTest() { d->applyDisplayColorConfig(); }
QList<QAction*> MainWindow::modeContextActionsForTest() const { return d->modeContextActions(); }
int MainWindow::shownPageForTest() const { return d->m_editorSession->page(); }
bool MainWindow::pagePendingForTest() const { return d->m_editorSession->pagePending(); }


}  // namespace janus::ui
