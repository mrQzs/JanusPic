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
#include "janus/ui/ScreenshotLibraryWindow.h"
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
void scheduleFileOperationRetries(QObject* context,
                                  int attemptsRemaining,
                                  std::function<bool()> attempt,
                                  std::function<void(bool)> complete) {
    if (attemptsRemaining <= 0) {
        complete(false);
        return;
    }
    QTimer::singleShot(100, context,
        [context, attemptsRemaining, attempt = std::move(attempt),
         complete = std::move(complete)]() mutable {
            if (attempt()) {
                complete(true);
                return;
            }
            scheduleFileOperationRetries(context, attemptsRemaining - 1,
                                         std::move(attempt), std::move(complete));
        });
}
}  // namespace



void MainWindow::onLaunchUpdateCheck() {
    // F14 片6(三审中2):TrayStart 驻留期发现新版会从隐藏进程弹框(孤儿
    // 模态)——挂起,首次呼出补跑(leaveResidencyAndShow)。
    if (d->m_startupIntent == StartupIntent::TrayStart && d->m_resident) {
        d->m_deferredLaunchChecks = true;
        return;
    }
    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    if (!cfg || !cfg->get(QStringLiteral("update/checkOnLaunch"), false).toBool())
        return;                                  // 默认关:不做未经同意的网络请求
    if (d->m_launchUpdateChecker) return;           // 幂等(重复触发不重建不重查)
    d->m_launchUpdateChecker = new UpdateChecker(this);
    d->m_launchUpdateChecker->setObjectName(QStringLiteral("launchUpdateChecker"));
    // 仅发现新版处理(用户「跳过此版本」的那一版跳过);upToDate/failed 静默(启动路径不打扰)。
    // 开启 update/silentAutoStage 时走类 Chrome 全无感升级:后台静默预下载+校验,零弹窗打断,
    // 就绪后状态栏挂轻提示并在退出软件时自动静默替换。
    connect(d->m_launchUpdateChecker, &UpdateChecker::releaseAvailable, this,
            [this](const UpdateRelease& release) {
        auto* c = d->m_ctx ? d->m_ctx->config() : nullptr;
        if (c && c->get(QStringLiteral("update/skippedVersion")).toString() == release.version) return;
        const bool silentAuto = c && c->get(QStringLiteral("update/silentAutoStage"), false).toBool();
        const QString appDir = QCoreApplication::applicationDirPath();
        if (silentAuto && UpdateInstaller::hasUsableSeamlessArtifact(release, appDir)) {
            d->startSilentUpdateStage(release);
            return;
        }
        d->showUpdateFound(release);
    });
    const QString endpoint = cfg->get(
        QStringLiteral("update/endpoint"),
        UpdateChecker::officialEndpoint().toString()).toString();
    d->m_launchUpdateChecker->check(UpdateChecker::configuredEndpoint(endpoint),
                                 QCoreApplication::applicationVersion());
}


void MainWindow::onManualUpdateCheck() {
    UpdateDialog* dialog = d->updateDialog();
    dialog->showChecking();
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    if (!d->m_manualUpdateChecker) {
        d->m_manualUpdateChecker = new UpdateChecker(this);
        // 面板被关掉(「取消」)后才回来的结果不再弹出来。
        connect(d->m_manualUpdateChecker, &UpdateChecker::releaseAvailable, this,
                [this](const UpdateRelease& release) {
            if (d->m_updateDialog && d->m_updateDialog->isVisible()) d->showUpdateFound(release);
        });
        connect(d->m_manualUpdateChecker, &UpdateChecker::upToDate, this, [this] {
            if (!d->m_updateDialog || !d->m_updateDialog->isVisible()) return;
            auto* c = d->m_ctx ? d->m_ctx->config() : nullptr;
            d->m_updateDialog->showLatest(c && c->get(QStringLiteral("update/checkOnLaunch"), false).toBool());
        });
        connect(d->m_manualUpdateChecker, &UpdateChecker::failed, this, [this](const QString& error) {
            if (d->m_updateDialog && d->m_updateDialog->isVisible()) d->m_updateDialog->showFailed(error, false);
        });
    }
    auto* c = d->m_ctx ? d->m_ctx->config() : nullptr;
    const QString endpoint = c
        ? c->get(QStringLiteral("update/endpoint"), UpdateChecker::officialEndpoint().toString()).toString()
        : UpdateChecker::officialEndpoint().toString();
    d->m_manualUpdateChecker->check(UpdateChecker::configuredEndpoint(endpoint),
                                 QCoreApplication::applicationVersion());
}


UpdateDialog* MainWindow::Impl::updateDialog() {
    if (m_updateDialog) return m_updateDialog;
    m_updateDialog = new UpdateDialog(chromeThemeMode(), q);
    connect(m_updateDialog, &UpdateDialog::installRequested, q, [this] { startUpdateDownload(); });
    connect(m_updateDialog, &UpdateDialog::downloadPageRequested, q, [this] {
        if (m_pendingRelease && !m_pendingRelease->releaseNotesUrl.isEmpty())
            QDesktopServices::openUrl(m_pendingRelease->releaseNotesUrl);
    });
    connect(m_updateDialog, &UpdateDialog::skipRequested, q, [this](const QString& version) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("update/skippedVersion"), version);
    });
    connect(m_updateDialog, &UpdateDialog::cancelDownloadRequested, q, [this] {
        if (!m_launchUpdateInstaller || !m_launchUpdateInstaller->isBusy()) return;
        m_updateDownloadCancelled = true;
        m_launchUpdateInstaller->cancel();
    });
    connect(m_updateDialog, &UpdateDialog::retryRequested, q, [this](bool download) {
        if (download && m_pendingRelease) startUpdateDownload();
        else q->onManualUpdateCheck();
    });
    return m_updateDialog;
}


void MainWindow::noteLaunchPaths(const QStringList& paths) {
    if (paths.isEmpty()) return;
    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    if (!cfg) return;
    // 选过模式(或明确说过不再提示)的用户不再看到;老配置只有 ui/usageMode 也算选过。
    const QVariant done = cfg->get(QStringLiteral("ui/usageModeOnboardingDone"));
    if (done.isValid() ? done.toBool() : cfg->get(QStringLiteral("ui/usageMode")).isValid()) return;
    d->m_launchHintPath = paths.last();
    d->m_launchHintTries = 0;
    // 先让图片显示出来,再出提示(提示不抢文件参数,也不挡看图)。
    QTimer::singleShot(700, this, [this] { d->showLaunchModeHint(); });
}


void MainWindow::Impl::showLaunchModeHint() {
    auto* modeButton = q->findChild<QToolButton*>(QStringLiteral("qbMode"));
    if (!q->isVisible() || !modeButton || !modeButton->isVisible()) {
        if (++m_launchHintTries < 10) QTimer::singleShot(400, q, [this] { showLaunchModeHint(); });
        return;
    }
    delete m_launchHint;
    const int fh = q->fontMetrics().height();
    const QFileInfo info(m_launchHintPath);
    static const QStringList kArchives{QStringLiteral("zip"), QStringLiteral("cbz"), QStringLiteral("rar"),
                                       QStringLiteral("cbr"), QStringLiteral("7z"), QStringLiteral("cb7")};
    const bool folder = info.isDir();
    const bool archive = !folder && kArchives.contains(info.suffix().toLower());
    const QString current = qtTrId(usageModeInfo(m_usageMode).title);
    const UsageMode recommended = folder ? UsageMode::Organize : UsageMode::Reader;
    const QString recName = qtTrId(usageModeInfo(recommended).title);

    m_launchHint = new QFrame(q);
    m_launchHint->setObjectName(QStringLiteral("launchModeHint"));
    m_launchHint->setProperty("janusLaunchHint", true);
    m_launchHint->setAccessibleName(qtTrId("选择使用模式"));
    auto* lay = new QVBoxLayout(m_launchHint);
    lay->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.8), qRound(fh * 0.8), qRound(fh * 0.8));
    lay->setSpacing(qRound(fh * 0.55));
    auto* top = new QHBoxLayout;
    top->setSpacing(qRound(fh * 0.66));
    auto* tile = new QLabel(m_launchHint);
    tile->setObjectName(QStringLiteral("launchModeHintTile"));
    tile->setFixedSize(qRound(fh * 1.8), qRound(fh * 1.8));
    tile->setAlignment(Qt::AlignCenter);
    tile->setPixmap(IconRepository::pixmap(QStringLiteral("layout-grid"), q->palette().color(QPalette::Link),
                                           qRound(fh * 1.0)));
    top->addWidget(tile, 0, Qt::AlignTop);
    auto* texts = new QVBoxLayout;
    texts->setSpacing(qRound(fh * 0.2));
    auto* title = new QLabel(folder ? qtTrId("打开的是文件夹，推荐「%1」").arg(recName)
                             : archive ? qtTrId("打开的是压缩包，推荐「%1」").arg(recName)
                             : qtTrId("选择使用模式，让常用工具排在前面"), m_launchHint);
    title->setObjectName(QStringLiteral("launchModeHintTitle"));
    title->setProperty("janusRole", QStringLiteral("launchHintTitle"));
    title->setWordWrap(true);
    auto* body = new QLabel(folder
        ? qtTrId("「%1」：整理与选片会把文件浏览、对比选片排在前面。当前仍是「%2」。")
              .arg(info.fileName(), current)
        : archive
        ? qtTrId("「%1」：漫画与长图会把双页阅读、阅读方向排在前面。当前仍是「%2」。")
              .arg(info.fileName(), current)
        : qtTrId("图片已正常打开。当前为「%1」，以后也可以从左上角的模式切换器随时更改。").arg(current),
        m_launchHint);
    body->setObjectName(QStringLiteral("launchModeHintBody"));
    body->setProperty("janusRole", QStringLiteral("rowDesc"));
    body->setWordWrap(true);
    texts->addWidget(title);
    texts->addWidget(body);
    top->addLayout(texts, 1);
    auto* close = new QToolButton(m_launchHint);
    close->setObjectName(QStringLiteral("launchModeHintClose"));
    close->setAutoRaise(true);
    close->setIcon(IconRepository::icon(QStringLiteral("close"), q->palette().color(QPalette::WindowText), 12));
    close->setAccessibleName(qtTrId("关闭提示"));
    close->setToolTip(qtTrId("关闭提示"));
    connect(close, &QToolButton::clicked, m_launchHint, &QWidget::hide);   // 只关这一次
    top->addWidget(close, 0, Qt::AlignTop);
    lay->addLayout(top);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(qRound(fh * 0.45));
    buttons->addStretch(1);
    auto* never = new QPushButton(qtTrId("不再提示"), m_launchHint);
    never->setObjectName(QStringLiteral("launchModeHintNever"));
    never->setProperty("janusGhostBtn", true);
    connect(never, &QPushButton::clicked, q, [this] {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/usageModeOnboardingDone"), true);
        if (m_launchHint) m_launchHint->hide();
    });
    buttons->addWidget(never);
    if (folder || archive) {
        auto* keep = new QPushButton(qtTrId("保持「%1」").arg(current), m_launchHint);
        keep->setObjectName(QStringLiteral("launchModeHintKeep"));
        connect(keep, &QPushButton::clicked, q, [this] {
            setUsageMode(m_usageMode);   // 记下这个选择(之后不再提示)
            if (m_launchHint) m_launchHint->hide();
        });
        buttons->addWidget(keep);
    }
    auto* primary = new QPushButton(folder || archive ? qtTrId("切到「%1」").arg(recName) : qtTrId("选择…"),
                                    m_launchHint);
    primary->setObjectName(QStringLiteral("launchModeHintPrimary"));
    primary->setProperty("janusPrimary", true);
    connect(primary, &QPushButton::clicked, q, [this, folder, archive, recommended] {
        if (m_launchHint) m_launchHint->hide();
        if (folder || archive) switchUsageMode(recommended);
        else if (auto* button = q->findChild<QToolButton*>(QStringLiteral("qbMode")))   // 工具栏可能已重建
            button->showMenu();
    });
    buttons->addWidget(primary);
    for (QPushButton* b : {never, primary}) b->setAutoDefault(false);
    lay->addLayout(buttons);

    m_launchHint->setFixedWidth(qRound(fh * (folder || archive ? 24.0 : 21.0)));
    m_launchHint->adjustSize();
    const QPoint at = modeButton->mapTo(q, QPoint(0, modeButton->height() + qRound(fh * 0.45)));
    m_launchHint->move(std::max(8, at.x()), at.y());
    m_launchHint->show();
    m_launchHint->raise();
}


void MainWindow::Impl::showUpdateFound(const UpdateRelease& release) {
    m_pendingRelease = std::make_unique<UpdateRelease>(release);
    UpdateDialog* dialog = updateDialog();
    dialog->showFound(release);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}


void MainWindow::Impl::startSilentUpdateStage(const UpdateRelease& release) {
    if (m_stagedSeamlessUpdate.isValid() && m_stagedSeamlessUpdate.version == release.version) {
        presentSeamlessUpdatePill(m_stagedSeamlessUpdate);
        return;
    }
    if (!m_silentStageInstaller) {
        m_silentStageInstaller = new UpdateInstaller(q);
        m_silentStageInstaller->setObjectName(QStringLiteral("silentStageInstaller"));
        connect(m_silentStageInstaller, &UpdateInstaller::stagedReady, q,
                [this](const StagedSeamlessUpdate& plan) {
            m_stagedSeamlessUpdate = plan;
            presentSeamlessUpdatePill(plan);
        });
        connect(m_silentStageInstaller, &UpdateInstaller::failed, q,
                [this](const QString& error) {
            if (m_ctx && m_ctx->logger()) {
                m_ctx->logger()->warn(
                    "janus.update",
                    QStringLiteral("Background silent update staging skipped: %1").arg(error));
            }
        });
    }
    if (m_silentStageInstaller->isBusy()) return;
    m_silentStageInstaller->setAllowLocalFilesForTest(m_allowLocalSilentUpdateForTest);
    m_silentStageInstaller->stageForAppDirectory(release, QCoreApplication::applicationDirPath());
}


void MainWindow::Impl::presentSeamlessUpdatePill(const StagedSeamlessUpdate& plan) {
    if (!plan.isValid()) return;
    if (!m_seamlessUpdateBtn) {
        m_seamlessUpdateBtn = new QPushButton(q->statusBar());
        m_seamlessUpdateBtn->setObjectName(QStringLiteral("seamlessUpdatePill"));
        m_seamlessUpdateBtn->setCursor(Qt::PointingHandCursor);
        m_seamlessUpdateBtn->setFlat(true);
        m_seamlessUpdateBtn->setProperty("janusToolFlat", QStringLiteral("accent"));
        connect(m_seamlessUpdateBtn, &QPushButton::clicked, q, [this] {
            requestSeamlessUpdateRestart();
        });
        q->statusBar()->addPermanentWidget(m_seamlessUpdateBtn);
    }
    m_seamlessUpdateBtn->setText(qtTrId("新版本 %1 已就绪 · 重启更新").arg(plan.version));
    m_seamlessUpdateBtn->setToolTip(
        qtTrId("点击立即无感升级并重启；或直接继续使用，关闭软件时将在后台自动静默完成升级"));
    m_seamlessUpdateBtn->setAccessibleName(m_seamlessUpdateBtn->text());
    m_seamlessUpdateBtn->show();
}


void MainWindow::Impl::requestSeamlessUpdateRestart() {
    if (!m_stagedSeamlessUpdate.isValid()) return;
    m_seamlessRelaunchRequested = true;
    q->requestQuit();
    if (!m_quitting) {
        m_seamlessRelaunchRequested = false;
    }
}


void MainWindow::Impl::startUpdateDownload() {
    if (!m_pendingRelease) return;
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!UpdateInstaller::hasUsableSeamlessArtifact(*m_pendingRelease, appDir)) return;
    if (m_stagedSeamlessUpdate.isValid()
        && m_stagedSeamlessUpdate.version == m_pendingRelease->version) {
        if (m_updateDialog) m_updateDialog->close();
        requestSeamlessUpdateRestart();
        return;
    }
    if (!m_launchUpdateInstaller) {
        m_launchUpdateInstaller = new UpdateInstaller(q);
        connect(m_launchUpdateInstaller, &UpdateInstaller::progress, q,
                [this](qint64 received, qint64 total) {
            const int percent = total > 0
                ? int((received * 100) / total) : 0;
            q->statusBar()->showMessage(
                qtTrId("正在下载并校验安装器… %1%").arg(percent));
            if (m_updateDialog) m_updateDialog->showDownloading(received, total);
        });
        connect(m_launchUpdateInstaller, &UpdateInstaller::failed, q,
                [this](const QString& error) {
            if (m_launchUpdateInstallPending) {
                m_launchUpdateInstallPending = false;
                finishUpdateInstall(false);
            }
            if (std::exchange(m_updateDownloadCancelled, false)) {
                q->statusBar()->showMessage(qtTrId("已取消下载"), 4000);
                if (m_updateDialog && m_pendingRelease) m_updateDialog->showFound(*m_pendingRelease);
                return;
            }
            q->statusBar()->showMessage(qtTrId("更新失败：%1").arg(error),
                                     10000);
            // 失败留在面板里(复制详情 / 重试);「后台继续」藏起来的面板重新出来说明。
            UpdateDialog* dialog = updateDialog();
            dialog->showFailed(error, true);
            dialog->show();
            dialog->raise();
        });
        connect(m_launchUpdateInstaller, &UpdateInstaller::ready, q,
                [this](const QString& path) {
            if (!beginUpdateInstall()) {
                if (m_updateDialog) m_updateDialog->showInstallCancelled();
                return;
            }
            m_launchUpdateInstallPending = true;
            q->statusBar()->showMessage(
                qtTrId("签名校验通过，正在启动安装器…"));
            if (m_updateDialog) m_updateDialog->showVerified();
            m_launchUpdateInstaller->launchInstallerAsync(
                path, /*relaunchAfter=*/true, QCoreApplication::applicationDirPath());
        });
        connect(m_launchUpdateInstaller, &UpdateInstaller::launched, q,
                [this] {
            if (m_launchUpdateInstallPending) {
                m_launchUpdateInstallPending = false;
                finishUpdateInstall(true);
            }
        });
    }
    if (m_launchUpdateInstaller->isBusy()) return;
    m_updateDownloadCancelled = false;
    const qint64 totalBytes = (!UpdateInstaller::isInstalledDeployment(appDir)
                               && m_pendingRelease->portable.isPortableUsable())
        ? m_pendingRelease->portable.size
        : m_pendingRelease->installer.size;
    if (m_updateDialog) m_updateDialog->showDownloading(0, totalBytes);
    m_launchUpdateInstaller->stageForAppDirectory(*m_pendingRelease, appDir);
}


void MainWindow::Impl::applyFontScale(int percent) {
    // 基准字号首次记录,避免相对缩放累乘漂移。macOS 72 DPI 下部件字号由全局
    // QSS 的 13px 基准钉死(点字号仅影响非 QSS 绘制路径),缩放契约与 Windows 一致。
    static const qreal kBasePt = []() {
        const qreal pt = QApplication::font().pointSizeF();
        return pt > 0 ? pt : 9.0;
    }();
    QFont f = QApplication::font();
    f.setPointSizeF(kBasePt * percent / 100.0);
    QApplication::setFont(f);
    // 应用级 QSS 的 QWidget{font-size} 会钉死全部部件字号(样式表字体压过
    // setFont,真机实证滑块曾 no-op)——须让主题服务按 config 重生成缩放
    // QSS(设置页/重置路径均先落键再到这里;启动路径键本就已持久化)。
    // 具体类内聚在 ui 模块,测试注册的 Fake 主题 cast 落空则只走 setFont。
    if (m_ctx && m_ctx->services()) {
        if (auto* theme = dynamic_cast<ThemeService*>(
                m_ctx->services()->get<janus::plugin::IThemeService>()))
            theme->apply();
    }
}


// ---- 片U1:全局编辑撤销/重做 ----
// 撤销/重做经 m_view->setImage 直写显示帧(不走 applyImage,不污染栈);
// isOpen 守卫:文档被关闭/删除后残留历史不得回写到无文档视图。

void MainWindow::onEditUndo() {
    d->moveEditorHistory(false);
}


void MainWindow::onEditRedo() {
    d->moveEditorHistory(true);
}


bool MainWindow::Impl::moveEditorHistory(bool redo) {
    if (m_editorSourceChanging || m_editPromptActive || m_saveInProgress) return false;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_view) return false;
    const auto request = redo ? m_editorSession->prepareRedo(doc->stateRevision())
                              : m_editorSession->prepareUndo(doc->stateRevision());
    if (!request.isValid()) return false;
    const QPointer<MainWindow> self(q);
    const bool previous = std::exchange(m_editorSourceChanging, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto presenting = qScopeGuard([self, previous] {
        if (self) {
            self->d->m_editorSourceChanging = previous;
            self->d->updatePixelResidency();
        }
    });
    const auto restored = request.snapshot().image.isNull()
        ? restorePixelLease(q, currentFileName(), [request](const std::atomic_bool* cancel) { return request.restore(cancel); })
        : std::optional<core::EditorStateResult>(request.restore());
    if (!self || !restored) return false;
    auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
    if (currentDoc != doc || !currentDoc || !currentDoc->isOpen()
        || !m_editorSession->commitHistoryMove(*restored, currentDoc->stateRevision())) return false;
    const QImage image = restored->image();
    if (m_editHistory) m_editHistory->setCurrentState(currentEditorStateId());
    invalidateApngCandidate();
    m_view->setImage(image);
    refreshUndoActions();
    updateStatus();
    return true;
}


bool MainWindow::Impl::applyEditorImage(const QImage& image, const janus::core::EditorVersion& expected,
                                  const janus::core::EditStep* step) {
    if (m_editorSourceChanging || m_editPromptActive || m_saveInProgress) return false;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const quint64 before = currentEditorStateId();
    if (!doc || !doc->isOpen() || !m_view
        || !m_editorSession->tryApply(image, expected, doc->stateRevision())) return false;
    const QScopedValueRollback presenting(m_editorSourceChanging, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    if (m_editHistory) {   // B7-T4:新状态 = 上一状态的步骤 + 这一步
        janus::core::EditStep added = step ? *step : janus::core::EditStep{};
        if (!step) {
            added.kind = janus::core::EditStep::Kind::Raster;
            added.title = qtTrId("编辑");
        }
        QVector<janus::core::EditStep> steps = m_editHistory->stepsFor(before);
        steps.append(added);
        QHash<QUuid, QImage> pixels;
        if (added.kind == janus::core::EditStep::Kind::Raster) pixels.insert(added.id, image);
        m_editHistory->recordState(currentEditorStateId(), steps, pixels);
    }
    invalidateApngCandidate();
    m_view->setImage(image);
    refreshUndoActions();
    updateStatus();
    return true;
}


quint64 MainWindow::Impl::currentEditorStateId() const {
    return m_editorSession ? m_editorSession->storageStats().currentStateId : 0;
}


void MainWindow::Impl::restoreEditRecord(const janus::core::EditRecord& record, bool userRequested) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !m_editHistory || record.isEmpty()) return;
    const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
    if (!snapshot.isValid() || snapshot.animated || snapshot.image.isNull()) return;
    const int count = int(record.steps.size());
    const bool autoRestore = userRequested || !m_ctx->config()
        || m_ctx->config()->get(QStringLiteral("edit/autoRestore"), true).toBool();
    if (!snapshot.fullResolution || !autoRestore) {
        // 超大图打开时只解了预览(要先完整解码原图才能重算),或关了自动套用:点「恢复」再做。
        m_editToastRestores = true;
        if (auto* toast = ensureEditRecordToast()) {
            toast->popup(count > 0 ? qtTrId("这张图有上次的 %1 步编辑").arg(count)
                                   : qtTrId("这张 RAW 有上次的显影参数"),
                         qtTrId("恢复"));
        }
        return;
    }
    // B7-T5:RAW 显影过:先按参数显影出底图,再把步骤叠上去。
    if (!record.source.isEmpty() && janus::core::isRawPath(doc->currentPath())) {
        developDocument(janus::core::RawDevelopParams::fromMap(record.source), record.steps, true);
        return;
    }
    if (record.steps.isEmpty()) return;
    if (m_editRestoreCancel) m_editRestoreCancel->store(true);
    m_editRestoreCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_editRestoreCancel;
    const auto context = m_editHistory->renderContext();
    const auto steps = record.steps;
    const QImage input = snapshot.image;
    const auto version = snapshot.version;
    auto* watcher = new QFutureWatcher<EditRenderResult>(q);
    connect(watcher, &QFutureWatcher<EditRenderResult>::finished, q, [this, watcher, cancel, steps, version, count] {
        watcher->deleteLater();
        const EditRenderResult rendered = watcher->result();
        const QImage result = rendered.image;
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (cancel->load() || result.isNull() || !currentDoc || !currentDoc->isOpen()
            || m_editorSourceChanging || m_editPromptActive || m_saveInProgress
            || !m_editorSession->tryApply(result, version, currentDoc->stateRevision()))
            return;   // 换图了、用户已经动手编辑了,或重算被取消:不再套用
        const QScopedValueRollback presenting(m_editorSourceChanging, true);
        m_editHistory->recordState(currentEditorStateId(), steps);
        m_editHistory->storeOutputs(steps, rendered.from, rendered.outputs);
        invalidateApngCandidate();
        m_view->setImage(result);
        refreshUndoActions();
        updateStatus();
        m_editToastRestores = false;
        if (auto* toast = ensureEditRecordToast())
            toast->popup(qtTrId("重新打开后，上次的 %1 步编辑仍可调整").arg(count), qtTrId("查看编辑记录"));
    });
    watcher->setFuture(QtConcurrent::run([context, steps, input, cancel] {
        EditRenderResult r;
        r.image = context.run(steps, 0, input, cancel.get(), nullptr, &r.outputs);
        return r;
    }));
}


void MainWindow::Impl::refreshRawDevelopAction() {
    if (!m_rawDevelopAct) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool raw = doc && doc->isOpen() && janus::core::isRawPath(doc->currentPath())
        && m_editorSession->recoverableSnapshot(doc->stateRevision()).isValid();
    m_rawDevelopAct->setEnabled(raw && !m_developCancel);
}


void MainWindow::Impl::onRawDevelop() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_editHistory || !janus::core::isRawPath(doc->currentPath())) return;
    const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
    if (!snapshot.isValid() || snapshot.image.isNull()) return;
    const auto params = janus::core::RawDevelopParams::fromMap(m_editHistory->source());
    // 显影过的底图就是全尺寸;没显影过时只知道内嵌预览的尺寸,全尺寸在对话框解码后才确定。
    const QImage original = editorOriginalImage();
    RawDevelopDialog dlg(doc->currentPath(), original.isNull() ? snapshot.image : original,
                         original.isNull() ? snapshot.image.size() : original.size(), params, q);
    if (dlg.exec() != QDialog::Accepted) return;
    developDocument(dlg.params(), m_editHistory->currentSteps(), false);
}


void MainWindow::Impl::developDocument(const janus::core::RawDevelopParams& params,
                                 const QVector<janus::core::EditStep>& steps, bool fromRecord) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_editHistory) return;
    const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
    if (!snapshot.isValid()) return;
    if (m_developCancel) m_developCancel->store(true);
    m_developCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_developCancel;
    auto progress = std::make_shared<std::atomic_int>(0);
    const QString path = doc->currentPath();
    const QSize oldSize = editorOriginalImage().size();
    // 显影过的底图都是全尺寸,在它上面做的编辑换参数后照样能叠;没显影过时的编辑叠在内嵌预览上,
    // 只有尺寸碰巧一样才能保留。
    const bool stepsFit = !m_editHistory->source().isEmpty();
    const auto version = snapshot.version;
    const auto context = m_editHistory->renderContext();
    refreshRawDevelopAction();
    auto* poll = new QTimer(q);
    connect(poll, &QTimer::timeout, q, [this, progress] {
        q->statusBar()->showMessage(qtTrId("正在显影 RAW… %1%").arg(progress->load() / 10), 1000);
    });
    poll->start(200);
    struct Developed { QImage base; EditRenderResult rendered; };
    auto* watcher = new QFutureWatcher<Developed>(q);
    connect(watcher, &QFutureWatcher<Developed>::finished, q,
            [this, watcher, poll, cancel, params, steps, fromRecord, oldSize, stepsFit, version] {
        watcher->deleteLater();
        poll->deleteLater();
        if (m_developCancel == cancel) m_developCancel.reset();
        refreshRawDevelopAction();
        const Developed done = watcher->result();
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (cancel->load() || !currentDoc || !currentDoc->isOpen()) return;
        if (done.base.isNull()) {
            q->statusBar()->showMessage(qtTrId("这张 RAW 无法按参数显影"), 5000);
            return;
        }
        QVector<janus::core::EditStep> kept = steps;
        if (!kept.isEmpty() && !stepsFit && done.base.size() != oldSize) {
            if (!fromRecord
                && QMessageBox::question(q, qtTrId("RAW 显影"),
                       qtTrId("已有的 %1 步编辑是在内嵌预览上做的，显影后换成全尺寸，这些编辑会清除。").arg(kept.size()),
                       QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Ok) != QMessageBox::Ok)
                return;
            kept.clear();
        }
        if (m_editorSourceChanging || m_editPromptActive || m_saveInProgress
            || !m_editorSession->rebase(done.base, version, currentDoc->stateRevision())) {
            q->statusBar()->showMessage(qtTrId("图片已经变了，这次显影没有套用"), 5000);
            return;
        }
        const QScopedValueRollback presenting(m_editorSourceChanging, true);
        m_editHistory->rebased(currentEditorStateId(), params.isDefault() ? QVariantMap() : params.toMap(), {});
        QImage shown = done.base;
        if (!kept.isEmpty() && !done.rendered.image.isNull()) {
            const auto baseVersion = m_editorSession->version();
            if (m_editorSession->tryApply(done.rendered.image, baseVersion, currentDoc->stateRevision())) {
                m_editHistory->recordState(currentEditorStateId(), kept);
                m_editHistory->storeOutputs(kept, done.rendered.from, done.rendered.outputs);
                shown = done.rendered.image;
            }
        }
        invalidateApngCandidate();
        if (m_view) {
            m_view->captureReplaceState();
            m_view->setImage(shown);
            m_view->restoreReplaceState();
        }
        refreshUndoActions();
        updateStatus();
        q->statusBar()->showMessage(qtTrId("RAW 显影完成"), 3000);
        if (fromRecord) {
            m_editToastRestores = false;
            if (auto* toast = ensureEditRecordToast())
                toast->popup(qtTrId("已按上次的参数显影"), qtTrId("查看编辑记录"));
        }
    });
    // 步骤在同一个后台任务里叠:尺寸不变时直接得到最终图,省一次往返。
    watcher->setFuture(QtConcurrent::run([path, params, cancel, progress, context, steps, oldSize, stepsFit] {
        Developed out;
        out.base = janus::core::decodeRaw(path, params, false, cancel.get(), progress.get());
        if (!out.base.isNull()) out.base = janus::core::developDecoded(out.base, params, 1.0, cancel.get());
        if (!out.base.isNull() && !steps.isEmpty() && (stepsFit || out.base.size() == oldSize))
            out.rendered.image = context.run(steps, 0, out.base, cancel.get(), nullptr, &out.rendered.outputs);
        return out;
    }));
}


void MainWindow::Impl::showEditHistoryPanel(bool show) {
    if (show && !m_editPanel && m_view) {
        m_editPanel = new EditHistoryPanel(m_view->viewport());
        connect(m_editPanel, &EditHistoryPanel::closeRequested, q, [this] { showEditHistoryPanel(false); });
        connect(m_editPanel, &EditHistoryPanel::adjustRequested, q, [this](int arg) { adjustEditStep(arg); });
        connect(m_editPanel, &EditHistoryPanel::toggleRequested, q, [this](int arg) { toggleEditStep(arg); });
        connect(m_editPanel, &EditHistoryPanel::deleteRequested, q, [this](int arg) { deleteEditStep(arg); });
        connect(m_editPanel, &EditHistoryPanel::revertRequested, q, [this] {
            if (m_editHistory && !m_editHistory->currentSteps().isEmpty()) commitEditSteps({});
        });
    }
    if (m_editPanelAct && m_editPanelAct->isChecked() != show) {
        const QSignalBlocker block(m_editPanelAct);
        m_editPanelAct->setChecked(show);
    }
    if (!m_editPanel) return;
    m_editPanel->setVisible(show);
    if (show) {
        refreshEditHistoryPanel();
        placeEditHistoryPanel();
        m_editPanel->raise();
    }
}


void MainWindow::Impl::refreshEditHistoryPanel() {
    if (!m_editPanel || !m_editPanel->isVisible() || !m_editHistory) return;
    const auto steps = m_editHistory->currentSteps();
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QString name = doc && doc->isOpen() ? QFileInfo(doc->currentPath()).fileName() : QString();
    m_editPanel->setSteps(steps, name,
        [this, steps](int i) {
            const auto* op = m_editHistory->operation(steps.at(i).opId);
            return steps.at(i).kind == janus::core::EditStep::Kind::Parametric && op && op->canEdit();
        },
        [this, steps](int i) {
            return steps.at(i).kind == janus::core::EditStep::Kind::Parametric
                && m_editHistory->operation(steps.at(i).opId) == nullptr;
        });
}


void MainWindow::Impl::placeEditHistoryPanel() {
    if (!m_editPanel || !m_view) return;
    const QRect vp = m_view->viewport()->rect();
    const int w = qMin(vp.width(), qRound(q->fontMetrics().height() * 19.0));   // 设计 340 px @ 13 px 字号
    m_editPanel->setGeometry(vp.right() + 1 - w, 0, w, vp.height());
}


QImage MainWindow::Impl::editorOriginalImage() const {
    QImage original = m_editorSession->originalImage();
    if (original.isNull()) {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (doc) original = m_editorSession->originalSnapshot(doc->stateRevision()).materialize().image;
    }
    return original;
}


bool MainWindow::Impl::confirmDropRasterSteps(const QVector<janus::core::EditStep>& steps, int index) {
    QStringList names;
    for (int i = index + 1; i < steps.size(); ++i)
        if (steps.at(i).kind == janus::core::EditStep::Kind::Raster) names << steps.at(i).title;
    if (names.isEmpty()) return true;
    // 决策 3:后面的像素步骤是按旧输入算的,不能原样叠上去;确认后丢弃,撤销可找回。
    return QMessageBox::question(q, qtTrId("编辑记录"),
               qtTrId("改动第 %1 步会丢弃之后的 %2 个像素级步骤（%3）。可以用撤销找回。")
                   .arg(index + 1).arg(names.size()).arg(names.join(QStringLiteral("、"))),
               QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Ok) == QMessageBox::Ok;
}


namespace {
QVector<janus::core::EditStep> withoutRasterAfter(QVector<janus::core::EditStep> steps, int index) {
    for (int i = steps.size() - 1; i > index; --i)
        if (steps.at(i).kind == janus::core::EditStep::Kind::Raster) steps.removeAt(i);
    return steps;
}
}  // namespace


void MainWindow::Impl::adjustEditStep(int index) {
    if (!m_editHistory) return;
    const auto steps = m_editHistory->currentSteps();
    if (index < 0 || index >= steps.size()) return;
    const janus::core::EditStep step = steps.at(index);
    const IEditOperation* op = m_editHistory->operation(step.opId);
    if (step.kind != janus::core::EditStep::Kind::Parametric || !op) return;
    if (!confirmDropRasterSteps(steps, index)) return;
    // 这一步的输入 = 原图走完前面的步骤;工具按它打开,带出这一步的参数。
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto prefix = steps.mid(0, index);
    const auto start = m_editHistory->cachedStart(prefix, editorOriginalImage());
    QVector<QImage> outputs;
    const QImage input = start.from >= prefix.size()
        ? start.input
        : m_editHistory->renderContext().run(prefix, start.from, start.input, nullptr, nullptr, &outputs);
    m_editHistory->storeOutputs(prefix, start.from, outputs);
    QApplication::restoreOverrideCursor();
    if (input.isNull()) return;
    QVariantMap params = step.params;
    if (step.opVersion != op->version()) params = op->upgrade(params, step.opVersion);
    const auto version = m_editorSession->version();
    op->edit(input, params, q, [this, steps, index, op, version](const QVariantMap& changed) {
        if (m_editorSession->version() != version) return;   // 编辑期间图换了
        auto next = withoutRasterAfter(steps, index);
        next[index].params = changed;
        next[index].opVersion = op->version();
        next[index].title = op->titleFor(changed);
        next[index].detail = op->summarize(changed);
        commitEditSteps(next);
    });
}


void MainWindow::Impl::toggleEditStep(int index) {
    if (!m_editHistory) return;
    const auto steps = m_editHistory->currentSteps();
    if (index < 0 || index >= steps.size() || !confirmDropRasterSteps(steps, index)) return;
    auto next = withoutRasterAfter(steps, index);
    next[index].enabled = !next[index].enabled;
    commitEditSteps(next);
}


void MainWindow::Impl::deleteEditStep(int index) {
    if (!m_editHistory) return;
    const auto steps = m_editHistory->currentSteps();
    if (index < 0 || index >= steps.size() || !confirmDropRasterSteps(steps, index)) return;
    auto next = withoutRasterAfter(steps, index);
    next.removeAt(index);
    commitEditSteps(next);
}


void MainWindow::Impl::commitEditSteps(const QVector<janus::core::EditStep>& steps) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_editHistory) return;
    const auto start = m_editHistory->cachedStart(steps, editorOriginalImage());
    if (start.input.isNull()) return;
    if (m_editRestoreCancel) m_editRestoreCancel->store(true);
    m_editRestoreCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_editRestoreCancel;
    const auto context = m_editHistory->renderContext();
    const auto version = m_editorSession->version();
    QApplication::setOverrideCursor(Qt::BusyCursor);
    auto* watcher = new QFutureWatcher<EditRenderResult>(q);
    connect(watcher, &QFutureWatcher<EditRenderResult>::finished, q, [this, watcher, cancel, steps, version] {
        watcher->deleteLater();
        QApplication::restoreOverrideCursor();
        const EditRenderResult rendered = watcher->result();
        const QImage result = rendered.image;
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (cancel->load() || result.isNull() || !currentDoc || !currentDoc->isOpen()
            || m_editorSourceChanging || m_editPromptActive || m_saveInProgress
            || !m_editorSession->tryApply(result, version, currentDoc->stateRevision()))
            return;
        const QScopedValueRollback presenting(m_editorSourceChanging, true);
        m_editHistory->recordState(currentEditorStateId(), steps);
        m_editHistory->storeOutputs(steps, rendered.from, rendered.outputs);
        invalidateApngCandidate();
        m_view->setImage(result);
        refreshUndoActions();
        updateStatus();
    });
    // 从缓存里能命中的最长前缀接着算(改第 k 步只重算 k 之后;像素步骤直接换成它存下的结果)。
    watcher->setFuture(QtConcurrent::run([context, steps, start, cancel] {
        EditRenderResult r;
        r.from = start.from;
        r.image = start.from >= steps.size()
            ? start.input
            : context.run(steps, start.from, start.input, cancel.get(), nullptr, &r.outputs);
        return r;
    }));
}


void MainWindow::Impl::noteSavedTo(const QString& path) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!m_editHistory || !doc) return;
    const QFileInfo target(path), source(doc->currentPath());
    if (target.canonicalFilePath().isEmpty()
        || target.canonicalFilePath().compare(source.canonicalFilePath(), Qt::CaseInsensitive) != 0)
        return;
    m_editHistory->resetAfterOverwrite(currentEditorStateId());   // 新内容就是新的原图
}


void MainWindow::Impl::refreshUndoActions() {
    q->setWindowModified(m_editorSession->isModified());
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool ready = doc && m_editorSession->recoverableSnapshot(doc->stateRevision()).isValid();
    if (m_undoAct) m_undoAct->setEnabled(ready && m_editorSession->canUndo());
    if (m_redoAct) m_redoAct->setEnabled(ready && m_editorSession->canRedo());
    refreshBeforeAfterAction();   // 片F5:对比可用性随编辑历史/文档态同步联动
    refreshRawDevelopAction();
    refreshQuickEditActions();
    refreshDailyActions();
    updatePixelResidency();
    if (m_tabModel) {
        const bool unpersistedDirty = m_editorSession && m_editorSession->isModified()
            && !(m_editHistory && m_editHistory->persisting());
        auto& active = m_tabModel->activeTab();
        if (active.dirty != unpersistedDirty) {
            active.dirty = unpersistedDirty;
            syncTabBarUi();
        }
    }
}


// 片F5(P24):前后对比开关。开=取撤销栈基态(打开时原图)喂入看图画布并启用叠加;
// 关=停用。可用性由 refreshBeforeAfterAction 把关(此槽仅在动作可用时才可能触发,
// 但仍守卫基态非空,避免竞态下喂空图)。
void MainWindow::onBeforeAfterToggled(bool on) {
    if (!d->m_view) return;
    if (on) {
        auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
        if (d->m_editorSourceChanging || !doc || !doc->isOpen()) {
            const QSignalBlocker block(d->m_beforeAfterAct);
            if (d->m_beforeAfterAct) d->m_beforeAfterAct->setChecked(d->m_view->compareEnabled());
            return;
        }
        const auto snapshot = d->m_editorSession->originalSnapshot(doc->stateRevision());
        const QPointer<MainWindow> self(this);
        const bool previous = std::exchange(d->m_editorSourceChanging, true);
        if (d->m_pixelResidency) d->m_pixelResidency->cancel();
        const auto presenting = qScopeGuard([self, previous] {
            if (self) {
                self->d->m_editorSourceChanging = previous;
                self->d->updatePixelResidency();
            }
        });
        const auto restored = snapshot.image.isNull()
            ? restorePixelLease(this, d->currentFileName(), [snapshot](const std::atomic_bool* cancel) { return snapshot.materialize(cancel); })
            : std::optional<core::ExactImageBacking::ImageResult>(snapshot.materialize());
        if (!self) return;
        auto* currentDoc = d->m_ctx ? d->m_ctx->document() : nullptr;
        const bool current = currentDoc == doc && currentDoc && currentDoc->isOpen()
            && d->m_beforeAfterAct && d->m_beforeAfterAct->isChecked()
            && d->m_editorSession->isCurrent(snapshot.version, currentDoc->stateRevision())
            && d->m_editorSession->originalSnapshot(currentDoc->stateRevision()).stateId == snapshot.stateId;
        const QImage before = current && restored && restored->succeeded() ? restored->image : QImage{};
        if (before.isNull()) {
            QSignalBlocker block(d->m_beforeAfterAct);
            if (d->m_beforeAfterAct) d->m_beforeAfterAct->setChecked(false);
            d->m_view->setCompareEnabled(false);
            d->m_view->setCompareBefore({});
            return;
        }
        d->m_view->setCompareBefore(before);
        d->m_view->setCompareEnabled(true);
    } else {
        d->m_view->setCompareEnabled(false);
        d->m_view->setCompareBefore({});
    }
}


// 可用 = 有可撤销的编辑历史(游标>0 ⟺ 当前帧≠基态) 且 开图原帧仍在栈底(未被预算逐出,
// 否则拿不到真原图) 且 文档打开。不可用且当前处于对比态时静默退出(撤到底/换图/关文档/
// 原图逐出),并释放看图画布持有的原图缓存。
void MainWindow::Impl::refreshBeforeAfterAction() {
    if (!m_beforeAfterAct) return;
    const bool avail = m_editorSession->canUndo()
                       && m_editorSession->originalAvailable()
                       && m_ctx && m_ctx->document() && m_ctx->document()->isOpen();
    m_beforeAfterAct->setEnabled(avail);
    if (!avail && (m_beforeAfterAct->isChecked() ||
                   (m_view && m_view->compareEnabled()))) {
        QSignalBlocker block(m_beforeAfterAct);
        m_beforeAfterAct->setChecked(false);
        if (m_view) {
            m_view->setCompareEnabled(false);
            m_view->setCompareBefore(QImage());   // 释放旧图,避免跨图残留
        }
    }
}


void MainWindow::onActionAbout() {
    // B1-04 关于页:品牌页对话框。版本行取 applicationVersion(与更新检查同源),
    // 内核行取运行时 Qt 版本;许可文件在发行包根目录(开发构建没有则置灰)。
    AboutInfo info;
    info.version = QCoreApplication::applicationVersion();
    QString arch = QSysInfo::buildCpuArchitecture();
    if (arch == QLatin1String("x86_64")) arch = QStringLiteral("x64");
    const std::string hostName = UiShellRegistry::shellCapabilities().hostPlatformName;
    info.platform = hostName.empty()
        ? arch
        : QStringLiteral("%1 %2").arg(QString::fromUtf8(hostName.data(), qsizetype(hostName.size())), arch);
    //
    info.qtVersion = QString::fromLatin1(qVersion());
    if (d->m_pluginManager) {
        const auto entries = d->m_pluginManager->entries();
        info.pluginsScanned = int(entries.size());
        info.pluginsEnabled = int(std::count_if(entries.cbegin(), entries.cend(),
            [](const janus::plugin::PluginEntry& e) { return e.enabled; }));
    }
    info.licenseDir = QCoreApplication::applicationDirPath();
    auto* dialog = new AboutDialog(info, d->chromeThemeMode(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &AboutDialog::checkUpdatesRequested, this, [this, dialog] {
        dialog->close();
        onManualUpdateCheck();   // B11-04:在线更新面板(检查中 → 最新 / 发现新版本 / 失败)
    });
    dialog->open();
}


void MainWindow::onDiagnostics() {
    int scanned = -1;
    int enabled = 0;
    if (d->m_pluginManager) {
        const auto entries = d->m_pluginManager->entries();
        scanned = int(entries.size());
        enabled = int(std::count_if(entries.cbegin(), entries.cend(),
            [](const janus::plugin::PluginEntry& e) { return e.enabled; }));
    }
    // 修复走设置页「文件关联」同一条注册函数:保留原来关联的扩展名,只换程序路径。
    auto reregister = [](const QStringList& exts, const QString& exePath) {
        return fileassoc::registerFileAssociations(exts, fileassoc::allFormats(), exePath);
    };
    auto* dialog = new DiagnosticsDialog(collectDiagnosticsInfo(scanned, enabled), reregister,
                                         d->chromeThemeMode(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}


void MainWindow::onPluginManager() { d->openInfoManager(2); }


void MainWindow::onPluginHub() {
    if (d->m_pluginHub) { d->m_pluginHub->raise(); d->m_pluginHub->activateWindow(); return; }
    d->m_pluginHub = new PluginHubWindow(d->m_pluginManager, this, d->m_ctx ? d->m_ctx->config() : nullptr);
    d->m_pluginHub->setAttribute(Qt::WA_DeleteOnClose);
    connect(d->m_pluginHub, &PluginHubWindow::restartRequested, this, &MainWindow::requestRestart,
            Qt::QueuedConnection);
    connect(d->m_pluginHub, &QObject::destroyed, this, [this] { d->m_pluginHub = nullptr; });
    d->m_pluginHub->show();
}


void MainWindow::Impl::applyMemoryBudgetFromConfig() {
    if (!m_ctx || !m_ctx->config() || !m_ctx->document()) return;
    const int mb = m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt();
    const int mp = m_ctx->config()->get(QStringLiteral("memory/maxFrameMP"), 32).toInt();
    // 16d:单帧上限按最深工作位深换算(RGBA64 8B/px)——原 4B/px 会让
    // 32MP 的 16-bit 帧(约 256MB)超限不缓存,预读/切图劣化(设计阻断项 3);
    // 8-bit 帧等效上限放宽一倍,总预算 maxBytes 仍封顶,无害。
    m_ctx->document()->setCacheBudget(
        qint64(mb) * 1048576, qint64(mp) * janus::core::kFrameBudgetBytesPerMegapixel);
    if (m_pixelResidency && m_pixelResidencyUsesConfigBudget)
        m_pixelResidency->setActiveResidentBudgetBytes(defaultActiveResidentBudgetBytes());
    // A6:解码线程数(当前图+预读并发)。启动读定,设置改键后重启生效。
    m_ctx->document()->setDecodeThreads(
        qBound(1, m_ctx->config()->get(QStringLiteral("perf/decodeThreads"), 2).toInt(), 8));
}


void MainWindow::onSettings() { openSettingsPage(QString()); }


void MainWindow::openSettingsPage(const QString& pageTitle) {
    if (!d->m_ctx) return;
    SettingsDialog dlg(d->m_ctx, this);
    dlg.setUpdateInstallCallbacks([this] { return d->beginUpdateInstall(); },
                                  [this](bool launched) { d->finishUpdateInstall(launched); });
    // 注入看图窗视图态初值
    const int size = d->thumbnailSize();
    const bool hud = d->m_hudAct ? d->m_hudAct->isChecked() : false;
    const bool strip = d->m_thumbDock ? d->m_thumbDock->isVisible() : true;
    dlg.setViewerState(size, hud, strip);
    // 片9:缩略图内存查询注入(用量条第二段;模型缺席=0)。
    dlg.setThumbnailUsageProvider([this]() -> qint64 {
        return d->m_thumbModel ? d->m_thumbModel->approxMemoryBytes() : 0;
    });
    // 视图态变更即时应用(各自既有路径已负责持久化)
    connect(&dlg, &SettingsDialog::thumbnailSizeChanged, this, [this](int px){ d->setThumbnailSize(px); });
    connect(&dlg, &SettingsDialog::hudDefaultChanged, this, [this](bool on){
        if (d->m_hudAct) d->m_hudAct->setChecked(on);   // 触发 onHudToggled → 应用 + 写 ui/hudEnabled
    });
    connect(&dlg, &SettingsDialog::thumbStripVisibleChanged, this, [this](bool v){
        if (d->m_thumbDock) d->m_thumbDock->setVisible(v);   // visibilityChanged → 写 ui/thumbStripVisible
    });
    // 片2:缩略图栏位置(对话框已写 config;重停靠触发 dockLocationChanged
    // 幂等回写同值)+ 透明棋盘格即时应用。
    connect(&dlg, &SettingsDialog::thumbStripAreaChanged, this,
            [this](Qt::DockWidgetArea area) {
        if (d->m_thumbDock) addDockWidget(area, d->m_thumbDock);
    });
    connect(&dlg, &SettingsDialog::checkerboardChanged, this, [this](bool on) {
        if (d->m_view) d->m_view->setCheckerboardEnabled(on);
    });
    connect(&dlg, &SettingsDialog::displayColorChanged, this, [this] {
        d->applyDisplayColorConfig();
    });
    // F14 片6:ui/tray/* 变更转发给 app 装配层(applyTrayConfig:qOLWC/
    // 图标显隐/热键注销重注)。
    connect(&dlg, &SettingsDialog::trayConfigChanged, this,
            &MainWindow::trayConfigChanged);
    // F35 片5:手势配置/映射变更即时应用(装配就在本窗,直接重读)。
    connect(&dlg, &SettingsDialog::gestureConfigChanged, this,
            [this] { d->applyGestureConfig(); });
    // P25 扩容项即时应用(config 写入由对话框完成)。
    connect(&dlg, &SettingsDialog::fontScalePercentChanged, this,
            [this](int percent) { d->applyFontScale(percent); });
    if (!pageTitle.isEmpty()) dlg.showPage(pageTitle);   // F34 片4:定页直达
    connect(&dlg, &SettingsDialog::statusBarVisibleChanged, this,
            [this](bool on) { statusBar()->setVisible(on); });
    // F34 片3(复核修正 M1):toast 暂存,设置窗(模态)关闭后再显示——
    // 交接期间主窗被模态框/前台系统设置遮挡,立即计时的消息用户看不到。
    QString pendingToast;
    connect(&dlg, &SettingsDialog::statusToastRequested, this,
            [&pendingToast](const QString& msg) { pendingToast = msg; });
    // 「立即重启」:先合上设置窗(模态循环里不走退出流程),回到事件循环再重启。
    bool restartAfter = false;
    connect(&dlg, &SettingsDialog::restartRequested, this, [&restartAfter, &dlg] {
        restartAfter = true;
        dlg.accept();
    });
    connect(&dlg, &SettingsDialog::wheelNavigatesChanged, this, [this](bool nav) {
        if (d->m_view) d->m_view->setWheelNavigatesImages(nav);
    });
    connect(&dlg, &SettingsDialog::wrapAroundChanged, this,
            [this](bool wrap) { d->m_wrapAround = wrap; });
    connect(&dlg, &SettingsDialog::lockZoomChanged, this, [this](bool on) {
        if (d->m_view) d->m_view->setLockZoom(on);
    });
    connect(&dlg, &SettingsDialog::lockPanChanged, this, [this](bool on) {
        if (d->m_view) d->m_view->setLockPan(on);
    });
    connect(&dlg, &SettingsDialog::upscaleSmallChanged, this, [this](bool on) {
        if (d->m_view) d->m_view->setUpscaleSmallFit(on);
    });
    connect(&dlg, &SettingsDialog::perImageViewChanged, this, [this](bool on) {
        if (d->m_view) d->m_view->setViewMemoryEnabled(on);
    });
    // B10-02 使用模式:换模式走同一入口(工具栏重建);各模式布局回出厂由这里重读。
    connect(&dlg, &SettingsDialog::usageModeChangeRequested, this, [this](const QString& id) {
        if (const auto mode = usageModeFromConfigId(id)) d->setUsageMode(*mode);
        else d->setCustomUsageMode(id);
    });
    connect(&dlg, &SettingsDialog::modeLayoutsResetRequested, this, [this] {
        d->m_dailyToolbarLayout = DailyToolbarLayoutModel::defaults();
        if (d->m_customModeId.isEmpty()) d->rebuildQuickBar();
    });
    // B10-08:快捷键页「常用快捷键」读当前真实绑定(只读;改在管理器里)。
    {
        QList<QPair<QString, QString>> common;
        QList<QAction*> actions{d->m_paletteAct};
        for (const char* key : {"saveCopy", "open", "history", "fullscreen", "slideshow", "find"})
            actions << d->m_dailyActions.value(QLatin1String(key));
        for (auto it = d->m_commandActions.constBegin(); it != d->m_commandActions.constEnd(); ++it)
            if (it.key().startsWith(QLatin1String("com.janus.screenshot"))
                || it.key().startsWith(QLatin1String("com.janus.favorites")))
                actions << it.value();
        for (QAction* action : std::as_const(actions)) {
            if (!action || action->shortcut().isEmpty()) continue;
            const QPair<QString, QString> item{cleanCommandTitle(action->text()),
                                               action->shortcut().toString(QKeySequence::NativeText)};
            if (!common.contains(item)) common << item;
            if (common.size() >= 6) break;
        }
        dlg.setCommonShortcuts(common);
    }
    dlg.setPaletteSearchAvailable(true);
    dlg.setCommandHint([this](const QString& q) { return d->settingsCommandHint(q); });
    dlg.exec();
    if (restartAfter) {
        QTimer::singleShot(0, this, &MainWindow::requestRestart);
        return;
    }
    // 复核修正 M1:用户合上设置窗才开始计时,消息可见(状态栏隐藏时
    // showMessage 无害静默)。
    if (!pendingToast.isEmpty()) statusBar()->showMessage(pendingToast, 8000);
    // B10-10:设置里搜不到、转去「全部功能」接着搜。
    // 下一轮事件再开:模态窗关闭后的焦点归还会把刚弹出的面板当成失焦关掉。
    if (const QString query = dlg.paletteQuery(); !query.isEmpty())
        QTimer::singleShot(0, this, [this, query] { showCommandPalette(query); });
}


// F34 片4:首运行默认查看器引导。仅 app 入口在 show 后调用一次:
// 「不再提示」优先彻底静默(连探测标记都不写,用户清掉后引导可恢复)。
// 复核修正 M1:firstRunProbeDone 不在调度时消耗——2s 内关窗(定时器随
// 窗销毁取消)或状态栏不可见时机会保留,下次启动再试;标记只在探测
// 实际执行且提示渠道可见后落盘。调度防重走内存位,回调复查延迟期间
// 可能更新的 dismissed。
void MainWindow::scheduleAssocOnboardingHint() {
    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    if (!cfg) return;
    // F14 片6(三审中2):TrayStart 驻留期不做首运行引导(探测+状态栏提示
    // 无人看见还烧一次 COM)——挂起,首次呼出补跑。
    if (d->m_startupIntent == StartupIntent::TrayStart && d->m_resident) {
        d->m_deferredLaunchChecks = true;
        return;
    }
    if (d->m_assocHintScheduled) return;   // 本窗已排过,防重复调度
    if (!fileassoc::shouldOfferOnboarding(
            cfg->get(QStringLiteral("ui/assoc/onboardDismissed"), false)
                .toBool(),
            cfg->get(QStringLiteral("ui/assoc/firstRunProbeDone"), false)
                .toBool()))
        return;
    d->m_assocHintScheduled = true;
    QTimer::singleShot(2000, this, [this]() {
        auto* c = d->m_ctx ? d->m_ctx->config() : nullptr;
        if (!c) return;
        // 延迟期间可能已在设置窗点了「不再提示」:复查,不消耗机会。
        if (c->get(QStringLiteral("ui/assoc/onboardDismissed"), false)
                .toBool())
            return;
        // 复查一次性标记(确认轮):并存窗口/多进程重叠排定时,先到的
        // 回调已消耗机会,后到者静默退出,防重复探测与重复提示。最坏
        // 竞态残余是一条重复的瞬态状态栏消息,不值得跨进程互斥。
        if (c->get(QStringLiteral("ui/assoc/firstRunProbeDone"), false)
                .toBool())
            return;
        // 提示渠道不可见(状态栏被关/窗未显示)→ 机会保留,下次再试。
        if (!statusBar()->isVisible()) return;
        const fileassoc::AssocSummary s = fileassoc::computeAssocSummary(
            QStringList{}, [](const QString& e) {
                return fileassoc::DefaultAppProbe().isDefaultFor(e);
            });
        // 探测确已执行且渠道可见:此刻才消耗一次性标记。
        c->set(QStringLiteral("ui/assoc/firstRunProbeDone"), true);
        if (s.commonNotDefault.isEmpty()) return;   // 已全接管:静默
        // 确认轮修正(低):「N 种常用图片格式」按格式族计数(与设置页横幅
        // 同 helper 同口径),JPEG 双扩展不再数成 2。
        statusBar()->showMessage(
            qtTrId("提示:%1 种常用图片格式尚未默认用 JanusPic 打开,"
                           "可在 帮助→设为默认看图器… 中设置")
                .arg(fileassoc::pendingFamilyCount(s.commonNotDefault)),
            8000);
    });
}


void MainWindow::onSlideshow() {
    if (d->deferIfScanning([this]() { onSlideshow(); })) return;
    auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    const QStringList paths = nav ? nav->entries() : QStringList{};
    if (paths.isEmpty()) {
        statusBar()->showMessage(qtTrId("没有可放映的图片"), 3000);
        return;
    }
    // F5 重复触发 = 回到已开放映窗;指定列表的事件请求走 startSlideshow 关旧开新。
    if (d->m_slideshow) { d->m_slideshow->raise(); d->m_slideshow->activateWindow(); return; }
    d->startSlideshow(paths, nav->index());
}


void MainWindow::Impl::startSlideshow(const QStringList& paths, int startIndex) {
    if (paths.isEmpty()) {
        q->statusBar()->showMessage(qtTrId("没有可放映的图片"), 3000);
        return;
    }
    if (m_slideshow) {   // 新请求携带明确列表:关旧开新
        m_slideshow->close();   // WA_DeleteOnClose → destroyed 置空 m_slideshow
        m_slideshow = nullptr;
    }

    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    SlideshowSettings settings;
    if (cfg) {
        // 损坏/越界配置入口归一化:间隔钳设计范围 2-15,转场钳 0-3。
        settings.intervalSec = qBound(1,
            cfg->get(QStringLiteral("ui/slideshow/intervalSec"), 5).toInt(), 30);
        settings.loop        = cfg->get(QStringLiteral("ui/slideshow/loop"), true).toBool();
        settings.transition  = qBound(0,
            cfg->get(QStringLiteral("ui/slideshow/transition"), 1).toInt(), 3);
        settings.kenBurns    = cfg->get(QStringLiteral("ui/slideshow/kenBurns"), true).toBool();
        settings.shuffle     = cfg->get(QStringLiteral("ui/slideshow/shuffle"), false).toBool();
        settings.showInfo    = cfg->get(QStringLiteral("ui/slideshow/showInfo"), true).toBool();
        settings.musicFiles = cfg->get(QStringLiteral("ui/slideshow/musicFiles")).toStringList().mid(0, 64);
        settings.musicEnabled = cfg->get(QStringLiteral("ui/slideshow/musicEnabled"), true).toBool();
        settings.musicVolume = qBound(0, cfg->get(QStringLiteral("ui/slideshow/musicVolume"), 35).toInt(), 100);
        settings.musicMuted = cfg->get(QStringLiteral("ui/slideshow/musicMuted"), false).toBool();
        settings.musicLoop = cfg->get(QStringLiteral("ui/slideshow/musicLoop"), true).toBool();
    }

    m_slideshow = new SlideshowWindow(m_ctx->imageSources(), paths,
                                      qBound(0, startIndex, int(paths.size()) - 1),
                                      settings, q);
    // D9:注入收藏服务供应器——放映窗每次使用现查 ServiceLocator,
    // favorites 插件运行时装卸随之生效,不持悬空指针。
    m_slideshow->setFavoritesProvider(
        [ctx = m_ctx]() -> janus::plugin::IFavoritesService* {
            return (ctx && ctx->services())
                ? ctx->services()->get<janus::plugin::IFavoritesService>()
                : nullptr;
        });
    m_slideshow->setAttribute(Qt::WA_DeleteOnClose);
    // 关旧开新时旧窗的 destroyed 可能晚于新窗创建才送达:按捕获指针判等,
    // 避免旧窗的清空回调误清新窗指针(Codex 审核中级项)。
    SlideshowWindow* created = m_slideshow;
    connect(m_slideshow, &SlideshowWindow::closing, q,
            [this, created](const SlideshowSettings& s) {
        // Closing may hide the old window until its decoder drains. A new
        // F5 request must create a fresh slideshow immediately.
        if (m_slideshow == created) m_slideshow = nullptr;
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->set(QStringLiteral("ui/slideshow/intervalSec"), s.intervalSec);
            c->set(QStringLiteral("ui/slideshow/loop"), s.loop);
            c->set(QStringLiteral("ui/slideshow/transition"), s.transition);
            c->set(QStringLiteral("ui/slideshow/kenBurns"), s.kenBurns);
            c->set(QStringLiteral("ui/slideshow/shuffle"), s.shuffle);
            c->set(QStringLiteral("ui/slideshow/showInfo"), s.showInfo);
            c->set(QStringLiteral("ui/slideshow/musicFiles"), s.musicFiles);
            c->set(QStringLiteral("ui/slideshow/musicEnabled"), s.musicEnabled);
            c->set(QStringLiteral("ui/slideshow/musicVolume"), s.musicVolume);
            c->set(QStringLiteral("ui/slideshow/musicMuted"), s.musicMuted);
            c->set(QStringLiteral("ui/slideshow/musicLoop"), s.musicLoop);
        }
    });
    connect(m_slideshow, &QObject::destroyed, q, [this, created] {
        if (m_slideshow == created) m_slideshow = nullptr;
        m_derivedArchiveLeases.remove(created);   // F21:释放 archive lease
    });
    // F21(片3复审高3):archive 上下文启动 → 持会话 lease,临时目录存活至本窗关闭。
    if (auto* n = m_ctx ? m_ctx->navigator() : nullptr; n && n->isArchiveContext())
        m_derivedArchiveLeases.insert(created, n->archiveSessionHandle());
    m_slideshow->showFullScreen();
}


void MainWindow::onCompare() {
    if (d->m_quitting) return;
    if (d->m_compare && d->m_compare->isClosing()) {
        // Keep a single command, not a snapshot of the old selection. The old
        // window still owns decoder work until its deferred destruction.
        d->m_compareReopenRequested = true;
        return;
    }
    d->m_compareReopenRequested = false;
    if (d->deferIfScanning([this]() { onCompare(); })) return;   // T9.2
    auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    const QStringList paths = nav ? nav->entries() : QStringList{};
    if (paths.size() < 2) {
        statusBar()->showMessage(qtTrId("需要至少两张图片才能对比"), 3000);
        return;
    }
    if (d->m_compare) { d->m_compare->raise(); d->m_compare->activateWindow(); return; }

    d->m_compare = new CompareWindow(d->m_ctx->imageSources(), paths, nav ? nav->index() : 0,
                                  d->m_ctx ? d->m_ctx->config() : nullptr, this);
    d->m_compare->setAttribute(Qt::WA_DeleteOnClose);
    CompareWindow* createdCmp = d->m_compare;
    connect(d->m_compare, &QObject::destroyed, this, [this, createdCmp] {
        if (d->m_compare == createdCmp) d->m_compare = nullptr;
        d->m_derivedArchiveLeases.remove(createdCmp);   // F21:释放 archive lease
        if (d->m_compareReopenRequested && !d->m_compare) {
            // Wait until the whole old object has finished destruction. Binding
            // the callback to this also cancels it if the owning window dies.
            QTimer::singleShot(0, this, [this] {
                if (std::exchange(d->m_compareReopenRequested, false) && !d->m_quitting)
                    onCompare();
            });
        }
    });
    if (nav && nav->isArchiveContext())              // F21:持会话 lease(片3复审高3)
        d->m_derivedArchiveLeases.insert(createdCmp, nav->archiveSessionHandle());
    d->m_compare->show();
}


void MainWindow::onDuplicateCleaner() {
    if (d->m_quitting) return;
    QString initialDir;
    if (auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr; doc && doc->isOpen()) {
        auto* nav = d->m_ctx->navigator();
        if (!nav || !nav->isArchiveContext()) {
            const QFileInfo fi(doc->currentPath());
            if (fi.exists()) initialDir = fi.absolutePath();
        }
    }
    if (d->m_duplicateCleaner) {
        if (!initialDir.isEmpty() && !d->m_duplicateCleaner->isScanning()) {
            d->m_duplicateCleaner->setDirectory(initialDir);
        }
        d->m_duplicateCleaner->raise();
        d->m_duplicateCleaner->activateWindow();
        return;
    }

    d->m_duplicateCleaner = new DuplicateCleanerWindow(d->m_ctx, initialDir, this);
    d->m_duplicateCleaner->setAttribute(Qt::WA_DeleteOnClose);
    DuplicateCleanerWindow* created = d->m_duplicateCleaner;
    connect(created, &QObject::destroyed, this, [this, created] {
        if (d->m_duplicateCleaner == created) d->m_duplicateCleaner = nullptr;
    });
    connect(created, &DuplicateCleanerWindow::openImageRequested, this, [this](const QString& path) {
        openImage(path);
        raise();
        activateWindow();
    });
    d->m_duplicateCleaner->show();
}


void MainWindow::onScreenshotLibrary() {
    if (d->m_quitting) return;
    if (d->m_screenshotLibrary) {
        d->m_screenshotLibrary->refreshLibrary();
        d->m_screenshotLibrary->raise();
        d->m_screenshotLibrary->activateWindow();
        return;
    }

    d->m_screenshotLibrary = new ScreenshotLibraryWindow(d->m_ctx, {}, this);
    d->m_screenshotLibrary->setAttribute(Qt::WA_DeleteOnClose);
    ScreenshotLibraryWindow* created = d->m_screenshotLibrary;
    connect(created, &QObject::destroyed, this, [this, created] {
        if (d->m_screenshotLibrary == created)
            d->m_screenshotLibrary = nullptr;
    });
    connect(created, &ScreenshotLibraryWindow::openImageRequested, this,
            [this](const QString& path) {
        openImage(path);
        raise();
        activateWindow();
    });
    d->m_screenshotLibrary->show();
}


void MainWindow::onDualPage() {
    const int requestedStart = std::exchange(d->m_dualPageStart, -1);   // 书册卡「从第 N 页继续」
    if (d->m_dualPage) { d->m_dualPage->raise(); d->m_dualPage->activateWindow(); return; }
    if (d->deferIfScanning([this, requestedStart]() { d->m_dualPageStart = requestedStart; onDualPage(); }))
        return;   // T9.2
    auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    const QStringList paths = nav ? nav->entries() : QStringList{};
    if (paths.isEmpty()) {
        statusBar()->showMessage(qtTrId("没有可阅读的图片"), 3000);
        return;
    }
    const int start = requestedStart >= 0 && requestedStart < paths.size() ? requestedStart
                                                                           : (nav ? nav->index() : 0);
    d->m_dualPage = new DualPageWindow(d->m_ctx->imageSources(), paths, start,
                                    d->m_ctx ? d->m_ctx->config() : nullptr, this);
    d->m_dualPage->setAttribute(Qt::WA_DeleteOnClose);
    d->m_dualPage->setThemeMode(d->chromeThemeMode());
    // 压缩包:标题 / 格式取包名,关窗时按包记「上次读到」(B8-04 书册信息卡读它)。
    if (nav && nav->isArchiveContext()) d->m_dualPage->setBookSource(d->m_lastOpenPath);
    DualPageWindow* createdDp = d->m_dualPage;
    connect(d->m_dualPage, &QObject::destroyed, this, [this, createdDp] {
        if (d->m_dualPage == createdDp) d->m_dualPage = nullptr;
        d->refreshReaderActions();   // 阅读窗里按 D / C 改的方向 / 封面在关窗时落盘
        d->m_bookInfoSig.clear();    // 「上次读到」刚更新:书册卡重读
        d->refreshBookInfo();
        d->m_derivedArchiveLeases.remove(createdDp);   // F21:释放 archive lease
    });
    if (nav && nav->isArchiveContext())             // F21:持会话 lease(片3复审高3)
        d->m_derivedArchiveLeases.insert(createdDp, nav->archiveSessionHandle());
    d->refreshBookInfo();                     // 阅读窗开着时书册卡收起
    d->m_dualPage->showFullScreen();          // 漫画/绘本阅读：全屏沉浸
}


void MainWindow::onImageProperties() { d->openInfoManager(0); }


// B5-10「按原图精确计算」:从当前图的原尺寸像素逐块读。编辑过的图读编辑会话的像素后备,
// 否则读文档的金字塔第 0 层;都没有(整图已在内存,直方图本来就是原图)时返回空。
namespace {
InfoManagerDialog::ExactHistogramJob exactHistogramJob(
    janus::core::IDocumentSession* doc,
    const std::shared_ptr<const janus::core::ExactImageBacking>& backing, QSize fullSize) {
    using janus::core::ExactImageBacking;
    if (backing && backing->descriptor().size == fullSize) {
        return [backing, fullSize](const std::atomic_bool* cancel, const std::function<void(int)>& progress)
                   -> std::optional<RgbHistogram> {
            auto opened = backing->openReader(cancel);
            if (!opened.succeeded()) return std::nullopt;
            ExactImageBacking::Reader* reader = opened.reader.get();
            return computeRgbHistogramTiled(fullSize, [reader](const QRect& r, const std::atomic_bool* c) {
                return reader->readRegion(r, c).image;
            }, cancel, progress);
        };
    }
    auto* tiled = dynamic_cast<janus::core::IPyramidDocumentSession*>(doc);
    const auto pyramid = tiled ? tiled->currentPyramid() : nullptr;
    if (!pyramid || pyramid->levelSizes().value(0) != fullSize) return {};
    return [pyramid, fullSize](const std::atomic_bool* cancel, const std::function<void(int)>& progress) {
        return computeRgbHistogramTiled(fullSize, [pyramid](const QRect& r, const std::atomic_bool* c) {
            return pyramid->readRegion(0, r, c);
        }, cancel, progress);
    };
}
}  // namespace


void MainWindow::Impl::openInfoManager(int initialPage) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    QString filePath;
    QImage  image;
    QSize sourcePixelSize;
    InfoManagerDialog::ExactHistogramJob exactHistogram;
    if (doc && doc->isOpen()) {
        // 压缩包里的页是临时文件:只给文件名,不列临时目录的位置 / 大小。
        const bool inArchive = m_ctx->navigator() && m_ctx->navigator()->isArchiveContext();
        filePath = inArchive ? QFileInfo(doc->currentPath()).fileName() : doc->currentPath();
        const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
        if (snapshot.isValid() && snapshot.fullResolution) {
            sourcePixelSize = snapshot.backing ? snapshot.backing->descriptor().size : snapshot.image.size();
            image = snapshot.image;
            if (image.isNull() && m_view) image = m_view->currentSourceImage();
        } else {
            image = doc->currentImage();
            sourcePixelSize = documentPixelSize(doc);
        }
        if (sourcePixelSize.isEmpty()) sourcePixelSize = documentPixelSize(doc);
        exactHistogram = exactHistogramJob(doc, snapshot.backing, sourcePixelSize);
    }
    const QList<janus::core::RecentEntry> recent =
        m_recent ? m_recent->entries() : QList<janus::core::RecentEntry>{};

    InfoManagerDialog dlg(filePath, m_currentMeta, image, recent, m_pluginManager,
                          static_cast<InfoManagerDialog::Page>(initialPage), q, sourcePixelSize,
                          m_ctx && m_ctx->config()
                              ? m_ctx->config()->get(QStringLiteral("plugins/known")).toMap()
                              : QVariantMap{});
    if (exactHistogram && image.size() != sourcePixelSize)
        dlg.setExactHistogramJob(std::move(exactHistogram));
    connect(&dlg, &InfoManagerDialog::openRequested, q,
            [this](const QString& p) { openPath(p); });
    connect(&dlg, &InfoManagerDialog::removeHistoryRequested, q, [this](const QString& p) {
        if (m_recent) m_recent->remove(p);
        rebuildRecentMenu();
    });
    connect(&dlg, &InfoManagerDialog::revealRequested, q, [](const QString& p) {
        (void)WindowsFileExplorerController::open(p);   // 后台打开资源管理器并选中
    });
    bool openFileAfter = false;
    connect(&dlg, &InfoManagerDialog::openFileRequested, q, [&openFileAfter] { openFileAfter = true; });
    bool openHubAfter = false;   // S17:模态循环里开插件中心会被压在对话框后面
    connect(&dlg, &InfoManagerDialog::manageInHubRequested, q, [&openHubAfter] { openHubAfter = true; });
    bool openPrivacyAfter = false;
    connect(&dlg, &InfoManagerDialog::metadataPrivacyRequested, q,
            [&openPrivacyAfter] { openPrivacyAfter = true; });
    connect(&dlg, &InfoManagerDialog::clearHistoryRequested, q, [this]() {
        if (m_recent) m_recent->clear();
        rebuildRecentMenu();
    });
    connect(&dlg, &InfoManagerDialog::showInFolderRequested,
            q, &MainWindow::onRevealCurrentInExplorer);
    dlg.exec();
    if (openFileAfter) q->onActionOpen();   // B5-10 无打开图像页的「打开文件…」
    if (openHubAfter) q->onPluginHub();
    if (openPrivacyAfter) q->onMetadataPrivacy();
}


void MainWindow::onMetadataPrivacy() {
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    auto* nav = d->m_ctx->navigator();
    if (nav && nav->isArchiveContext()) {
        statusBar()->showMessage(qtTrId("压缩包内图片不支持原位元数据编辑，请先另存或导出"), 3500);
        return;
    }
    const QString path = doc->currentPath();
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    if (!janus::core::isLosslessMetadataFormat(path)) {
        statusBar()->showMessage(qtTrId("当前格式不支持无损元数据编辑（支持 JPEG / PNG / WebP）"), 3500);
        return;
    }
    if (d->m_editorSession && d->m_editorSession->isModified()) {
        statusBar()->showMessage(qtTrId("当前图片有未保存的像素编辑，请先保存后再执行无损元数据修改"), 3500);
        return;
    }

    MetadataPrivacyDialog dlg(path, this);
    dlg.exec();
    if (dlg.modifiedInPlace()) {
        d->m_metaCache.remove(path);
        d->m_metaCacheOrder.removeAll(path);
        doc->invalidate(path);
        d->openPath(path);
        statusBar()->showMessage(qtTrId("已无损更新元数据并重新加载当前图片"), 3000);
    } else if (!dlg.lastSavedPath().isEmpty()) {
        statusBar()->showMessage(
            qtTrId("已无损保存副本：%1").arg(QFileInfo(dlg.lastSavedPath()).fileName()), 3000);
    }
}


bool MainWindow::Impl::beginUpdateInstall() {
    if (!confirmLeaveEditedImage()) return false;
    // No document changes may land between approval and asynchronous launch.
    m_updateExitApproved = true;
    m_editPromptActive = true;
    updatePixelResidency();
    return true;
}


void MainWindow::Impl::finishUpdateInstall(bool launched) {
    if (!m_updateExitApproved) return;
    m_editPromptActive = false;
    updatePixelResidency();
    if (launched) q->requestQuit();
    m_updateExitApproved = false;
}


bool MainWindow::Impl::confirmLeaveEditedImage(const QString& targetName) {
    if (m_editPromptActive || m_saveInProgress || m_editorSourceChanging) return false;
    if (!m_editorSession->isModified()) return true;
    // B7-T4:编辑记录会自动存下,重开仍在,离开时不用再问(只有不落盘的临时文件才问)。
    if (m_editHistory && m_editHistory->persisting()) {
        m_editHistory->flush();
        return true;
    }
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc) return false;
    const auto expected = m_editorSession->version();
    const QPointer<MainWindow> self(q);
    const bool previous = std::exchange(m_editPromptActive, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto promptGuard = qScopeGuard([self, previous] {
        if (self) {
            self->d->m_editPromptActive = previous;
            self->d->updatePixelResidency();
        }
    });
    // B3-12:品牌对话框 + 文件名卡片;放弃编辑靠左(危险描边),保存副本是主按钮。
    // 设计稿的「保存副本不会自动覆盖原文件。」不写(规则 6,按钮已说是副本)。
    enum { Cancel = 0, SaveCopy = 1, Discard = 2 };
    BrandDialog::Frame frame;
    frame.title = qtTrId("保留编辑结果");
    frame.heading = qtTrId("当前图片有未保存的编辑。离开前要保存副本吗？");
    frame.iconId = QStringLiteral("save");
    frame.tone = BrandDialog::Tone::Accent;
    frame.width = 500;
    frame.part = QStringLiteral("unsavedEdits");
    QPointer<ChoiceDialog> box = new ChoiceDialog(
        frame,
        {{qtTrId("放弃编辑"), BrandDialog::ButtonKind::Danger, QStringLiteral("discardEdits"),
          Discard, true},
         {qtTrId("取消"), BrandDialog::ButtonKind::Secondary,
          QStringLiteral("cancelLeaveEditedImage"), Cancel},
         {qtTrId("保存副本…"), BrandDialog::ButtonKind::Primary, QStringLiteral("saveEditedCopy"),
          SaveCopy}},
        chromeThemeMode(), q,
        targetName.isEmpty() ? QFileInfo(m_editorSession->path()).fileName() : QString());
    const auto deleteBox = qScopeGuard([box] { if (box) delete box.data(); });
    if (!targetName.isEmpty()) {
        // B4-08:去向明确(截图)时两行字段:当前图片 / 将打开。
        box->addField(qtTrId("当前图片"), QFileInfo(m_editorSession->path()).fileName(),
                      QStringLiteral("unsavedEditsCurrent"));
        box->addField(qtTrId("将打开"), targetName, QStringLiteral("unsavedEditsTarget"));
    }
    box->setObjectName(QStringLiteral("unsavedEditsBox"));
    const int choice = box->exec();
    if (!self || !box || !m_editorSession->isCurrent(expected, doc->stateRevision())) return false;
    if (choice == Discard) return true;
    return choice == SaveCopy && saveCurrentCopy();
}


void MainWindow::onSafeSaveAs() {
    if (d->m_editPromptActive) return;
    d->saveCurrentCopy();
}


bool MainWindow::Impl::saveCurrentCopy() {
    if (m_saveInProgress) return false;
    const QPointer<MainWindow> self(q);
    const bool previous = std::exchange(m_saveInProgress, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto saveGuard = qScopeGuard([self, previous] {
        if (self) {
            self->d->m_saveInProgress = previous;
            self->d->updatePixelResidency();
        }
    });
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return false;
    // R1/T2.4:像素外流入口先过全尺寸保证(降采样帧不得静默落盘)。
    const auto full = q->ensureFullCurrentImage();
    if (!full.fullAvailable) return false;   // 已提示,零降级输出
    const QImage img = full.image;
    if (img.isNull()) return false;
    const auto expected = full.version;
    const QString sourcePath = m_editorSession->path();

    // Suggest a save path next to the original with "_safe" suffix. A pasted
    // clipboard image lives in the clipboard cache, which is reclaimed after the
    // retention period: suggest the Pictures library instead, so accepting the
    // default never lands the copy in a folder that will be deleted.
    const QFileInfo fi(sourcePath);
    QDir suggestDir = fi.dir();
    if (ClipboardFileCache::shared().contains(sourcePath)) {
        const QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (!pictures.isEmpty()) suggestDir = QDir(pictures);
    }
    const QString suggested = suggestDir.absoluteFilePath(
        fi.baseName() + QStringLiteral("_safe.png"));

    const bool hasTransparency = core::imageHasActualTransparency(img);
    // Transparent edits (notably background removal) must not be flattened by
    // an alpha-incapable writer. Keep the normal choices for opaque images;
    // transparent images get a PNG-first, PNG-only safe-save contract.
    const QString filter = hasTransparency
        ? qtTrId("PNG 图像 (*.png)")
        : qtTrId("PNG 图像 (*.png);;JPEG 图像 (*.jpg *.jpeg);;BMP 图像 (*.bmp)");
    const QString path = QFileDialog::getSaveFileName(
        q, qtTrId("安全另存为 — 清除隐私信息"), suggested, filter);
    if (path.isEmpty() || !m_editorSession->isCurrent(expected, doc->stateRevision())) return false;
    if (!core::canExportWithoutDroppingAlpha(img, QFileInfo(path).suffix())) {
        QMessageBox::warning(
            q, qtTrId("格式不支持透明背景"),
            qtTrId("当前图片包含透明背景，所选格式会丢失透明度。请改用 PNG。"));
        return false;
    }

    // P07：按配置策略擦除元数据，SafeSaver 原子写盘（失败不触碰既有目标文件）。
    // 提示以 save 返回的实际结果为准：keepShooting 在非 JPEG 输出/源无 EXIF/
    // 无 libexif 时会退化为全擦除，不能按请求的策略误报"已保留"。
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool wantKeep = core::SafeSaver::keepShootingSupported()
        && cfg
        && cfg->get(QStringLiteral("ui/safeSaveStrategy"), QStringLiteral("all"))
               .toString() == QLatin1String("keepShooting");
    const auto result = core::SafeSaver::save(
        img, sourcePath, path,
        wantKeep ? core::SafeSaver::Strategy::KeepShooting
                 : core::SafeSaver::Strategy::EraseAll);
    if (result == core::SafeSaver::Result::SavedKeptShooting
        || result == core::SafeSaver::Result::SavedClean)
        m_lastCopyPath = path;   // 「保存副本后分享…」分享的就是这份
    switch (result) {
    case core::SafeSaver::Result::SavedKeptShooting:
        notify(
            qtTrId("已保存（保留拍摄参数，隐私元数据已清除）: %1")
                .arg(QFileInfo(path).fileName()));
        break;
    case core::SafeSaver::Result::SavedClean:
        notify(
            qtTrId("已保存（隐私元数据已清除）: %1")
                .arg(QFileInfo(path).fileName()));
        break;
    case core::SafeSaver::Result::Failed:
        QMessageBox::warning(q, qtTrId("保存失败"),
                             qtTrId("无法写入文件：%1").arg(path));
        return false;
    }
    const bool savedCurrent = m_editorSession->markSaved(expected, doc->stateRevision());
    noteSavedTo(path);
    refreshUndoActions();
    return savedCurrent;
}


void MainWindow::onPrint() {
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    if (d->deferIfScanning([this]() { onPrint(); })) return;   // T9.2:多版/联系表要全量清单
    // P23 自绘打印工作台：单张=每页一图；多版/联系表填充当前浏览清单
    // （navigator 有序快照，含排序/过滤）。
    QStringList paths = d->m_ctx->navigator() ? d->m_ctx->navigator()->entries()
                                           : QStringList{};
    int currentIndex = d->m_ctx->navigator() ? d->m_ctx->navigator()->index() : 0;
    if (paths.isEmpty()) {
        paths = {doc->currentPath()};
        currentIndex = 0;
    }
    // 当前图使用完整编辑结果和显示朝向（含动画当前帧），其余从文件读。
    const auto full = ensureFullOrientedCurrentImage();
    if (!full.fullAvailable) return;
    const QImage shown = full.image;
    // F06：优先级「上次值(print/last) > 设置页默认(print/default) > 出厂」。
    // baseline 同时作为工作台「恢复默认」的回退基线（片2）。
    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    PrintPreviewDialog::Options baseline =
        cfg ? loadPrintOptions(*cfg, QStringLiteral("print/default/"))
            : PrintPreviewDialog::Options{};
    PrintPreviewDialog::Options initial =
        cfg ? loadPrintOptions(*cfg, QStringLiteral("print/last/"), baseline)
            : baseline;
    PrintPreviewDialog dlg(paths, std::max(0, currentIndex), shown,
                           initial, baseline, this);
    if (dlg.exec() == QDialog::Accepted && cfg)
        savePrintOptions(*cfg, dlg.options());   // 存回 print/last/
}


void MainWindow::onShareCurrent() {
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !d->m_editorSession || d->m_editorSession->path().isEmpty())
        return;
    if (d->m_editPromptActive || d->m_saveInProgress) return;
    if (!d->m_editorSession->isModified()) {
        d->shareFile(d->m_editorSession->path());
        return;
    }
    // B3-12:分享走的是磁盘上的原文件,编辑不会跟着走——先说清楚,给三个去向。
    // 设计稿正文与「想带上编辑…」附注不写(规则 6:三个按钮已经说明)。
    enum { Cancel = 0, ShareOriginal = 1, CopyImage = 2, SaveThenShare = 3 };
    BrandDialog::Frame frame;
    frame.title = qtTrId("分享");
    frame.heading = qtTrId("分享的是磁盘上的原文件");
    frame.iconId = QStringLiteral("share");
    frame.tone = BrandDialog::Tone::Warning;
    frame.width = 560;
    frame.part = QStringLiteral("shareEdited");
    ChoiceDialog dialog(
        frame,
        {{qtTrId("仍分享原文件"), BrandDialog::ButtonKind::Secondary,
          QStringLiteral("shareOriginal"), ShareOriginal, true},
         {qtTrId("复制图像"), BrandDialog::ButtonKind::Secondary, QStringLiteral("shareCopyImage"),
          CopyImage},
         {qtTrId("保存副本后分享…"), BrandDialog::ButtonKind::Primary,
          QStringLiteral("shareSavedCopy"), SaveThenShare}},
        d->chromeThemeMode(), this);
    dialog.setObjectName(QStringLiteral("shareEditedDialog"));
    switch (dialog.exec()) {
    case ShareOriginal: d->shareFile(d->m_editorSession->path()); break;
    case CopyImage:     onCopyImage(); break;
    case SaveThenShare:
        if (d->saveCurrentCopy() && !d->m_lastCopyPath.isEmpty()) d->shareFile(d->m_lastCopyPath);
        break;
    default: break;
    }
}


void MainWindow::Impl::shareFile(const QString& path) {
    if (!m_windowsShareController)
        m_windowsShareController = std::make_unique<WindowsShareController>();

    QString errorMessage;
    if (!m_windowsShareController->showShareUI(
            static_cast<quintptr>(q->winId()), path, &errorMessage)) {
        QMessageBox::warning(q, qtTrId("分享失败"),
                             errorMessage.isEmpty()
                                 ? qtTrId("无法打开 Windows 分享")
                                 : errorMessage);
    }
}


void MainWindow::onOpenWithCurrent() {
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    const QString path = doc && doc->isOpen() && d->m_editorSession
        ? d->m_editorSession->path()
        : d->m_lastOpenPath;
    if (path.isEmpty()) return;

    QString errorMessage;
    if (!WindowsOpenWithController::show(static_cast<quintptr>(winId()), path,
                                         &errorMessage)) {
        QMessageBox::warning(this, qtTrId("打开方式"),
                             errorMessage.isEmpty()
                                 ? qtTrId("无法打开打开方式窗口")
                                 : errorMessage);
    }
}


void MainWindow::onRevealCurrentInExplorer() {
    if (d->m_revealInExplorerInFlight) return;
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    const QString path = doc && doc->isOpen() && d->m_editorSession
        ? d->m_editorSession->path()
        : d->m_lastOpenPath;
    if (path.isEmpty()) return;

    d->m_revealInExplorerInFlight = true;
    if (d->m_revealInExplorerAct) d->m_revealInExplorerAct->setEnabled(false);

    auto* watcher = new QFutureWatcher<WindowsFileExplorerResult>(this);
    d->m_fileExplorerWatcher = watcher;
    connect(watcher, &QFutureWatcher<WindowsFileExplorerResult>::finished,
            this, [this, watcher]() {
                const WindowsFileExplorerResult result = watcher->result();
                if (d->m_fileExplorerWatcher == watcher) d->m_fileExplorerWatcher = nullptr;
                watcher->deleteLater();
                d->m_revealInExplorerInFlight = false;
                auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
                if (d->m_revealInExplorerAct) {
                    const bool hasPage = doc && doc->isOpen() && d->m_editorSession
                        && d->m_editorSession->state() == janus::core::EditorSession::State::Ready
                        && !d->m_editorSession->path().isEmpty();
                    DocumentActionSnapshot snap;
                    snap.hasDocument = hasPage;
                    snap.hasPage = hasPage;
                    snap.revealInFlight = d->m_revealInExplorerInFlight;
                    d->m_revealInExplorerAct->setEnabled(snap.canRevealInExplorer());
                }
                if (!result.opened) {
                    QMessageBox::warning(this, qtTrId("在资源管理器中显示"),
                                         result.errorMessage.isEmpty()
                                             ? qtTrId("无法打开文件资源管理器")
                                             : result.errorMessage);
                }
            });
    watcher->setFuture(WindowsFileExplorerController::open(path));
}


void MainWindow::onSetLockScreenBackground() {
    if (d->m_lockScreenInFlight) return;
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;

    // Lock-screen output is a pixel export, so do not silently use a
    // thumbnail/preview when the full current frame is unavailable.
    const auto full = ensureFullOrientedCurrentImage();
    if (!full.fullAvailable) return;
    QImage image = full.image;
    if (image.isNull()) {
        QMessageBox::warning(this, qtTrId("设置锁屏背景失败"),
                             qtTrId("当前没有可用图像"));
        return;
    }

    if (!d->m_windowsLockScreenController)
        d->m_windowsLockScreenController = std::make_unique<WindowsLockScreenController>();

    d->m_lockScreenInFlight = true;
    if (d->m_lockScreenAct) d->m_lockScreenAct->setEnabled(false);
    auto* watcher = new QFutureWatcher<WindowsLockScreenResult>(this);
    d->m_lockScreenWatcher = watcher;
    connect(watcher, &QFutureWatcher<WindowsLockScreenResult>::finished,
            this, [this, watcher]() {
                const WindowsLockScreenResult result = watcher->result();
                if (d->m_lockScreenWatcher == watcher) d->m_lockScreenWatcher = nullptr;
                watcher->deleteLater();
                d->m_lockScreenInFlight = false;
                if (d->m_lockScreenAct) {
                    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
                    const bool hasPage = doc && doc->isOpen()
                        && d->m_wallpaperMenu && d->m_wallpaperMenu->isEnabled();
                    DocumentActionSnapshot snap;
                    snap.hasDocument = hasPage;
                    snap.hasPage = hasPage;
                    snap.lockScreenInFlight = d->m_lockScreenInFlight;
                    d->m_lockScreenAct->setEnabled(snap.canSetLockScreen());
                }
                if (!result.changed) {
                    QMessageBox::warning(
                        this, qtTrId("设置锁屏背景失败"),
                        result.errorMessage.isEmpty()
                            ? qtTrId("无法设置 Windows 锁屏背景")
                            : result.errorMessage);
                    return;
                }
                d->notify(qtTrId("已设为 Windows 锁屏背景"));
            });
    watcher->setFuture(d->m_windowsLockScreenController->setImage(std::move(image)));
}


void MainWindow::onQuickSaveTo(const QString& suffix) {
    if (d->m_editPromptActive || d->m_saveInProgress) return;
    const QPointer<MainWindow> self(this);
    const bool previous = std::exchange(d->m_saveInProgress, true);
    if (d->m_pixelResidency) d->m_pixelResidency->cancel();
    const auto saveGuard = qScopeGuard([self, previous] {
        if (self) {
            self->d->m_saveInProgress = previous;
            self->d->updatePixelResidency();
        }
    });
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    // 与安全另存一致;R1/T2.4:像素外流先过全尺寸保证。
    const auto full = ensureFullCurrentImage();
    if (!full.fullAvailable) return;
    const QImage img = full.image;
    if (img.isNull()) return;
    const auto expected = full.version;

    // Quick-save is intentionally dialog-free. Preserve that contract while
    // preventing JPG from revealing hidden RGB behind a cutout: transparently
    // select PNG and report the format change in the completion message.
    QString outputSuffix = suffix;
    const bool changedToPng = !core::canExportWithoutDroppingAlpha(img, suffix);
    if (changedToPng) outputSuffix = QStringLiteral("png");

    const QFileInfo fi(doc->currentPath());
    QString dirPath = fi.absolutePath();
    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    const QString mode = cfg
        ? cfg->get(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same")).toString()
        : QStringLiteral("same");
    if (mode == QLatin1String("desktop")) {
        const QString desk = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        if (!desk.isEmpty()) dirPath = desk;
    } else if (mode == QLatin1String("custom")) {
        const QString custom = cfg
            ? cfg->get(QStringLiteral("ui/quickSaveDirPath"), QString{}).toString()
            : QString{};
        if (!custom.isEmpty() && QDir(custom).exists()) dirPath = custom;   // 失效则回退同目录
    }

    // A5 覆盖前确认:目标同名已存在且开关开(默认)→ 三选(覆盖/保留两者/
    // 取消);关闭开关或无同名 → 维持 P10 契约(自动让位,永不覆盖)。
    const QString target = QDir(dirPath).absoluteFilePath(
        fi.completeBaseName() + QLatin1Char('.') + outputSuffix);
    const bool confirmOverwrite = !cfg
        || cfg->get(QStringLiteral("ui/general/confirmOverwrite"), true).toBool();
    QString saved;
    bool cancelled = false;
    if (QFileInfo::exists(target) && confirmOverwrite) {
        // B2-11 同名冲突框:右卡是内存里待保存的这张(编辑结果),不是盘上的原文件。
        ConflictDialog::Spec spec;
        spec.folder = dirPath;
        spec.existing = {qtTrId("目标文件夹中已有"), target, {}, {}};
        spec.incoming = {qtTrId("正在保存"), {}, img, QFileInfo(target).fileName()};
        ConflictDialog box(spec, d->chromeThemeMode(), this);
        box.setObjectName(QStringLiteral("quickSaveOverwriteBox"));
        box.exec();
        if (!d->m_editorSession->isCurrent(expected, doc->stateRevision())) return;
        switch (box.choice()) {
        case ConflictDialog::Choice::Overwrite:
            saved = core::QuickSaver::saveTo(img, target);
            break;
        case ConflictDialog::Choice::KeepBoth:
            saved = core::QuickSaver::save(
                img, dirPath, fi.completeBaseName(), outputSuffix);
            break;
        case ConflictDialog::Choice::Cancel:
            cancelled = true;
            break;
        }
    } else {
        saved = core::QuickSaver::save(
            img, dirPath, fi.completeBaseName(), outputSuffix);
    }
    if (cancelled) return;
    if (!saved.isEmpty()) {
        d->m_editorSession->markSaved(expected, doc->stateRevision());
        d->noteSavedTo(saved);
        d->refreshUndoActions();
        d->notify(
            (changedToPng
                 ? qtTrId("当前图片含透明背景，已改存 PNG: %1")
                 : qtTrId("已快速另存: %1"))
                .arg(QDir::toNativeSeparators(saved)));
    }
    else
        QMessageBox::warning(this, qtTrId("保存失败"),
                             qtTrId("无法写入目录：%1").arg(dirPath));
}


// A5:删除当前图。回收站(默认,可还原)或永久删除按 ui/general/deleteMode;
// 先关文档释放句柄与缓存,删除后 navigator refresh 取最近邻续看,
// 目录已空则停在欢迎屏。失败则重开原图并提示。
void MainWindow::onDeleteCurrent() {
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const QString path = doc->currentPath();
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    if (d->m_editPromptActive || d->m_saveInProgress || d->m_editorSourceChanging) return;

    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    const bool permanent = cfg
        && cfg->get(QStringLiteral("ui/general/deleteMode"),
                    QStringLiteral("trash")).toString()
               == QLatin1String("permanent");
    // B2-11:永久删除一律确认(默认取消);移到回收站默认确认,可「不再询问」。
    // B3-12:有未保存的编辑时同一个确认里附注「一并丢弃」(不再先弹一次保存提示),
    // 勾过「不再询问」也照样确认。
    const bool edited = d->m_editorSession->isModified();
    if (!confirmFileDelete(this, d->chromeThemeMode(), {QFileInfo(path).fileName()},
                           permanent, cfg, edited))
        return;

    doc->close();            // 释放解码器/动画对文件的占用(Windows 删除前提)
    doc->invalidate(path);   // 缓存帧一并作废
    auto complete = [this, path, permanent](bool ok) {
        auto* currentDoc = d->m_ctx ? d->m_ctx->document() : nullptr;
        if (!ok) {
            QMessageBox::warning(this, qtTrId("删除失败"),
                                 qtTrId("无法删除：%1")
                                     .arg(QDir::toNativeSeparators(path)));
            // 重试期用户可能已打开别的文档，不覆盖其新选择。
            if (currentDoc && !currentDoc->isOpen() && QFileInfo::exists(path))
                d->openPath(path);
            return;
        }

        d->notify(
            permanent ? qtTrId("已永久删除: %1").arg(QFileInfo(path).fileName())
                      : qtTrId("已移入回收站: %1").arg(QFileInfo(path).fileName()));
        // 只在文档仍为本次操作留下的关闭态时自动跳到近邻。
        if (currentDoc && !currentDoc->isOpen()) {
            if (auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr) {
                nav->refresh();
                const QString next = nav->currentPath();
                if (!next.isEmpty()) d->openPath(next);
            }
        }
    };

    // 短暂句柄占用最多等待约 1s，期间事件循环仍可响应。
    auto attempt = [path, permanent] {
        return permanent ? QFile::remove(path) : QFile::moveToTrash(path);
    };
    if (attempt()) {
        complete(true);
        return;
    }
    statusBar()->showMessage(qtTrId("正在等待文件释放…"));
    scheduleFileOperationRetries(this, 9, std::move(attempt), std::move(complete));
}


// 片F2a:重命名当前文件(F2)。RenameDialog 预填主干并全选;校验空名/
// 非法字符/同名(P10「永不覆盖」契约:同名一律拒绝,仅大小写调整放行)。
// 执行对齐 A5:先关文档释放句柄,QFile::rename 带短重试,失败重开原图;
// 成功无缝切到新路径——P13d 视图记忆先迁移到新键,opened 事件里
// restoreViewState(新路径) 命中,缩放/朝向跨重命名保持。
void MainWindow::onRenameCurrent() {
    if (d->m_editPromptActive || d->m_saveInProgress) return;
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const QString path = doc->currentPath();
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    const auto expected = d->m_editorSession->version();

    const QFileInfo fi(path);
    // B2-11:品牌重命名框。只改主干,扩展名固定(改扩展名不会转换格式);空名 / 非法
    // 字符 / 结尾点 / 保留设备名即时提示,同名(含大小写敏感目录)在按「重命名」时查,
    // 不合法就留在框里改——都在关文档前拦下(P10「永不覆盖」契约不变)。
    RenameDialog dlg(path, d->chromeThemeMode(), this);
    dlg.setObjectName(QStringLiteral("renameInputDialog"));
    if (dlg.exec() != QDialog::Accepted) return;
    const QString newName = dlg.newFileName();
    if (newName == fi.fileName()) return;   // 名字未变:静默返回
    const QString newPath = fi.absolutePath() + QLatin1Char('/') + newName;

    if (!d->m_editorSession->isCurrent(expected, doc->stateRevision())
        || !d->confirmLeaveEditedImage()) return;
    // P13d:把当前视图状态先记到新路径键下(记忆迁移;开关关闭时为 no-op)。
    if (d->m_view) d->m_view->rememberViewState(newPath);
    doc->close();            // 释放解码器/动画对文件的占用(Windows 改名前提)
    doc->invalidate(path);   // 旧路径缓存帧作废
    auto complete = [this, path, newPath, oldName = fi.fileName(), newName](bool ok) {
        auto* currentDoc = d->m_ctx ? d->m_ctx->document() : nullptr;
        if (!ok) {
            QMessageBox::warning(this, qtTrId("重命名失败"),
                                 qtTrId("无法重命名：%1")
                                     .arg(QDir::toNativeSeparators(path)));
            if (currentDoc && !currentDoc->isOpen() && QFileInfo::exists(path))
                d->openPath(path);
            return;
        }
        d->notify(
            qtTrId("已重命名: %1 → %2").arg(oldName, newName));
        // 最近文件旧条目由其自然失效，openPath 会记录新路径。
        if (currentDoc && !currentDoc->isOpen())
            d->openPath(newPath);
    };
    auto attempt = [path, newPath] { return QFile::rename(path, newPath); };
    if (attempt()) {
        complete(true);
        return;
    }
    statusBar()->showMessage(qtTrId("正在等待文件释放…"));
    scheduleFileOperationRetries(this, 9, std::move(attempt), std::move(complete));
}


void MainWindow::onCopyToFolder() { d->runTransferDialog(false); }


void MainWindow::onMoveToFolder() {
    if (d->m_editPromptActive || d->m_saveInProgress) return;
    d->runTransferDialog(true);
}


// B2-11:复制 / 移动共用一个对话框(分段切换),列出最近目标(轮流整理到同几个相册
// 目录是主用法,存 ui/file/recentTargetDirs)。压缩包内只能复制(当前图是临时副本)。
// 移动的前置条件(没有进行中的编辑提示 / 保存)按确认时选中的操作再查一次:从「复制」
// 打开再切到「移动」也不能绕过。
void MainWindow::Impl::runTransferDialog(bool move) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const QString src = doc->currentPath();
    if (src.isEmpty()) return;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const QFileInfo si(src);
    TransferDialog::Spec spec;
    spec.names = {si.fileName()};
    spec.sourceDir = si.absolutePath();
    spec.allowMove = m_moveToAct && m_moveToAct->isEnabled();
    spec.move = move;
    spec.targets = recentTransferTargets(cfg, spec.sourceDir);
    TransferDialog dlg(spec, chromeThemeMode(), q);
    if (dlg.exec() != QDialog::Accepted) return;
    // 对话框开着时当前图可能已换(外部删除 / 监视刷新):不对另一张图动手。
    if (!doc->isOpen() || doc->currentPath() != src) return;
    const QString dir = dlg.targetDir();
    rememberTransferTarget(cfg, dir);
    if (dlg.isMove()) {
        if (m_editPromptActive || m_saveInProgress || !m_moveToAct || !m_moveToAct->isEnabled())
            return;
        q->moveCurrentTo(dir);
    } else {
        q->copyCurrentTo(dir);
    }
}


// 片F2b:目标目录守卫——不存在或就是源所在目录时提示并拒绝,复制/移动
// 共用。Codex 中级修正:用 canonicalFilePath 比较真实目录(解析符号链接/
// junction/短路径别名),canonical 失败保守拒绝;目标为源的子目录是合法
// 场景(移动到子相册),不禁。
bool MainWindow::Impl::guardTransferDir(const QString& dirPath, const QFileInfo& srcInfo,
                                  const QString& opTitle) {
    if (dirPath.isEmpty() || !QDir(dirPath).exists()) {
        QMessageBox::warning(q, opTitle,
            qtTrId("目标文件夹不存在：%1").arg(QDir::toNativeSeparators(dirPath)));
        return false;
    }
    const QString dstCanon    = QFileInfo(dirPath).canonicalFilePath();
    const QString srcDirCanon = QFileInfo(srcInfo.absolutePath()).canonicalFilePath();
    if (dstCanon.isEmpty() || srcDirCanon.isEmpty()
        || QString::compare(dstCanon, srcDirCanon, Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(q, opTitle,
            qtTrId("目标就是当前图片所在的文件夹。"));
        return false;
    }
    return true;
}


namespace {

// 片F2b(Codex 高危修正):覆盖前把旧目标让位为同目录临时备份,返回备份
// 路径,失败空串。新内容写成后调用方删备份;写失败则还原,旧目标全程不丢。
// 备份名带非图片后缀,不会被目录导航/缩略图收录。
QString backupAside(const QString& target) {
    const QFileInfo ti(target);
    QString bak;
    for (int n = 0; ; ++n) {
        bak = ti.absolutePath() + QStringLiteral("/.") + ti.fileName()
              + QStringLiteral(".janus-bak") + (n ? QString::number(n) : QString{});
        if (!QFileInfo::exists(bak)) break;
    }
    return QFile::rename(target, bak) ? bak : QString{};
}

}  // namespace


// 片F2b:同名冲突解析,复用 P10/A5 语义。无冲突直接返回目标;有冲突且
// confirmOverwrite 开(默认)→ 三选:覆盖(置 *overwrite,盘面动作由调用方
// 以备份让位方式执行)/保留两者(QuickSaver 让位命名)/取消;开关关 →
// 自动让位,维持「永不覆盖」契约。看图窗打开的文件必有注册后缀,
// resolveOutputPath 的 baseName+"."+suffix 拼接前提成立。
QString MainWindow::Impl::resolveTransferTarget(const QString& dirPath,
                                          const QFileInfo& srcInfo,
                                          bool move, bool* overwrite) {
    if (overwrite) *overwrite = false;
    const QString target = QDir(dirPath).absoluteFilePath(srcInfo.fileName());
    if (!QFileInfo::exists(target)) return target;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool confirmOverwrite = !cfg
        || cfg->get(QStringLiteral("ui/general/confirmOverwrite"), true).toBool();
    if (!confirmOverwrite)
        return core::QuickSaver::resolveOutputPath(
            dirPath, srcInfo.completeBaseName(), srcInfo.suffix());
    // B2-11 同名冲突:两张卡片对照已有文件与正在复制 / 移动的文件(缩略、尺寸、
    // 大小、时间),默认保留两者。单个文件没有「全部」两键。
    ConflictDialog::Spec spec;
    spec.folder = dirPath;
    spec.existing = {qtTrId("目标文件夹中已有"), target, {}, {}};
    spec.incoming = {move ? qtTrId("正在移动") : qtTrId("正在复制"), srcInfo.filePath(), {}, {}};
    ConflictDialog box(spec, chromeThemeMode(), q);
    box.setObjectName(QStringLiteral("fileOpsOverwriteBox"));
    box.exec();
    switch (box.choice()) {
    case ConflictDialog::Choice::Overwrite:
        if (overwrite) *overwrite = true;
        return target;
    case ConflictDialog::Choice::KeepBoth:
        return core::QuickSaver::resolveOutputPath(
            dirPath, srcInfo.completeBaseName(), srcInfo.suffix());
    case ConflictDialog::Choice::Cancel:
        break;
    }
    return {};   // 取消
}


// 片F2b:复制当前图到 dirPath。源不动,看图窗停留在原图,仅状态栏提示。
// 覆盖走「备份让位→copy→成功删备份/失败还原」,任何失败旧目标不丢
// (Codex 高危修正:此前先删目标,copy 失败即数据丢失)。
bool MainWindow::copyCurrentTo(const QString& dirPath) {
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return false;
    const QString src = doc->currentPath();
    if (src.isEmpty() || !QFileInfo::exists(src)) return false;
    const QFileInfo si(src);
    if (!d->guardTransferDir(dirPath, si, qtTrId("复制到文件夹"))) return false;
    bool overwrite = false;
    const QString target = d->resolveTransferTarget(dirPath, si, false, &overwrite);
    if (target.isEmpty()) return false;   // 取消
    QString backup;
    if (overwrite) {
        backup = backupAside(target);
        if (backup.isEmpty()) {
            QMessageBox::warning(this, qtTrId("覆盖失败"),
                qtTrId("无法覆盖：%1").arg(QDir::toNativeSeparators(target)));
            return false;
        }
    }
    const bool ok = QFile::copy(src, target);
    if (ok) {
        // 删不掉备份也无数据风险(备份仍在盘上),静默留给用户处理。
        if (!backup.isEmpty()) QFile::remove(backup);
    } else if (!backup.isEmpty()) {
        QFile::rename(backup, target);   // 还原旧目标
    }
    if (!ok) {
        QMessageBox::warning(this, qtTrId("复制失败"),
            qtTrId("无法复制到：%1").arg(QDir::toNativeSeparators(target)));
        return false;
    }
    d->notify(
        qtTrId("已复制到: %1").arg(QDir::toNativeSeparators(target)));
    return true;
}


// 片F2b:移动当前图到 dirPath。冲突解析同复制,覆盖走备份让位(见
// copyCurrentTo,Codex 高危修正);执行对齐 A5 删除:先关文档释放句柄,
// 同卷 QFile::rename 原子秒完,跨卷/占用回退 copy+remove(删源带短重试,
// 仍失败回滚副本并验证结果,回滚也失败时明示两处并存;Codex 中级修正);
// 失败还原备份并重开原图,成功 navigator refresh 取最近邻续看(目录空则
// 停欢迎屏)。
bool MainWindow::moveCurrentTo(const QString& dirPath) {
    if (d->m_editPromptActive || d->m_saveInProgress) return false;
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return false;
    const QString src = doc->currentPath();
    if (src.isEmpty() || !QFileInfo::exists(src)) return false;
    const auto expected = d->m_editorSession->version();
    const QFileInfo si(src);
    if (!d->guardTransferDir(dirPath, si, qtTrId("移动到文件夹"))) return false;
    bool overwrite = false;
    const QString target = d->resolveTransferTarget(dirPath, si, true, &overwrite);
    if (target.isEmpty()) return false;
    if (!d->m_editorSession->isCurrent(expected, doc->stateRevision())
        || !d->confirmLeaveEditedImage()) return false;
    QString backup;
    if (overwrite) {
        // 备份让位在关文档前做(纯目标侧操作):失败即中止,源侧零扰动。
        backup = backupAside(target);
        if (backup.isEmpty()) {
            QMessageBox::warning(this, qtTrId("覆盖失败"),
                qtTrId("无法覆盖：%1").arg(QDir::toNativeSeparators(target)));
            return false;
        }
    }

    // P13d:视图记忆迁移到新位置键(之后从新路径打开可还原;开关关闭 no-op)。
    if (d->m_view) d->m_view->rememberViewState(target);
    doc->close();            // 释放解码器/动画对文件的占用(Windows 移动前提)
    doc->invalidate(src);    // 旧路径缓存帧作废
    auto complete = [this, src, target, backup](bool ok, bool rollbackCopy) {
        // 跨卷 copy 已成但删源失败：回滚我们刚创建的副本。
        const bool strayCopy = !ok && rollbackCopy && !QFile::remove(target);
        auto* currentDoc = d->m_ctx ? d->m_ctx->document() : nullptr;
        if (!ok) {
            if (!backup.isEmpty() && !strayCopy)
                QFile::rename(backup, target);   // 还原被让位的旧目标
            QMessageBox::warning(this, qtTrId("移动失败"),
                strayCopy
                    ? qtTrId("源文件未能删除，且目标处已留下副本：%2%1%2"
                             "请手动清理其一。")
                          .arg(QDir::toNativeSeparators(target),
                               QStringLiteral("\n"))
                    : qtTrId("无法移动到：%1")
                          .arg(QDir::toNativeSeparators(target)));
            if (currentDoc && !currentDoc->isOpen() && QFileInfo::exists(src))
                d->openPath(src);
            return;
        }

        if (!backup.isEmpty()) QFile::remove(backup);   // 删不掉也无数据风险,静默
        d->notify(
            qtTrId("已移动到: %1").arg(QDir::toNativeSeparators(target)));
        if (currentDoc && !currentDoc->isOpen()) {
            if (auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr) {
                nav->refresh();   // 重扫源目录,游标取最近邻
                const QString next = nav->currentPath();
                if (!next.isEmpty()) d->openPath(next);
            }
        }
    };

    if (QFile::rename(src, target)) {
        complete(true, false);
        return true;
    }

    // 跨卷或短暂占用：copy 走读共享通常可成，再删源。
    if (!QFile::copy(src, target)) {
        complete(false, false);
        return false;
    }
    if (QFile::remove(src)) {
        complete(true, false);
        return true;
    }

    statusBar()->showMessage(qtTrId("正在等待文件释放…"));
    scheduleFileOperationRetries(
        this, 9, [src] { return QFile::remove(src); },
        [complete = std::move(complete)](bool removed) mutable {
            complete(removed, !removed);
        });
    return true;   // 操作已接受，最终结果由异步回调报告
}


// 片F3a(Codex 低级修正):焦点文本编辑控件让位判定,统一覆盖 QLineEdit
// 与多行 QTextEdit/QPlainTextEdit(插件/对话框可能引入)。主窗快捷键
// (WindowShortcut)优先于控件按键处理,不让位会抢走文本控件的 Ctrl+C/V。
static bool copyFromFocusedEditorIfSelected() {
    QWidget* fw = QApplication::focusWidget();
    if (auto* le = qobject_cast<QLineEdit*>(fw); le && le->hasSelectedText()) {
        le->copy();
        return true;
    }
    if (auto* te = qobject_cast<QTextEdit*>(fw); te && te->textCursor().hasSelection()) {
        te->copy();
        return true;
    }
    if (auto* pe = qobject_cast<QPlainTextEdit*>(fw);
        pe && pe->textCursor().hasSelection()) {
        pe->copy();
        return true;
    }
    return false;
}


static bool pasteIntoFocusedEditor() {
    QWidget* fw = QApplication::focusWidget();
    if (auto* le = qobject_cast<QLineEdit*>(fw)) { le->paste(); return true; }
    if (auto* te = qobject_cast<QTextEdit*>(fw)) { te->paste(); return true; }
    if (auto* pe = qobject_cast<QPlainTextEdit*>(fw)) { pe->paste(); return true; }
    return false;
}


// 片F3:复制当前显示图。焦点在文本编辑控件且有选中文本时让位给文本复制;
// 无选中则复制图像(复制空文本无意义,且避免焦点恰在步进器内嵌编辑框时
// 静默吞掉动作)。
void MainWindow::onCopyImage() {
    if (copyFromFocusedEditorIfSelected()) return;
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    // 完整编辑结果按视图朝向输出，不依赖画布保留 CPU 像素。
    const auto full = ensureFullOrientedCurrentImage();
    if (!full.fullAvailable) return;
    QImage img = full.image;
    if (img.isNull()) {
        statusBar()->showMessage(qtTrId("当前没有可复制的图像"), 4000);
        return;
    }
    // 8-bit 化:接收方(聊天/办公软件)普遍按 DIB 读取,16-bit 帧直接上
    // 剪贴板会被部分应用拒读;有 alpha 保 ARGB32,否则 RGB32。
    img = img.convertToFormat(img.hasAlphaChannel() ? QImage::Format_ARGB32
                                                    : QImage::Format_RGB32);
    QGuiApplication::clipboard()->setImage(img);
    d->notify(
        qtTrId("已复制图像 %1×%2").arg(img.width()).arg(img.height()));
}


// 片F3:复制当前文件 URL(资源管理器粘贴为文件,聊天工具粘贴为附件)。
// 携带的是盘上原文件——未另存的编辑效果不在其中,文案以「文件」明示语义。
void MainWindow::onCopyFile() {
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const QString path = doc->currentPath();
    if (path.isEmpty() || !QFile::exists(path)) {
        statusBar()->showMessage(qtTrId("原文件已不存在，无法复制文件"), 4000);
        return;
    }
    auto* mime = new QMimeData;   // 所有权移交剪贴板
    mime->setUrls({QUrl::fromLocalFile(path)});
    mime->setText(path);          // 顺带纯文本路径:贴到文本框即为路径
    QGuiApplication::clipboard()->setMimeData(mime);
    d->notify(
        qtTrId("已复制文件：%1").arg(QFileInfo(path).fileName()));
}


// 片F3:粘贴打开。本地文件/目录 URL 优先(语义最完整),其次位图(截图);
// 焦点在文本编辑控件且剪贴板带文本时让位给文本粘贴(同 onCopyImage 的
// 抢键理由;纯位图对文本框无意义,不让位——注:剪贴板完全不可粘贴时本
// 动作已置灰,快捷键自然落回控件默认处理,无需在此兜底)。
void MainWindow::onPasteClipboard() {
    { if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive) && !QGuiApplication::focusWindow()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20); } const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    if (mime && mime->hasText() && pasteIntoFocusedEditor()) return;
    if (mime) {
        if (mime->hasUrls()) {
            const auto urls = mime->urls();
            for (const QUrl& url : urls) {   // 先本地文件/目录(语义最完整)
                const QString local = url.toLocalFile();
                if (!local.isEmpty() && QFileInfo::exists(local)) {
                    d->openIncomingTarget(local);
                    return;
                }
            }
            // F11(Codex 复核低级项):本地都不命中时,可能是浏览器「复制图片
            // 地址」给的 http(s) URL MIME——按网络图片下载打开,避免「粘贴可用
            // 却无处理」的不一致。
            for (const QUrl& url : urls) {
                const QString sc = url.scheme().toLower();
                if ((sc == QLatin1String("http") || sc == QLatin1String("https"))
                    && openImageFromUrl(url.toString()))
                    return;
            }
        }
        if (mime->hasImage()) {
            const QImage img = qvariant_cast<QImage>(mime->imageData());
            if (!img.isNull() && d->pasteImageData(img)) return;
        }
        // F11:剩下的可能是网络图片链接。本地文件/位图都不匹配才走此路——
        // 焦点在文本框时上面的让位已 return,不会误把正在编辑的 URL 抢去下载。
        if (mime->hasText()) {
            const QString text = mime->text().trimmed();
            if (UrlImageFetcher::looksLikeSupportedUrl(QUrl(text, QUrl::StrictMode))
                && openImageFromUrl(text))
                return;
        }
    }
    statusBar()->showMessage(qtTrId("剪贴板中没有可打开的图像或文件"), 4000);
}


// 片F3:剪贴板位图(截图)落成临时 PNG 再走常规打开——文档会话基于文件,
// 落盘后另存/撤销/翻页(同目录即粘贴历史)全链路自然可用。导出目录由
// ClipboardFileCache 加锁并按保留期回收,不污染用户图片库。
bool MainWindow::Impl::pasteImageData(const QImage& image) {
    QString error;
    auto directory = ClipboardFileCache::shared().createDirectory(&error);
    if (!directory) {
        QMessageBox::warning(q, qtTrId("粘贴失败"),
                             qtTrId("无法创建临时目录: %1")
                                 .arg(error.isEmpty()
                                          ? QDir::tempPath() : error));
        return false;
    }
    const QString path = QDir(directory->path()).filePath(
        QStringLiteral("pasted.png"));
    if (!image.save(path, "PNG")) {
        QMessageBox::warning(q, qtTrId("粘贴失败"),
                             qtTrId("无法写入临时文件: %1").arg(path));
        return false;
    }
    // The opened document may outlive this function; retain the completed
    // export while the cache's expiry pass owns eventual cleanup.
    directory->retain();
    m_lastPastedPath = path;
    openPath(path);
    return true;
}


void MainWindow::openClipboardImageThen(const QString& followUp) {
    { if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive) && !QGuiApplication::focusWindow()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20); } const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    const QImage img = mime && mime->hasImage() ? qvariant_cast<QImage>(mime->imageData()) : QImage();
    if (img.isNull()) {
        statusBar()->showMessage(qtTrId("剪贴板中没有可打开的图像或文件"), 4000);
        return;
    }
    d->m_lastPastedPath.clear();
    if (!d->pasteImageData(img) || d->m_lastPastedPath.isEmpty()) return;
    d->m_clipboardFollowUp = followUp;
    d->m_clipboardFollowUpPath = d->m_lastPastedPath;
}


// 片F3a(Codex 中级修正):粘贴可用态只做轻量格式探测——hasImage/hasUrls
// 仅查 formats 列表,不取 urls 数据、不探文件存在性。OLE 延迟渲染、远程
// 桌面剪贴板、网络路径场景下取数据/探盘会在 UI 线程阻塞(dataChanged 可能
// 高频到达)。URL 本地性与存在性校验留给粘贴触发时,失败有状态栏兜底提示。
void MainWindow::Impl::refreshPasteAction() {
    if (!m_pasteAct) return;
    { if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive) && !QGuiApplication::focusWindow()) return; } const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    // 可用态只做轻量格式探测(片F3a 边界,Codex 复核重申):绝不在高频
    // dataChanged 上取任何剪贴板数据——含文本。有文本即乐观启用,真正能否
    // 打开(网址 vs 无意义文本)推迟到触发时(onPasteClipboard,用户主动,
    // 取数据可接受)判定;避免 OLE 延迟渲染/远程桌面剪贴板取数阻塞 UI 线程。
    m_pasteAct->setEnabled(
        mime && (mime->hasImage() || mime->hasUrls() || mime->hasText()));
}


// F11(P42)片1:文件菜单「打开网络图片…」。自绘 UrlOpenDialog 替换
// QInputDialog(剪贴板是链接时预填);非阻塞 open()(可测),accepted 后
// 转 openImageFromUrl 下载并打开。对话框成员懒建复用。
void MainWindow::onOpenFromUrl() {
    QString preset;
    const QMimeData* mime = (QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive) && !QGuiApplication::focusWindow()) ? nullptr : QGuiApplication::clipboard()->mimeData();
    if (mime && mime->hasText()) {
        const QString text = mime->text().trimmed();
        if (UrlImageFetcher::looksLikeSupportedUrl(QUrl(text, QUrl::StrictMode)))
            preset = text;   // 剪贴板是链接:预填省得手打
    }
    if (!d->m_urlOpenDialog) {
        d->m_urlOpenDialog = new UrlOpenDialog(d->m_ctx ? d->m_ctx->config() : nullptr,
                                            this);
        // 片4:成功关框 toast「已打开 · 文件名」+ 副本落盘提示(设计 §11)。
        connect(d->m_urlOpenDialog, &QDialog::accepted, this, [this]() {
            const QString name = d->m_urlOpenDialog->successFileName();
            if (!name.isEmpty())
                d->notify(
                    qtTrId("已打开 · %1").arg(name));
        });
        connect(d->m_urlOpenDialog, &UrlOpenDialog::copyKept, this,
                [this](const QString& dest) {
            d->notify(
                qtTrId("已保留副本：%1").arg(dest));
        });
        connect(d->m_urlOpenDialog, &UrlOpenDialog::copyFailed, this,
                [this](const QString& dest) {
            statusBar()->showMessage(
                qtTrId("保留副本失败：%1").arg(dest), 5000);
        });
        // 片2:主钮发 downloadRequested → 缝 openImageFromUrl 受理后进
        // 加载态;fetcher 惰性建成后把 progress/fetched/failed 回喂对话框
        // (UniqueConnection,复用对话框不重复接线)。
        connect(d->m_urlOpenDialog, &UrlOpenDialog::downloadRequested, this,
                [this](const QString& url) {
            // 复核修正(高):fetcher 在飞时 openImageFromUrl 返回 true=
            // 「已受理(排队被拒)」——旧下载不归本框,不进加载态,免把
            // 旧请求的进度/结果认领成新 URL(状态栏已提示排队)。
            const bool wasBusy = d->m_urlFetcher && d->m_urlFetcher->isBusy();
            if (!openImageFromUrl(url)) {
                statusBar()->showMessage(
                    qtTrId("无效的图片网址：%1").arg(url), 4000);
                return;   // 对话框留输入态改 URL
            }
            if (wasBusy) return;
            if (d->m_urlFetcher) {
                connect(d->m_urlFetcher, &UrlImageFetcher::progress,
                        d->m_urlOpenDialog, &UrlOpenDialog::setProgress,
                        Qt::UniqueConnection);
                // 片3:完成→成功卡停留;失败→按分型出卡(取消静默回输入)。
                connect(d->m_urlFetcher, &UrlImageFetcher::fetched,
                        d->m_urlOpenDialog, &UrlOpenDialog::showSuccess,
                        Qt::UniqueConnection);
                connect(d->m_urlFetcher, &UrlImageFetcher::failedWithKind,
                        d->m_urlOpenDialog, &UrlOpenDialog::showFailure,
                        Qt::UniqueConnection);
            }
            d->m_urlOpenDialog->enterLoading();
        });
        connect(d->m_urlOpenDialog, &UrlOpenDialog::cancelRequested, this,
                [this]() {
            if (d->m_urlFetcher) d->m_urlFetcher->cancel();
        });
    }
    // 片1复核中1:对话框已显示时重触发只前置,不清用户正在编辑的内容
    // (剪贴板无链接时 preset 为空,盲 setUrl 会清空输入)。
    if (d->m_urlOpenDialog->isVisible()) {
        d->m_urlOpenDialog->raise();
        d->m_urlOpenDialog->activateWindow();
        return;
    }
    d->m_urlOpenDialog->setUrl(preset);
    d->m_urlOpenDialog->open();
}


// F11:网络 URL 直接打开执行体(Q_INVOKABLE 测试缝)。校验协议后惰性起
// UrlImageFetcher:fetched→openPath 接现有打开流程,failed→状态栏提示。
// 返回值:URL 协议不受支持→false(调用方另作处理/提示);已受理(发起下载
// 或因在飞排队被拒并提示)→true。
bool MainWindow::openImageFromUrl(const QString& url) {
    const QUrl parsed(url.trimmed(), QUrl::StrictMode);
    if (!UrlImageFetcher::looksLikeSupportedUrl(parsed)) return false;

    if (!d->m_urlFetcher) {
        d->m_urlFetcher = new UrlImageFetcher(this);
        d->m_urlFetcher->setObjectName(QStringLiteral("urlImageFetcher"));
        connect(d->m_urlFetcher, &UrlImageFetcher::fetched, this,
                [this](const QString& localPath) {
            d->notify(
                qtTrId("已下载：%1").arg(QFileInfo(localPath).fileName()));
            d->openPath(localPath);   // 临时区文件走常规打开(同片F3 粘贴落盘)
        });
        // 复核修正(中):状态栏提示走分型口——用户取消不再报「失败」。
        connect(d->m_urlFetcher, &UrlImageFetcher::failedWithKind, this,
                [this](int kind, const QString& err, const QString&) {
            if (kind == int(UrlImageFetcher::FailKind::Cancelled)) {
                statusBar()->showMessage(qtTrId("已取消下载"), 2000);
                return;
            }
            statusBar()->showMessage(
                qtTrId("下载图片失败：%1").arg(err), 5000);
        });
    }
    if (d->m_urlFetcher->isBusy()) {
        statusBar()->showMessage(qtTrId("已有图片正在下载，请稍候"), 3000);
        return true;   // 链接有效、已受理,只是排队被拒
    }
    statusBar()->showMessage(
        qtTrId("正在下载：%1").arg(parsed.toString()), 0);
    d->m_urlFetcher->fetch(parsed);
    return true;
}


// 片F4:设为壁纸执行体。取完整编辑结果并应用旋转/翻转
// →按窗口所在屏物理像素降采样→落 AppData 时间戳唯一名(旧壁纸源
// 可能仍被系统引用,不就地覆盖)→注册表样式键 + SPI 广播→成功后清旧产物。
// ui/wallpaper/dryRun(测试缝,不进设置 UI):跳过真实系统调用,其余路径
// 原样执行,供自动化验证取帧/落盘/样式绑定而不改测试机桌面。
void MainWindow::Impl::setWallpaperWithStyle(WallpaperStyle style) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const auto full = q->ensureFullOrientedCurrentImage();
    if (!full.fullAvailable) return;
    QImage img = full.image;
    if (img.isNull()) {
        q->statusBar()->showMessage(qtTrId("当前没有可用图像"), 4000);
        return;
    }
    const QString baseDir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (baseDir.isEmpty()) {   // 片F4a(Codex 低级修正):异常环境显式报错
        QMessageBox::warning(q, qtTrId("设为壁纸失败"),
                             qtTrId("无法定位应用数据目录"));
        return;
    }
    const QScreen* scr = q->screen() ? q->screen() : QGuiApplication::primaryScreen();
    const QSize screenPx = scr ? scr->size() * scr->devicePixelRatio() : QSize();
    const QString wallpaperDir = baseDir + QStringLiteral("/wallpaper");
    const QString target = WallpaperSetter::uniqueTargetPath(
        wallpaperDir, QDateTime::currentDateTime());
    const bool dryRun =
        m_ctx->config() && m_ctx->config()
            ->get(QStringLiteral("ui/wallpaper/dryRun"), false).toBool();

    QString err;
    if (!WallpaperSetter::prepareImageFile(img, screenPx, style, target, &err)
        || (!dryRun && !WallpaperSetter::applySystem(target, style, &err))) {
        QMessageBox::warning(q, qtTrId("设为壁纸失败"), err);
        return;
    }
    WallpaperSetter::cleanupOldWallpapers(wallpaperDir, target);
    const QStringList kStyleNames = {
        qtTrId("填充"), qtTrId("居中"), qtTrId("平铺")};
    q->statusBar()->showMessage(
        qtTrId("已设为桌面壁纸（%1）")
            .arg(kStyleNames[static_cast<int>(style)]),
        4000);
}

}  // namespace janus::ui
