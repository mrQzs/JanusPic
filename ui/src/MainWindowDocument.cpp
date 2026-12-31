#include <QCoreApplication>
#include "MainWindowImpl.h"
#include "janus/ui/ScreenshotLibraryWindow.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/PinWindowManager.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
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


#include "InfoManagerDialog.h"
#include "ScreenshotHotkeyUtils.h"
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


// R1/T2.5:喂解码视口提示(物理像素=视口×DPR;高 DPI 下不糊)。降采样
// 行为在此启用——「放大/1:1 回清晰」联动(m_zoomSharpenTimer)已就位:
// zoom>1 于降采样帧上防抖触发 requestFullResolution,替换帧经 P13
// restoreViewState 保持视图。触发点:构造尾/resize/DPR 变化。
void MainWindow::updateViewportHint() {
    if (!d->m_ctx || !d->m_ctx->document() || !d->m_view || !d->m_view->viewport()) return;
    const qreal dpr = d->m_view->viewport()->devicePixelRatioF();
    const QSize phys = (QSizeF(d->m_view->viewport()->size()) * dpr).toSize();
    d->m_ctx->document()->setViewportHint(phys);
}


void MainWindow::openImage(const QString& path) { d->openPath(path); }


void MainWindow::Impl::openPath(const QString& path, bool knownDirIntent, bool leaveConfirmed) {
    if (path.isEmpty() || !m_ctx) return;
    if (m_editPromptActive || m_saveInProgress
        || (!leaveConfirmed && !confirmLeaveEditedImage())) return;
    // 复核修正(中3):任何显式打开请求都标记在案——启动三选分支(singleShot
    // 0ms)以此让位。压缩包/目录 seed 异步扫描期间文档未打开,不能靠
    // isOpen() 推断;事件循环后置位无害(启动分支已跑完)。
    m_startupOpenRequested = true;

    // 建立浏览上下文（best-effort），但始终打开用户精确请求的文件——避免失效的
    // 最近文件 / 非图片 seed 被 navigator 的"回退首张"策略静默打开成另一张图。
    // T9.2 复核修正(中1):换目标即作废旧目录的 pending 多图意图。
    // 四轮确认修正(低):目录意图在 setCurrent **前**捕获——目录若在此后
    // 失效,navigator 会按「缺失文件 seed」转扫父目录并照样受理,丢失意图
    // 会让收口逻辑接不到 seedWasDirectory 完成事件(TOCTOU 白屏)。
    m_pendingScanActions.clear();
    const bool dirIntent = knownDirIntent || QFileInfo(path).isDir();
    auto* nav = m_ctx->navigator();
    const bool accepted = nav && nav->setCurrent(path);
    // F21 压缩包直读:seed 为 .zip/.cbz/.rar/... 时 setCurrent 进 archive 模式(异步
    // 抽取)。**勿 eager doc->open**(压缩包非可解码图片,否则误弹「打不开」);首图/
    // 错误由 onDirectoryScanCompleted 接管(与目录 seed 同机制)。
    if (nav && nav->isArchiveContext()) {
        // F21 浏览器片4:普通 openPath 受理 archive seed 即清旧定位意图
        // (跨档残留防——openPathInArchive 自会重挂)。
        m_pendingArchiveLocateId = -1;
        m_pendingArchiveLocateDp.clear();
        if (nav->isScanning()) {
            // 新开压缩包:m_lastOpenPath 记**压缩包路径**(最近文件/会话恢复/重试用);
            // 关旧文档 + 清缩略图(否则抽取窗口内旧图仍开着,其删除/改名/移动作用于
            // 上一张**真实文件**,片3复审高1);首图/错误由 onDirectoryScanCompleted 接管。
            m_lastOpenPath = path;
            if (m_tabModel) {
                auto& tab = m_tabModel->activeTab();
                tab.path = path;
                tab.isArchive = true;
                tab.archivePath = path;
                tab.title = QFileInfo(path).fileName();
                syncTabBarUi();
            }
            if (auto* doc = m_ctx->document(); doc && doc->isOpen()) {
                // 五轮修正(低):先登记再 close()——closed 同步发布,插件订阅
                // 者嵌套事件循环时 queued closed 可能在 close() 返回前被消费。
                ++m_seedClosesInFlight;
                doc->close();
            }
            clearThumbnails();
            q->statusBar()->showMessage(
                qtTrId("正在打开压缩包: %1").arg(QFileInfo(path).fileName()), 2000);
        } else {
            // 已加载压缩包内跳页(缩略图点击等,setCurrent 已把游标定到该页)→ 开之。
            // **不改 m_lastOpenPath**:path 是临时页路径,改了会污染最近文件/会话恢复
            //(工作流复审:缩略图跳页后重启压缩包恢复失效、最近文件留死条目)。
            openCurrent(true);
        }
        return;
    }
    // 确认轮修正(中):目录 seed 与压缩包同级收口——不得落入 doc->open
    //(把目录当图片异步解码必败,晚到的失败/closed 事件还会盖掉扫描终态)。
    // 同步关旧文档并计入收口令牌(closed 处理器据此让位扫描终态),首图/
    // 空目录/不可读错误由 onDirectoryScanCompleted 接管。
    if (dirIntent) {
        // 三/四轮确认修正(低):两证齐全才收口——受理契约(setCurrent 返回)
        // + 目录仍在(TOCTOU 复验:受理后目录被删/断连时,navigator 已按缺失
        // 文件转扫父目录,完成事件无 seedWasDirectory,关档会留无人接管的
        // 白屏)。任一不满足:不关旧档、不清缩略图、不改 m_lastOpenPath。
        if (!accepted || !QFileInfo(path).isDir()) {
            // 六/七轮修正(低,替代五轮弃养标记):setCurrent 已改写导航上下
            // 文(entries 清空、dirPath 指向消失目录或其被转扫的父目录),
            // 且旧档若来自压缩包,archive 会话已被退出释放。
            // - 旧档仍开:重 seed 恢复上下文——当前显示页仍是真实文件则按
            //   它(普通文件原目录 Next/Prev 归位);已失效(压缩包临时页随
            //   会话清理)则回落 m_lastOpenPath(压缩包真身,重进 archive
            //   模式,F21 会话恢复同口径回到首页)。代际推进使弃养扫描的
            //   完成事件不发布(名匹配隔离会误吞同目录合法后继,已弃用)。
            // - 无档可回:navigator reset——不留隐藏的父目录上下文,方向键
            //   不得意外打开父目录图片;在飞扫描同被代际作废。
            auto* doc = m_ctx->document();
            const bool docOpen = doc && doc->isOpen();
            const QString cur = docOpen ? doc->currentPath() : QString();
            const bool curUsable = !cur.isEmpty() && QFileInfo(cur).isFile();
            const QString target = curUsable ? cur : m_lastOpenPath;
            if (nav) {
                if (docOpen && !target.isEmpty() && QFileInfo(target).exists())
                    nav->setCurrent(target);
                else
                    nav->reset();
            }
            QMessageBox::warning(q, qtTrId("打开失败"),
                                 qtTrId("无法打开文件夹: %1").arg(path));
            return;
        }
        m_lastOpenPath = path;
        if (m_tabModel) {
            auto& tab = m_tabModel->activeTab();
            tab.path = path;
            tab.activeFilePath = path;
            tab.isArchive = false;
            tab.title = QFileInfo(path).fileName();
            syncTabBarUi();
        }
        if (auto* doc = m_ctx->document(); doc && doc->isOpen()) {
            ++m_seedClosesInFlight;   // 五轮修正(低):登记先于 close()
            doc->close();
        }
        clearThumbnails();
        q->statusBar()->showMessage(qtTrId("正在扫描: %1").arg(path), 2000);
        return;
    }
    m_lastOpenPath = path;   // 普通打开:记路径(错误态「重试」复用)
    if (m_tabModel) {
        auto& tab = m_tabModel->activeTab();
        tab.path = path;
        tab.activeFilePath = path;
        tab.isArchive = false;
        tab.title = QFileInfo(path).fileName();
        syncTabBarUi();
    }
    if (nav && !accepted) clearThumbnails();
    auto* doc = m_ctx->document();
    if (doc && !doc->open(path)) {
        clearThumbnails();
        QMessageBox::warning(q, qtTrId("打开失败"),
                             qtTrId("无法打开: %1").arg(path));
    }
}


void MainWindow::Impl::openCurrent(bool leaveConfirmed) {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document()  : nullptr;
    if (!nav || !doc) return;
    const QString path = nav->currentPath();
    if (path.isEmpty()) return;
    if (m_editPromptActive || m_saveInProgress
        || (!leaveConfirmed && !confirmLeaveEditedImage())) return;
    if (!doc->open(path))
        QMessageBox::warning(q, qtTrId("打开失败"),
                             qtTrId("无法解码: %1").arg(path));
}


void MainWindow::Impl::watchCurrentDir() {
    if (!m_dirWatcher) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QString path = doc ? doc->currentPath() : QString();
    if (path.isEmpty()) return;
    const QString dir = QFileInfo(path).absolutePath();
    if (dir.isEmpty() || dir == m_watchedDir) return;
    if (!m_watchedDir.isEmpty()) m_dirWatcher->removePath(m_watchedDir);
    m_watchedDir = dir;
    m_dirWatcher->addPath(dir);
}


void MainWindow::onDirectoryChanged() {
    auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    if (!nav) return;
    // F21(工作流复审低):archive 模式内容不变、不靠文件监控;抽取期旧普通目录的
    // 残留监控若被外部改动触发,refresh 早退→count()==0→误报「文件已删除,目录已空」。
    // archive 上下文一律忽略目录变更。
    if (nav->isArchiveContext()) return;
    if (d->m_editPromptActive || d->m_saveInProgress) return;
    if (d->m_editorSession->isModified() && !QFileInfo::exists(d->m_editorSession->path())) {
        // B3-10 警告:常驻到问题解决(另存 / 放弃编辑 / 换图,见 updateStatus)。
        const QString warning = qtTrId("源文件已被移除，未保存的编辑仍保留；请另存副本。");
        if (d->m_statusBar) d->m_statusBar->setWarning(warning);
        if (auto* banner = d->ensureSourceBanner())
            banner->present(warning, QDir::toNativeSeparators(d->m_editorSession->path()));
        return;
    }
    const bool stillThere = nav->refresh();
    d->syncThumbnails();
    d->updateFindCount();   // 文件夹里增删了文件:查找计数跟着变
    if (d->m_ctx && d->m_ctx->eventBus())
        d->m_ctx->eventBus()->publish(QString::fromUtf8(janus::core::topics::kDirectoryChanged), {});

    if (stillThere) {
        d->updateStatus();   // N/M 计数可能变了
        return;
    }
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    // Do not close or discard unsaved edits when the open file still exists on disk
    // (e.g. magic-sniffed extensionless image or excluded by an active name filter).
    if (d->m_editorSession->isModified()
        || (doc && doc->isOpen() && !doc->currentPath().isEmpty()
            && QFileInfo::exists(doc->currentPath()))) {
        d->updateStatus();
        return;
    }
    if (nav->count() == 0) {
        if (d->m_view) d->m_view->setPlaceholder(qtTrId("当前文件已删除，目录已空"));
        if (doc) doc->close();
        statusBar()->showMessage(qtTrId("当前文件已删除，目录已空"));
    } else {
        // refresh 已把 index 钳到原位置（邻居）→ 异步打开它
        d->openCurrent();
    }
}


void MainWindow::onActionOpen() {
    if (!d->m_ctx || d->m_editPromptActive || d->m_saveInProgress) return;
    QStringList pats;
    if (auto* reg = d->m_ctx->imageSources())
        for (const QString& e : reg->supportedExtensions())
            pats << (QStringLiteral("*.") + e);
    pats.removeDuplicates();
    // F21:压缩包扩展名独立成过滤组(不混入 supportedExtensions——否则文件夹扫描
    // 会把压缩包当图片、registry.open 必失败)。清单与 ArchiveExtractor::archiveExtensions
    // 一致(core 私有,此处 UI 就近硬列;v1 取舍)。
    const QString filter =
        qtTrId("图片 (%1);;压缩包 (*.zip *.cbz *.rar *.cbr *.7z *.cb7);;所有文件 (*)")
            .arg(pats.join(' '));
    const QString path = QFileDialog::getOpenFileName(this, qtTrId("打开图片或压缩包"), {}, filter);
    if (!path.isEmpty()) d->openPath(path);
}


void MainWindow::onActionOpenFolder() {
    if (!d->m_ctx || d->m_editPromptActive || d->m_saveInProgress) return;
    const QString dir = QFileDialog::getExistingDirectory(this, qtTrId("打开文件夹"));
    if (dir.isEmpty()) return;
    // 四轮确认修正(低):与拖放/粘贴/CLI 同链走 openPath 目录分支——意图
    // 捕获、受理契约、TOCTOU 复验、收口令牌单点维护,不再自铺副本。
    // 五轮修正(低):选择器权威知道这是目录,显式传意图——目录在入口
    // stat 前消失也不回退成「当文件开」。
    d->openPath(dir, /*knownDirIntent=*/true);
}


void MainWindow::onNavNext()  {
    auto* n = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    if (!n) return;
    // 循环浏览关:到末张停(P25 常规)。
    if (!d->m_wrapAround && n->count() > 0 && n->index() >= n->count() - 1) return;
    if (!d->confirmLeaveEditedImage()) return;
    n->next();
    d->openCurrent(true);
}

void MainWindow::onNavPrev()  {
    auto* n = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    if (!n) return;
    if (!d->m_wrapAround && n->index() <= 0) return;
    if (!d->confirmLeaveEditedImage()) return;
    n->previous();
    d->openCurrent(true);
}

void MainWindow::onNavFirst() {
    if (auto* n = d->m_ctx ? d->m_ctx->navigator() : nullptr; n && d->confirmLeaveEditedImage()) {
        n->first(); d->openCurrent(true);
    }
}

void MainWindow::onNavLast() {
    if (auto* n = d->m_ctx ? d->m_ctx->navigator() : nullptr; n && d->confirmLeaveEditedImage()) {
        n->last(); d->openCurrent(true);
    }
}


// T9.2:扫描窗口的多图入口排队——entries() 此期只含 seed 单条,直接
// 消费会把放映/对比/批处理建在部分列表上(设计门一审高2);排队到
// scanCompleted 统一执行(窗口=后台扫描耗时,用户感知为略迟弹出)。
bool MainWindow::Impl::deferIfScanning(std::function<void()> retry) {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || !nav->isScanning()) return false;
    m_pendingScanActions << std::move(retry);
    q->statusBar()->showMessage(qtTrId("目录扫描中,稍候…"), 2000);
    return true;
}


void MainWindow::Impl::openNextSiblingOf(const QString& path) {
    const QFileInfo fi(path);
    const QDir dir = fi.dir();
    QStringList patterns;
    if (auto* reg = m_ctx ? m_ctx->imageSources() : nullptr)
        for (const QString& e : reg->supportedExtensions()) patterns << QStringLiteral("*.") + e;
    for (const QString& e : janus::core::ArchiveBrowseSession::archiveExtensions())
        patterns << QStringLiteral("*.") + e;
    patterns.removeDuplicates();
    QStringList names = dir.entryList(patterns, QDir::Files | QDir::Readable);
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(names.begin(), names.end(),
              [&collator](const QString& a, const QString& b) { return collator.compare(a, b) < 0; });
    qsizetype here = names.indexOf(fi.fileName(), 0);
    // 大小写不同(或已被移走):按排序位置,取排在它之后的第一个(upper_bound,
    // 不会落回它自己——跳到下一个不能重开同一个坏包)。
    if (here < 0)
        here = std::upper_bound(names.cbegin(), names.cend(), fi.fileName(),
                                [&collator](const QString& a, const QString& b) {
                                    return collator.compare(a, b) < 0;
                                }) - names.cbegin() - 1;
    if (here + 1 >= names.size()) {
        notify(qtTrId("已经是这个文件夹里的最后一个"));
        return;
    }
    openPath(dir.absoluteFilePath(names.at(here + 1)));
}


void MainWindow::Impl::wireBusSubscriptions() {
    auto* bus = m_ctx ? m_ctx->eventBus() : nullptr;
    if (!bus) return;
    QPointer<MainWindow> self(q);
    auto forward = [self](const QString& topic) {
        return [self, topic](const QVariantMap& payload) {
            if (!self) return;
            QMetaObject::invokeMethod(
                self.data(),
                [self, topic, payload] {
                    if (self) self->onDocumentEvent(topic, payload);
                },
                Qt::QueuedConnection);
        };
    };
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentOpened),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentOpened)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentLoading),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentLoading)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentClosed),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentClosed)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentError),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentError)));

    // B2:跨层放映请求(收藏夹「放映收藏」/浏览器「放映选中」)。
    // payload: {paths: QStringList, startIndex: int 可选}。
    bus->subscribe(QString::fromUtf8(janus::core::topics::kSlideshowRequested),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       const QStringList paths =
                           payload.value(QStringLiteral("paths")).toStringList();
                       const int start =
                           payload.value(QStringLiteral("startIndex"), 0).toInt();
                       QMetaObject::invokeMethod(self.data(), [self, paths, start] {
                           if (!self) return;
                           self->d->startSlideshow(paths, start);
                       }, Qt::QueuedConnection);
                   });

    // B1/D9:收藏变化(含插件卸载时的清空广播)→ 放映窗 ★ 态即时刷新。
    bus->subscribe(QStringLiteral("favorites.changed"),
                   [self](const QVariantMap&) {
                       if (!self) return;
                       QMetaObject::invokeMethod(self.data(), [self] {
                           if (self && self->d->m_slideshow)
                               self->d->m_slideshow->refreshFavoritesState();
                       }, Qt::QueuedConnection);
                   });

    // T9.2:目录后台扫描完成 → 全量刷新/pending 多图动作/预读补做/
    // 目录 seed 开首图(navigator 在 GUI 线程发布,仍走 queued 与其余
    // 订阅同规防重入)。
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDirectoryScanCompleted),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       QMetaObject::invokeMethod(self.data(), [self, payload] {
                           if (self) self->onDirectoryScanCompleted(payload);
                       }, Qt::QueuedConnection);
                   });

    // F-B6: Present Page 0 decoded from EOCD mmap in < 15 ms while background extraction runs.
    bus->subscribe(QString::fromUtf8(janus::core::topics::kArchiveFirstPageReady),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       QMetaObject::invokeMethod(self.data(), [self, payload] {
                           if (!self || !self->d->m_ctx) return;
                           auto* nav = self->d->m_ctx->navigator();
                           auto* doc = self->d->m_ctx->document();
                           if (!nav || !nav->isArchiveContext() || !nav->isScanning()) return;
                           if (self->d->m_pendingArchiveLocateId >= 0) return;
                           if ((doc && doc->isOpen()) || self->d->m_seedClosesInFlight > 0) return;
                           const QImage img = payload.value(QStringLiteral("image")).value<QImage>();
                           if (img.isNull() || !self->d->m_view) return;
                           if (self->d->m_stateView) self->d->m_stateView->clear();
                           self->d->m_view->setImage(img, /*fullResolution=*/true);
                           janus::base::perfInstant("archive.first_page_presented");
                       }, Qt::QueuedConnection);
                   });

    bus->subscribe(QString::fromUtf8(janus::uikit::screenshot_topics::kScreenshotLibraryOpen),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       const qint64 recId = payload.value(QStringLiteral("recordId")).toLongLong();
                       const QString origPath = payload.value(QStringLiteral("origPath")).toString();
                       QMetaObject::invokeMethod(self.data(), [self, recId, origPath] {
                           if (!self) return;
                           if (self->isResident())
                               self->leaveResidencyAndShow();
                           self->onScreenshotLibrary();
                           if (self->d->m_screenshotLibrary && (recId > 0 || !origPath.isEmpty())) {
                               self->d->m_screenshotLibrary->locateRecord(recId, origPath);
                           }
                       }, Qt::QueuedConnection);
                   });

    QObject::connect(&janus::uikit::PinWindowManager::instance(),
                     &janus::uikit::PinWindowManager::locateInLibraryRequested,
                     self.data(),
                     [self](qint64 recordId, const QString& archivedOrigPath) {
                         if (!self) return;
                         if (self->isResident())
                             self->leaveResidencyAndShow();
                         self->onScreenshotLibrary();
                         if (self->d->m_screenshotLibrary)
                             self->d->m_screenshotLibrary->locateRecord(recordId, archivedOrigPath);
                     });

    QObject::connect(&janus::uikit::PinWindowManager::instance(),
                     &janus::uikit::PinWindowManager::openInViewerRequested,
                     self.data(),
                     [self](const QString& archivedOrigPath, const QImage& compositedImage) {
                         if (!self) return;
                         if (self->isResident())
                             self->leaveResidencyAndShow();
                         if (!archivedOrigPath.trimmed().isEmpty() && QFileInfo::exists(archivedOrigPath)) {
                             const QString libRoot = janus::core::ScreenshotLibraryStore::defaultLibraryRootDir(
                                 self->d->m_ctx ? self->d->m_ctx->config() : nullptr);
                             const QString dbPath = janus::core::ScreenshotLibraryStore::defaultDatabasePath(libRoot);
                             QString targetPath = archivedOrigPath;
                             if (QFileInfo::exists(dbPath)) {
                                 janus::core::ScreenshotLibraryStore store(dbPath);
                                 if (store.open()) {
                                     if (const auto rec = store.recordByOrigPath(archivedOrigPath);
                                         rec.has_value() && !rec->annotationJson.trimmed().isEmpty()) {
                                         const QString staged = janus::uikit::PngClipboardExporter::materializePngForExternalDrag(
                                             rec->origPath, rec->sha256, rec->annotationJson);
                                         if (!staged.isEmpty())
                                             targetPath = staged;
                                     }
                                 }
                             }
                             self->openImage(targetPath);
                             self->raise();
                             self->activateWindow();
                             return;
                         }
                         if (!compositedImage.isNull()) {
                             janus::uikit::PngClipboardExporter::copyRgbaImageToClipboard(compositedImage);
                             self->onPasteClipboard();
                             self->raise();
                             self->activateWindow();
                         }
                     });

    // B3:编辑对话框「应用并另存为…」→ 对当前(已应用)图走安全另存为。
    bus->subscribe(QString::fromUtf8(janus::core::topics::kSaveAsRequested),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       const auto version = payload.value(QStringLiteral("editorVersion"))
                                                .value<janus::core::EditorVersion>();
                       QMetaObject::invokeMethod(self.data(), [self, version] {
                           if (!self) return;
                           auto* doc = self->d->m_ctx ? self->d->m_ctx->document() : nullptr;
                           if (doc && self->d->m_editorSession->isCurrent(version, doc->stateRevision()))
                               self->onSafeSaveAs();
                       }, Qt::QueuedConnection);
                   });

    // B2-10:后台任务(批量处理)进度——运行中切换模式时的任务卡与状态栏。
    bus->subscribe(QString::fromUtf8(janus::core::topics::kTaskProgress),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       QMetaObject::invokeMethod(self.data(), [self, payload] {
                           if (self) self->d->onTaskProgress(payload);
                       }, Qt::QueuedConnection);
                   });

    // P08：运行时重绑命令快捷键。payload: {id, shortcut}，shortcut 空串=移除绑定。
    bus->subscribe(QStringLiteral("keybindings.changed"),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       const QString id = payload.value(QStringLiteral("id")).toString();
                       const QString sc = payload.value(QStringLiteral("shortcut")).toString();
                       const bool fromGlobalSettings =
                           payload.value(QStringLiteral("fromGlobalHotkeySettings")).toBool();
                       QMetaObject::invokeMethod(self.data(), [self, id, sc, fromGlobalSettings]() {
                           if (!self) return;
                           if (QAction* act = self->d->m_commandActions.value(id))
                               act->setShortcut(sc.isEmpty() ? QKeySequence()
                                                             : QKeySequence::fromString(sc));
                           if (!fromGlobalSettings
                               && id == QLatin1String("com.janus.screenshot.capture-region")) {
                               if (auto* cfg = self->d->m_ctx ? self->d->m_ctx->config() : nullptr) {
                                   if (sc.isEmpty()) {
                                       cfg->set(QStringLiteral("screenshot/globalHotkeyEnabled"), false);
                                       emit self->trayConfigChanged();
                                   } else if (writeConfiguredScreenshotHotkey(cfg, sc).valid) {
                                       cfg->set(QStringLiteral("screenshot/globalHotkeyEnabled"), true);
                                       emit self->trayConfigChanged();
                                   }
                               }
                           }
                       }, Qt::QueuedConnection);
                   });
}


// R1/T3.1:延迟视觉块——150ms 到期(或画布本无帧时立即)才清屏+显示加载
// 指示。清屏用 ForReload 变体暂存视图前态(P13 锁定缩放在未预读命中路径
// 的既有语义,原样保留);读出/缩放%随旧帧一起保留到此刻才清。
void MainWindow::applyDeferredLoadingVisuals() {
    if (d->m_pendingLoadingPath.isEmpty()) return;
    if (d->m_statusBar) { d->m_statusBar->clearReadout(); d->m_statusBar->clearZoom(); }
    if (d->m_view) d->m_view->clearImageForReload();
    if (d->m_stateView)
        // S-STATES 片1:传全路径供加载卡统计行取真实文件大小。
        d->m_stateView->showLoading(QFileInfo(d->m_pendingLoadingPath).fileName(),
                                 d->m_pendingLoadingPath);
}


bool MainWindow::loadingStateVisibleForTest() const {
    return d->m_stateView && d->m_stateView->isVisible() &&
           d->m_stateView->currentKindForTest() == StateView::Kind::Loading;
}


bool MainWindow::canvasHasImageForTest() const {
    return d->m_view && !d->m_view->imageSize().isEmpty();
}


// ---- F18 片3c:APNG 异步解码单槽状态机(设计 §3.1,四审契约定案) ----
// 语义:opened 时静态首帧已显示(qpng 解默认图),全帧组帧投递 worker;
// 严格一个 active 任务 + 一个 latest-wins pending;所有世代失效点
// (opened/loading/closed/error/编辑冻结)自增计数并取消 active+清 pending;
// 完成回主线程按 世代+(size,mtime) 快照复核后才安装,安装即清撤销历史
// (动画不参与编辑撤销,与 QMovie 通道一致)。

namespace { std::atomic<int> s_apngDecodeDelayMs{0}; }   // E2E 世代用例注入


void MainWindow::setApngDecodeDelayForTest(int ms) {
    s_apngDecodeDelayMs.store(ms > 0 ? ms : 0, std::memory_order_relaxed);
}


void MainWindow::Impl::invalidateApngCandidate() {
    if (m_apngCancel) m_apngCancel->store(true);   // 取消 active(资源尽早让出)
    m_apngPending = ApngRequest{};                 // pending 一并作废
}


void MainWindow::Impl::startApngDecode(const QString& path) {
    // 快照一致性(二审中5 + 六审中1):(size,mtime) 在**请求时**一次捕获,
    // pending 排水沿用——延后捕获会让「首帧与动画同文件版本」在整个旧任务
    // 时长内失守。
    const QFileInfo fi(path);
    const ApngRequest req{path, fi.size(), fi.lastModified(), m_editorSession->version()};
    if (m_apngWatcher) {                 // active 在飞:latest-wins pending
        if (m_apngCancel) m_apngCancel->store(true);
        m_apngPending    = req;
        return;
    }
    launchApngTask(req);
}


void MainWindow::Impl::launchApngTask(const ApngRequest& req) {
    const auto version = req.version;
    const QString path = req.path;
    // 令牌每任务独立、worker 闭包共同持有(关窗后 worker 读令牌不悬挂,
    // 永不复位复用故旧任务不会错过取消)。
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_apngCancel = cancel;
    const qint64    size0  = req.size;
    const QDateTime mtime0 = req.mtime;
    const int delayMs = s_apngDecodeDelayMs.load(std::memory_order_relaxed);
    auto future = QtConcurrent::run(
        [path, cancel, delayMs]() -> janus::core::ApngResult {
            if (delayMs > 0) QThread::msleep(ulong(delayMs));
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return {};
            // 读取前门禁(二审高2):限量读 64MB+1 判超限,不单信 size()
            // (防查后增长);GUI 线程不构造整文件快照。
            constexpr qint64 kMaxRead = 64LL * 1024 * 1024 + 1;
            const QByteArray data = f.read(kMaxRead);
            if (qint64(data.size()) >= kMaxRead) return {};
            return janus::core::decodeApng(data, cancel.get());
        });
    auto* watcher = new QFutureWatcher<janus::core::ApngResult>(q);
    m_apngWatcher = watcher;
    connect(watcher, &QFutureWatcher<janus::core::ApngResult>::finished, q,
            [this, watcher, version, path, size0, mtime0] {
        // takeResult 取走共享态里的结果(六审中2:result() 只拷贝,future
        // 驻留要等 deleteLater 才释放——pending 起飞前旧输出会与新任务
        // 分配重叠,突破单槽内存假设)。
        janus::core::ApngResult result = watcher->future().takeResult();
        watcher->deleteLater();
        if (m_apngWatcher == watcher) { m_apngWatcher = nullptr; m_apngCancel.reset(); }
        // pending 排水:其请求世代仍为当前才起飞(期间任何失效点都清过
        // pending);有 pending 即说明本结果已被更新请求取代,先释放再飞。
        if (!m_apngPending.path.isEmpty()) {
            const ApngRequest next = m_apngPending;
            m_apngPending = ApngRequest{};
            result = janus::core::ApngResult{};        // 旧驻留先归还(六审中2)
            auto* doc = m_ctx ? m_ctx->document() : nullptr;
            if (doc && m_editorSession->isCurrent(next.version, doc->stateRevision()))
                launchApngTask(next);
            return;
        }
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !m_editorSession->isCurrent(version, doc->stateRevision())) return;
        if (!result.valid()) return;                   // 失败/超限:维持静显首帧
        const QFileInfo now(path);                     // 快照复核(请求时基准)
        if (now.size() != size0 || now.lastModified() != mtime0) return;
        if (!m_view) return;
        const QScopedValueRollback presenting(m_editorSourceChanging, true);
        if (m_pixelResidency) m_pixelResidency->cancel();
        m_view->setFrameSequence(std::move(result));
        // 与 QMovie 通道同语义:动画不参与编辑撤销,清空使动作置灰。
        m_editorSession->startAnimation(m_view->currentSourceImage(), version, doc->stateRevision());
        refreshUndoActions();
    });
    watcher->setFuture(future);
}


void DocumentActionStateBinder::apply(const DocumentActionSnapshot& snap) const {
    const bool active = snap.active();
    const bool writable = snap.writableFile();
    if (propertiesAct)       propertiesAct->setEnabled(active);
    if (safeSaveAct)         safeSaveAct->setEnabled(active);
    if (metadataPrivacyAct)  metadataPrivacyAct->setEnabled(snap.canEditMetadata());
    if (quickSaveMenu)       quickSaveMenu->setEnabled(writable);
    if (printAct)            printAct->setEnabled(active);
    if (shareAct)            shareAct->setEnabled(active);
    if (openWithAct)         openWithAct->setEnabled(active);
    if (revealInExplorerAct) revealInExplorerAct->setEnabled(snap.canRevealInExplorer());
    if (deleteAct)           deleteAct->setEnabled(writable);
    if (renameAct)           renameAct->setEnabled(writable);
    if (copyToAct)           copyToAct->setEnabled(active);
    if (moveToAct)           moveToAct->setEnabled(writable);
    if (copyImageAct)        copyImageAct->setEnabled(active);
    if (copyFileAct)         copyFileAct->setEnabled(active);
    if (wallpaperMenu)       wallpaperMenu->setEnabled(active);
    if (lockScreenAct)       lockScreenAct->setEnabled(snap.canSetLockScreen());
}

DocumentActionStateBinder MainWindow::Impl::documentActionBinder() const {
    return DocumentActionStateBinder{
        m_propertiesAct,
        m_safeSaveAct,
        m_metadataPrivacyAct,
        m_quickSaveMenu,
        m_printAct,
        m_shareAct,
        m_openWithAct,
        m_revealInExplorerAct,
        m_deleteAct,
        m_renameAct,
        m_copyToAct,
        m_moveToAct,
        m_copyImageAct,
        m_copyFileAct,
        m_wallpaperMenu,
        m_lockScreenAct,
    };
}

MainWindow::Impl::CachedDocMeta MainWindow::Impl::resolveDocumentMeta(const QString& path) {
    CachedDocMeta out;
    if (path.isEmpty()) return out;
    const QFileInfo info(path);
    const qint64 size = info.exists() ? info.size() : -1;
    const qint64 mtimeMs = info.exists() ? info.lastModified().toMSecsSinceEpoch() : -1;
    if (size >= 0) {
        const auto it = m_metaCache.constFind(path);
        if (it != m_metaCache.constEnd() && it->size == size && it->mtimeMs == mtimeMs) {
            return *it;
        }
    }
    out.size = size;
    out.mtimeMs = mtimeMs;
    out.meta = janus::core::readImageMetadata(path);
    out.losslessMetadata = janus::core::isLosslessMetadataFormat(path);
    if (size >= 0) {
        if (!m_metaCache.contains(path)) {
            constexpr int kMaxMetaCacheEntries = 128;
            while (m_metaCacheOrder.size() >= kMaxMetaCacheEntries) {
                m_metaCache.remove(m_metaCacheOrder.takeFirst());
            }
            m_metaCacheOrder.append(path);
        }
        m_metaCache.insert(path, out);
    }
    return out;
}

void MainWindow::Impl::scheduleConfigSync() {
    if (m_configSyncTimer) {
        m_configSyncTimer->start();
    } else if (m_ctx && m_ctx->config()) {
        m_ctx->config()->sync();
    }
}

void MainWindow::Impl::flushConfigSync() {
    const bool wasActive = m_configSyncTimer && m_configSyncTimer->isActive();
    if (m_configSyncTimer) m_configSyncTimer->stop();
    if (wasActive && m_ctx && m_ctx->config()) {
        m_ctx->config()->sync();
    }
    if (m_recentMenuDirty && m_stateView
        && m_stateView->currentKindForTest() == StateView::Kind::Welcome) {
        rebuildRecentMenu();
    }
}

DocumentActionSnapshot MainWindow::Impl::currentDocumentActionSnapshot(
    bool hasPage, bool inArchive, const QString& path,
    std::optional<bool> knownLossless) const {
    DocumentActionSnapshot snap;
    snap.hasDocument = !path.isEmpty() || hasPage;
    snap.hasPage = hasPage;
    snap.inArchive = inArchive;
    snap.losslessMetadata = hasPage && !inArchive
        && (knownLossless.has_value() ? *knownLossless
                                      : janus::core::isLosslessMetadataFormat(path));
    snap.revealInFlight = m_revealInExplorerInFlight;
    snap.lockScreenInFlight = m_lockScreenInFlight;
    return snap;
}

void MainWindow::Impl::applyDocumentActionState(const DocumentActionSnapshot& snap) {
    documentActionBinder().apply(snap);
}


void MainWindow::onDocumentEvent(QString topic, QVariantMap payload) {
    using namespace janus::core;
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    const bool isClosed = topic == QString::fromUtf8(topics::kDocumentClosed);
    // Seed close accounting is event bookkeeping, including superseded events.
    const bool seedClosed = isClosed && d->m_seedClosesInFlight > 0;
    if (seedClosed) --d->m_seedClosesInFlight;
    const quint64 revision = payload.value(QStringLiteral("revision")).toULongLong();
    if (!doc || revision == 0 || revision != doc->stateRevision()) return;
    if (d->m_pixelResidency) d->m_pixelResidency->cancel();
    const auto residency = qScopeGuard([self = QPointer<MainWindow>(this)] {
        if (self) self->d->updatePixelResidency();
    });
    if (topic == QString::fromUtf8(topics::kDocumentOpened)) {
        // B11-03:托盘剪贴板卡的后续动作只认它自己那张图;先开了别的图(或没开成)就作废。
        if (!d->m_clipboardFollowUp.isEmpty()) {
            const QString opened = QDir::cleanPath(payload.value(QStringLiteral("path")).toString());
            const QString wanted = QDir::cleanPath(std::exchange(d->m_clipboardFollowUpPath, QString()));
            const QString followUp = std::exchange(d->m_clipboardFollowUp, QString());
            if (opened.compare(wanted, Qt::CaseInsensitive) == 0) {
                QTimer::singleShot(0, this, [this, followUp] {
                    if (followUp == QLatin1String("saveAs")) {
                        onSafeSaveAs();
                    } else if (QAction* annotate = d->m_commandActions.value(
                                   QStringLiteral("com.janus.annotation.workbench"))) {
                        annotate->trigger();
                    }
                });
            }
        }
        if (d->m_editorSession->version().document == revision
            && d->m_editorSession->state() == EditorSession::State::Ready) return;
        if (d->m_loadingDelayTimer) d->m_loadingDelayTimer->stop();   // R1/T3.1:到帧停表
        const QString path = payload.value(QStringLiteral("path")).toString();
        const janus::base::PerfContext perfContext{
            payload.value(QStringLiteral("perfOperationId")).toULongLong(),
            payload.value(QStringLiteral("perfParentId")).toULongLong()};
        janus::base::PerfScope presentScope("ui.document.present", perfContext);
        if (d->m_view) d->m_view->setPerfContextForDiagnostics(perfContext);
        // F18 片3c:世代失效点——换图后旧 APNG 解码结果不得安装。
        d->invalidateApngCandidate();
        // P13d:换图前记录旧图视图状态。缓存命中路径没有 kDocumentLoading,须在
        // 此兜底;未缓存路径由 loading 记录,此处视图已清、捕获无效自动跳过。
        const QString previouslyShown = d->m_editorSession->path();
        if (d->m_view) d->m_view->rememberViewState(previouslyShown);
        // F18 片1:动画探测抽出为可测函数(后缀过滤+格式分派细节见
        // AnimationProbe.cpp;qgif 去 imageCount 全文件扫描)。
        const AnimProbe probe = probeAnimation(path);
        const bool animated = probe == AnimProbe::QMovieBacked;
        bool restoredFromStash = false;
        int deferredTabPage = -1;
        {
            // Playback destruction and view replacement emit synchronous Qt
            // callbacks. Do not expose an editable half-installed source there.
            const QScopedValueRollback presenting(d->m_editorSourceChanging, true);
            if (d->m_pixelResidency) d->m_pixelResidency->cancel();
            if (d->m_view && previouslyShown != path) {
                if (d->m_proChannelCombo) { QSignalBlocker b(d->m_proChannelCombo); d->m_proChannelCombo->setCurrentIndex(0); }
                if (d->m_proExposureSlider) { QSignalBlocker b(d->m_proExposureSlider); d->m_proExposureSlider->setValue(0); }
                if (d->m_proExposureLabel) d->m_proExposureLabel->setText(QStringLiteral("0.0 EV"));
                d->m_view->setFloatPreviewOptions({}, false);
            }
            const auto presentDecoded = [this, doc] {
                const auto alphaHint = doc->currentHasNonOpaqueAlpha();
                if (auto* tiled = doc->currentIsDownscaled() ? dynamic_cast<IPyramidDocumentSession*>(doc) : nullptr) {
                    if (const auto pyramid = tiled->currentPyramid()) {
                        d->m_view->setPyramidImage(doc->currentImage(), pyramid, alphaHint);
                        return;
                    }
                }
                d->m_view->setImage(doc->currentImage(), !doc->currentIsDownscaled(), alphaHint);
            };

            const bool restoringActiveTab =
                d->m_tabModel && d->m_pendingTabRestoreId != 0
                && d->m_tabModel->activeId() == d->m_pendingTabRestoreId;
            if (restoringActiveTab && d->m_pendingTabTargetPage > 0
                && doc->pageCount() > d->m_pendingTabTargetPage
                && doc->currentPage() != d->m_pendingTabTargetPage) {
                deferredTabPage = std::exchange(d->m_pendingTabTargetPage, -1);
            } else if (restoringActiveTab && d->m_pendingTabTargetPage >= 0) {
                d->m_pendingTabTargetPage = -1;
            }

            if (restoringActiveTab && deferredTabPage < 0) {
                auto& tab = d->m_tabModel->activeTab();
                if (tab.stashedEditor) {
                    const bool samePage = tab.stashedEditor->page() == doc->currentPage();
                    const bool sameFile = ViewerTabModel::normalizedPathKey(tab.stashedEditor->path())
                        == ViewerTabModel::normalizedPathKey(path);
                    const QFileInfo fi(path);
                    const bool diskUnchanged = tab.stashedEditor->isModified()
                        || (fi.exists() && fi.size() == tab.stashedFileSize
                            && fi.lastModified() == tab.stashedFileMtime);
                    if (samePage && sameFile && diskUnchanged
                        && tab.stashedEditor->adoptDocumentRevision(revision)) {
                        const auto snap = tab.stashedEditor->recoverableSnapshot(revision);
                        QImage restoredPixels = snap.image;
                        if (restoredPixels.isNull() && snap.backing) {
                            const auto mat = snap.materialize();
                            if (mat.succeeded()) restoredPixels = mat.image;
                        }
                        if (!restoredPixels.isNull()) {
                            d->m_editorSession->swapState(*tab.stashedEditor);
                            tab.stashedEditor.reset();
                            d->m_view->setImage(restoredPixels, snap.fullResolution);
                            if (tab.stashedHistory) {
                                if (d->m_editHistory) d->m_editHistory->restoreTabSnapshot(std::move(*tab.stashedHistory));
                                tab.stashedHistory.reset();
                            }
                            restoredFromStash = true;
                        }
                    }
                    if (!restoredFromStash) {
                        tab.stashedEditor.reset();
                        tab.stashedHistory.reset();
                    }
                }
            }

            if (!restoredFromStash) {
                if (animated) {
                    auto* movie = new QMovie(path);
                    if (movie->isValid())
                        d->m_view->setMovie(movie, doc->currentHasNonOpaqueAlpha());
                    else {
                        delete movie;
                        presentDecoded();
                    }
                } else {
                    presentDecoded();
                }
                d->m_editorSession->opened(path, doc->currentPage(), doc->currentImage(),
                                        !doc->currentIsDownscaled(), revision);
                // Animation frames are tracked, but playback has no pixel history.
                if (animated && d->m_view->animPlayback())
                    d->m_editorSession->startAnimation(d->m_view->currentSourceImage(),
                                                    d->m_editorSession->version(), revision);
                // B7-T4:找上次的编辑记录。压缩包里的页是临时文件、动图没有像素编辑,只在本次会话里记。
                if (d->m_editHistory && deferredTabPage < 0) {
                    const bool persistable = !animated
                        && !(d->m_ctx->navigator() && d->m_ctx->navigator()->isArchiveContext());
                    if (d->m_editRestoreCancel) d->m_editRestoreCancel->store(true);
                    if (const auto record = d->m_editHistory->documentOpened(path, doc->currentPage(),
                                                                           d->currentEditorStateId(), persistable))
                        d->restoreEditRecord(*record);
                    else if (d->m_editHistory->staleRecord())
                        d->notify(qtTrId("这张图在外部被修改过，上次的编辑记录没有套用"));
                }
            }
        }
        d->refreshUndoActions();
        // F18 片3c:APNG 候选——静态首帧已显示(qpng 解默认图,无视觉
        // 空窗),全帧组帧投递 worker;完成按世代+文件快照复核后安装。
        // 安装前该图与普通静态图同语义(可编辑;编辑冻结会失效本候选)。
        if (probe == AnimProbe::ApngBacked && !restoredFromStash && deferredTabPage < 0)
            d->startApngDecode(path);
        if (d->m_stateView) d->m_stateView->clear();   // 露出画布
        // 会话恢复：仅当这是启动时记录的"最后文档"时施加一次。setOrientation 必须
        // 在 setZoom 之前——非 Fit 模式下 applyOrientation 会用当前缩放重排，先定朝向
        // 再定缩放才能得到正确结果。
        if (d->m_view && !d->m_pendingRestorePath.isEmpty() && path == d->m_pendingRestorePath) {
            d->m_view->setOrientation(d->m_pendingRotation, d->m_pendingFlipH, d->m_pendingFlipV);
            d->m_view->setZoom(d->m_pendingZoom);
            d->m_pendingRestorePath.clear();
        }
        // P13d:回看时还原该图记录的视图状态(优先于锁定沿用;无记录则维持
        // setImage 的锁定/默认结果)。启动首图记忆为空,不与会话恢复冲突。
        if (d->m_view) d->m_view->restoreViewState(path);
        if (d->m_tabModel && d->m_pendingTabRestoreId != 0
            && d->m_tabModel->activeId() == d->m_pendingTabRestoreId
            && deferredTabPage < 0) {
            d->m_pendingTabRestoreId = 0;
            const auto& tab = d->m_tabModel->activeTab();
            if (d->m_view && tab.hasViewState) {
                d->m_view->setOrientation(tab.rotation, tab.flipH, tab.flipV);
                if (tab.zoom > 0.0) d->m_view->setZoom(tab.zoom);
                const QRectF sr = d->m_view->sceneRect();
                if (sr.width() > 0.0 && sr.height() > 0.0) {
                    d->m_view->setCenter(QPointF(
                        sr.left() + tab.normalizedCenter.x() * sr.width(),
                        sr.top() + tab.normalizedCenter.y() * sr.height()));
                }
                if (tab.floatPreview.channel != PreviewChannel::Rgb
                    || std::abs(tab.floatPreview.exposureEv) > 1e-6) {
                    if (d->m_proChannelCombo) {
                        QSignalBlocker b(d->m_proChannelCombo);
                        const int cidx = d->m_proChannelCombo->findData(int(tab.floatPreview.channel));
                        if (cidx >= 0) d->m_proChannelCombo->setCurrentIndex(cidx);
                    }
                    if (d->m_proExposureSlider) {
                        QSignalBlocker b(d->m_proExposureSlider);
                        d->m_proExposureSlider->setValue(qRound(tab.floatPreview.exposureEv * 10.0));
                    }
                    if (d->m_proExposureLabel)
                        d->m_proExposureLabel->setText(
                            QStringLiteral("%1 EV").arg(tab.floatPreview.exposureEv, 0, 'f', 1));
                    d->m_view->setFloatPreviewOptions(tab.floatPreview, true);
                }
            }
        }
        // F35(§6-6):换图取消在途手势(清态不派发;派发侧快照比对是第二道)。
        if (d->m_view && previouslyShown != path) d->m_view->cancelGesture();
        d->updatePageUi();
        d->refreshProFormatBar();
        // T9.2 复核修正(中2):scanCompleted 时文档尚无有效帧而未排水的
        // pending 多图动作,在首图 opened 落定后排(画布已是新图)。
        d->drainPendingScanActions();
        // 原子持久化：path 与 zoom/rotation/flip 一起写入内存配置，落盘交防抖定时器或关窗刷盘。
        if (d->m_ctx && d->m_ctx->config()) {
            d->saveCurrentViewState();
            d->scheduleConfigSync();
        }
        // F21:archive 模式当前 path 是临时抽取文件。以 navigator 是否 archive 上下文
        // 判定(下用于最近文件/破坏性动作护栏/标题)。
        const bool inArchive =
            d->m_ctx && d->m_ctx->navigator() && d->m_ctx->navigator()->isArchiveContext();
        if (d->m_recent) {
            // 最近文件记**压缩包路径**(m_lastOpenPath)而非临时页——否则记的临时
            // 路径下次会话即失效(片3复审高)。菜单与欢迎屏药丸按需惰性刷新，不在翻页热路径拆建控件。
            d->m_recent->add(inArchive ? d->m_lastOpenPath : path, /*syncNow=*/false);
            d->m_recentMenuDirty = true;
            d->scheduleConfigSync();
        }
        d->m_zoom = d->m_view->zoom();
        const auto resolvedMeta = d->resolveDocumentMeta(path);
        d->m_currentMeta = resolvedMeta.meta;   // 打开时解析/命中缓存，状态栏/属性对话框复用
        // F21:archive 模式下当前图是**临时抽取副本**——删除/改名/移动/覆盖式保存
        // 作用于副本语义错误(设计 §6.4),禁用;复制到文件夹(导出包外)/另存为
        // (新文件)/复制文件/设壁纸仍允许。inArchive 已于上文最近文件处求得。
        d->applyDocumentActionState(
            d->currentDocumentActionSnapshot(true, inArchive, path, resolvedMeta.losslessMetadata));
        d->updateStatus();
        d->updateHud();
        d->syncThumbnails();
        // F21:archive 临时目录不可变,监控无意义,且其被清理时误触 refresh——跳过。
        if (!inArchive) d->watchCurrentDir();   // 任何方式打开文档都重新对齐目录监控
        if (inArchive) {
            // 标题「包名 — 原条目名」;去逻辑索引前缀 NNNNN_(§3.3:不暴露安全落盘
            // 前缀,片3复审中2)。
            QString entryName = QFileInfo(path).fileName();
            static const QRegularExpression kIdxPrefix(QStringLiteral("^\\d{5}_"));
            entryName.remove(kIdxPrefix);
            setWindowTitle(QStringLiteral("%1[*] — %2 — JanusPic")
                               .arg(d->m_ctx->navigator()->archiveDisplayName(), entryName));
        } else {
            setWindowTitle(QStringLiteral("%1[*] — JanusPic").arg(QFileInfo(path).fileName()));
        }
        if (deferredTabPage >= 0 && doc->isOpen()) {
            d->syncTabBarUi();
            doc->setCurrentPage(deferredTabPage);
        } else {
            d->captureActiveTabState(/*stashEditor=*/false);
            d->syncTabBarUi();
        }
        // 预读相邻帧，使后续 ←/→ 翻页瞬间显示。T9.2:扫描窗口 entries()
        // 只含 seed,预读无意义——跳过,scanCompleted 事件补做(一审高2
        // 「首轮错过」)。
        if (auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr;
            nav && !nav->isScanning())
            d->prefetchNeighbors();
    } else if (topic == QString::fromUtf8(topics::kDocumentLoading)) {
        if (d->m_thumbModel) d->m_thumbModel->deferDispatch(100);
        const QString path = payload.value(QStringLiteral("path")).toString();
        // F18 片3c:世代失效点——新加载意图使在途 APNG 候选作废并取消。
        d->invalidateApngCandidate();
        d->m_editorSession->loading(revision, payload.contains(QStringLiteral("page")));
        // T8.2:翻页 loading(payload 带 page)走轻量分支——同文件换页,
        // 旧页画面保留(不走 150ms 清屏/加载指示/视图状态记录),仅关闭
        // 危险动作与撤销基态(防跨页污染);opened/error 收口(设计 §2.4)。
        if (payload.contains(QStringLiteral("page"))) {
            d->applyDocumentActionState(DocumentActionSnapshot{});
            d->refreshUndoActions();
            statusBar()->showMessage(qtTrId("正在加载第 %1 页…")
                .arg(payload.value(QStringLiteral("page")).toInt() + 1));
            if (d->m_ctx && d->m_ctx->document()) {   // 胶囊先写目标页(弱色)
                if (auto* pill = d->ensurePagePill()) {
                    pill->setPage(payload.value(QStringLiteral("page")).toInt() + 1,
                                  d->m_ctx->document()->pageCount(), true);
                }
            }
            return;
        }
        // 切换/加载新文档时立即作废旧元数据并禁用属性入口，避免在加载完成前
        // 用新文件名展示上一张图的 EXIF（仅 kDocumentOpened 解析成功后再启用）。
        d->m_currentMeta = janus::core::ImageMetadata{};
        d->applyDocumentActionState(DocumentActionSnapshot{});
        if (d->m_hudLabel)      d->m_hudLabel->hide();
        if (d->m_pickerAct && d->m_pickerAct->isChecked()) {
            QSignalBlocker b(d->m_pickerAct);
            d->m_pickerAct->setChecked(false);
            d->m_view->setColorPickerMode(false);
        }
        if (d->m_view) d->m_view->rememberViewState(d->m_editorSession->path());
        // 片U1(Codex 复核高危项):loading 期 DocumentSession::isOpen() 已为真
        // (currentPath 已设)但新帧未到,旧图撤销历史必须立即作废——否则此刻
        // Ctrl+Z 会把上一文档历史帧回写到正在加载的新图视图(跨文档污染)。
        // 新基态待 kDocumentOpened 解码成功后重建。
        d->refreshUndoActions();
        statusBar()->showMessage(qtTrId("正在解码 %1…").arg(QFileInfo(path).fileName()));
        // R1/T3.1:视觉动作(清屏/加载指示/读出清理)延迟 150ms——短解码期间
        // 旧帧保留,消除连按翻页的白屏闪烁;画布本无帧(首开/错误后重试)则
        // 立即显示,不空等。正确性动作(上方禁用/撤销作废/状态记录)仍即时。
        d->m_pendingLoadingPath = path;
        if (d->m_view && !d->m_view->imageSize().isEmpty())
            d->m_loadingDelayTimer->start();
        else
            applyDeferredLoadingVisuals();
    } else if (topic == QString::fromUtf8(topics::kDocumentClosed)) {
        // F18 片3c:世代失效点——关档后旧 APNG 解码不得复活画布。
        d->invalidateApngCandidate();
        if (d->m_loadingDelayTimer) d->m_loadingDelayTimer->stop();   // R1/T3.1:关文档停表
        if (d->m_view) d->m_view->rememberViewState(d->m_editorSession->path());
        d->m_editorSession->closed(revision);
        if (d->m_editRestoreCancel) d->m_editRestoreCancel->store(true);
        if (d->m_editHistory) d->m_editHistory->documentClosed();
        d->updatePageUi();
        d->m_view->clearImage();
        d->clearThumbnails();
        d->m_currentMeta = janus::core::ImageMetadata{};
        // 片U1:关文档作废撤销历史(动作置灰,释放最多 512MB 快照驻留)。
        d->refreshUndoActions();
        d->applyDocumentActionState(DocumentActionSnapshot{});
        if (d->m_hudLabel)      d->m_hudLabel->hide();
        if (d->m_pickerAct && d->m_pickerAct->isChecked()) {
            QSignalBlocker b(d->m_pickerAct);
            d->m_pickerAct->setChecked(false);
            d->m_view->setColorPickerMode(false);
        }
        if (d->m_statusBar) { d->m_statusBar->clearReadout(); d->m_statusBar->clearZoom(); }   // 关文档:清读出+缩放%
        setWindowTitle(QStringLiteral("JanusPic[*]"));
        d->setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));
        // 三/四轮确认修正:seed 收口的 closed 按待消费计数识别归属——全局
        // isScanning 会把「普通开图的邻接扫描在飞 + 用户主动关档」误判吞掉
        // 欢迎屏;布尔令牌又盖不住同批多路径的多个 seed closed(目录→文件→
        // 目录)。计数在 seed close() 时递增,每个 closed 消费一次。
        if (d->m_stateView) {
            if (!seedClosed) {
                if (d->m_recentMenuDirty) d->rebuildRecentMenu();
                d->m_stateView->showWelcome();
            } else if (d->m_stateView->currentKindForTest() == StateView::Kind::Welcome) {
                // Earlier opened/loading events may have been superseded before
                // reaching the UI. Do not leave the startup welcome page covering
                // an accepted scan, but preserve any completed empty/error state.
                d->m_stateView->clear();
            }
        }
        if (d->m_tabModel && !d->m_switchingTabs && !seedClosed) {
            auto& tab = d->m_tabModel->activeTab();
            tab.path.clear();
            tab.activeFilePath.clear();
            tab.title.clear();
            tab.isArchive = false;
            tab.archivePath.clear();
            tab.archiveEntryDisplayPath.clear();
            tab.archiveNaturalId = -1;
            tab.archiveLease.reset();
            tab.page = 0;
            tab.dirty = false;
            tab.hasViewState = false;
            tab.stashedEditor.reset();
            tab.stashedHistory.reset();
            d->syncTabBarUi();
        }
    } else if (topic == QString::fromUtf8(topics::kDocumentError)) {
        // F18 片3c:世代失效点(防御:错误态不安装任何在途动画)。
        d->invalidateApngCandidate();
        d->m_editorSession->failed(revision, payload.contains(QStringLiteral("page")));
        if (d->m_loadingDelayTimer) d->m_loadingDelayTimer->stop();   // R1/T3.1:失败停表
        const QString message = payload.value(QStringLiteral("message")).toString();
        const QString errPath = payload.value(QStringLiteral("path")).toString();
        // T8.2:页级失败(payload 带 page)——会话已停留旧页,UI 同步轻量
        // 处理:仅状态栏提示,不清画布/缩略图/不置错误态,恢复危险动作与
        // 撤销基态(旧页仍是有效文档,设计 §2.4 二审高1)。
        if (payload.contains(QStringLiteral("page"))) {
            statusBar()->showMessage(
                qtTrId("第 %1 页解码失败: %2")
                    .arg(payload.value(QStringLiteral("page")).toInt() + 1)
                    .arg(message),
                5000);
            // F21:页级失败恢复动作时仍须尊重 archive 护栏(片3复审高4:否则坏页
            // 解除删除/改名/移动/覆盖保存,作用于临时副本)。
            const bool pageInArchive =
                d->m_ctx && d->m_ctx->navigator() && d->m_ctx->navigator()->isArchiveContext();
            const QString curP = (d->m_ctx && d->m_ctx->document()) ? d->m_ctx->document()->currentPath() : QString();
            d->applyDocumentActionState(d->currentDocumentActionSnapshot(true, pageInArchive, curP));
            // 撤销基态重建为**画布真值**(复核修正中2):applyImage 只改
            // 视图不回写会话,doc->currentImage() 是未编辑原帧——画布若
            // 带旧页编辑,用它作基态会让后续撤销回错帧;
            // currentSourceImage 才是用户此刻所见。
            d->refreshUndoActions();
            d->updatePageUi();
            return;
        }
        // 「重试」复用失败文件。片4 确认轮(中):archive 模式下 errPath 是
        // 临时抽取页——写入会把 m_lastOpenPath 从包路径污染成临时路径,
        // 击穿同档快路(openPathInArchive 对档失败→全量重抽);归档态保持
        // 包路径不动(重试语义=重开压缩包,亦更合理)。
        {
            auto* navErr = d->m_ctx ? d->m_ctx->navigator() : nullptr;
            if (!errPath.isEmpty() && !(navErr && navErr->isArchiveContext()))
                d->m_lastOpenPath = errPath;
        }
        d->m_view->clearImage();   // 失败：清旧图，别让上一张残留在错误覆盖层之下
        if (d->m_proFormatBar) d->m_proFormatBar->hide();
        if (d->m_statusBar) {
            d->m_statusBar->clearReadout();
            d->m_statusBar->clearZoom();
            d->m_statusBar->clearColorInfo();
        }   // 失败:清残留读出+缩放%+色彩段
        d->clearThumbnails();
        // 片U1(Codex 复核高危项):解码失败后 currentPath 仍保留、isOpen 为真,
        // 旧图历史必须作废,否则可长期回写到错误态界面。
        d->refreshUndoActions();
        d->m_currentMeta = janus::core::ImageMetadata{};
        d->applyDocumentActionState(DocumentActionSnapshot{});
        if (d->m_hudLabel)      d->m_hudLabel->hide();
        // B3-11:扩展名不在任何图片源的支持列表里 → 「格式不受支持」页;否则是解码失败页
        //(带路径与原因 / 格式 / 大小)。状态栏常驻说明,不再 5 秒后消失。
        const QString ext = QFileInfo(errPath).suffix();
        const QStringList supported = d->m_ctx && d->m_ctx->imageSources()
            ? d->m_ctx->imageSources()->supportedExtensions() : QStringList{};
        const bool unsupported = !ext.isEmpty() && !supported.isEmpty()
            && !supported.contains(ext, Qt::CaseInsensitive)
            && !supported.contains(QLatin1Char('.') + ext, Qt::CaseInsensitive);
        if (d->m_stateView) {
            if (unsupported) d->m_stateView->showUnsupported(errPath);
            else d->m_stateView->showError(QFileInfo(errPath).fileName(), message, errPath);
        }
        d->setStatusInfo(QStringLiteral("%1 — %2").arg(
            QFileInfo(errPath).fileName(),
            unsupported ? qtTrId("格式不受支持") : qtTrId("无法解码")));
        d->m_pendingTabRestoreId = 0;
        d->m_pendingTabTargetPage = -1;
        if (d->m_tabModel) {
            if (!errPath.isEmpty()) {
                auto& tab = d->m_tabModel->activeTab();
                if (!tab.isArchive) {
                    tab.path = errPath;
                    tab.activeFilePath = errPath;
                    tab.title = QFileInfo(errPath).fileName();
                }
            }
            d->syncTabBarUi();
        }
    }
}


// T9.2:邻居预读(P25)——opened(非扫描窗口)与 scanCompleted 两挂点。
void MainWindow::Impl::prefetchNeighbors() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!nav || !doc || !doc->isOpen()) return;
    const QString path = doc->currentPath();
    const QStringList all = nav->entries();
    const int n = all.size();
    if (n <= 1) return;
    const int idx = nav->index();
    // P25 预加载相邻:前后各 N 张(0=关)。
    const int reach = m_ctx->config()
        ? qBound(0, m_ctx->config()->get(
              QStringLiteral("ui/perf/prefetchNeighbors"), 1).toInt(), 8)
        : 1;
    QStringList around;
    for (int offset = 1; offset <= reach; ++offset) {
        around << all.at((idx - offset + n * offset) % n)
               << all.at((idx + offset) % n);
    }
    around.removeAll(path);
    around.removeDuplicates();
    if (reach > 0) doc->prefetch(around);
}


// T9.2:目录扫描完成——①全量刷新(缩略图/状态栏);②执行扫描窗口
// 排队的多图动作;③补做邻居预读(opened 时跳过的首轮);④目录 seed
// 完成后开首图/空目录态(设计门二审高1:「打开文件夹/拖放目录」的
// openCurrent 在异步下无 currentPath,首图打开移到此处)。
// F21 浏览器片4(设计 §4.4):工作台请求以 archive 上下文打开并定位。抽取中
// 挂 pending 由 scanCompleted 消费。片4 复核中2:**同档判定必须先于
// openPath**——openPath(包路径) 对已开的同一压缩包也会重建会话全量重抽
// (关档+清缩略图+数秒空窗);同档已加载时直接原子定位,零重抽。定位失败
// (id/displayPath 失配=档案可能已变)才回落重开路径。
void MainWindow::openPathInArchive(const QString& archivePath, int naturalId,
                                   const QString& displayPath) {
    if (!d->confirmLeaveEditedImage()) return;
    d->m_pendingArchiveLocateId = -1;
    d->m_pendingArchiveLocateDp.clear();
    auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    if (nav && nav->isArchiveContext() && !nav->isScanning()
        && !d->m_lastOpenPath.isEmpty()
        && QString::compare(QFileInfo(d->m_lastOpenPath).absoluteFilePath(),
                            QFileInfo(archivePath).absoluteFilePath(),
                            Qt::CaseInsensitive) == 0) {
        if (nav->setCurrentArchiveEntry(naturalId, displayPath)) {
            d->openCurrent(true);
            return;
        }
    }
    d->openPath(archivePath, false, true);
    if (!nav || !nav->isArchiveContext()) return;   // seed 未受理(非档/失败)
    if (nav->isScanning()) {
        d->m_pendingArchiveLocateId = naturalId;
        d->m_pendingArchiveLocateDp = displayPath;
    }
}


void MainWindow::onDirectoryScanCompleted(QVariantMap payload) {
    auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!nav) return;
    // 复核修正(实现门中1):事件绑定校验——新扫描在飞=本事件必属被作废
    // 的旧扫描(payload 代际消费侧拿不到 nav 现值,以 isScanning 判);
    // 已完成但 dirPath 与现定位目录不符=晚到的旧目录事件,同丢。
    if (nav->isScanning()) return;
    const QString evDir = payload.value(QStringLiteral("dirPath")).toString();
    if (!nav->currentPath().isEmpty() && !evDir.isEmpty() &&
        QString::compare(QFileInfo(nav->currentPath()).absolutePath(), evDir,
                         Qt::CaseInsensitive) != 0)
        return;

    const bool seedWasDirectory =
        payload.value(QStringLiteral("seedWasDirectory")).toBool();
    // F21:压缩包抽取完成——开首图或报错(加密/损坏/无图/磁盘满)。archiveStatus
    // 整数值镜像 janus::core::ArchiveOpenStatus(core/src/ArchiveExtractor.h;v1 就近
    // 硬映射,枚举顺序稳定)。
    if (nav->isArchiveContext()) {
        const int st = payload.value(QStringLiteral("archiveStatus")).toInt();
        const QString name = payload.value(QStringLiteral("archiveDisplayName")).toString();
        if (nav->count() > 0 && st == 0 /*Ok*/) {
            // F21 浏览器片4:工作台定位意图消费(id+displayPath 双凭原子定位;
            // 失败=回退首图,不报错——设计 §3.2)。
            if (d->m_pendingArchiveLocateId >= 0) {
                nav->setCurrentArchiveEntry(d->m_pendingArchiveLocateId,
                                            d->m_pendingArchiveLocateDp);
                d->m_pendingArchiveLocateId = -1;
                d->m_pendingArchiveLocateDp.clear();
            }
            d->openCurrent();   // 开定位页/首图(异步,opened 事件收口)
        } else {
            d->m_pendingArchiveLocateId = -1;    // 错误终态:意图不跨档残留
            d->m_pendingArchiveLocateDp.clear();
            // 四轮确认修正(备忘):完成侧防御 close 同计收口——标准 seed 链
            // 已提前关档时此处 no-op;TOCTOU 等旁路留档到此才关时,晚到
            // closed 不得盖掉即将设置的错误终态。五轮:登记先于 close()。
            if (doc && doc->isOpen()) { ++d->m_seedClosesInFlight; doc->close(); }
            d->clearThumbnails();
            QString why;
            StateView::ArchiveProblem problem = StateView::ArchiveProblem::CantOpen;
            switch (st) {
                case 3:  why = qtTrId("压缩包已加密,暂不支持"); problem = StateView::ArchiveProblem::Encrypted; break;
                case 2:                                                    // NotAnArchive:扩展名像、内容读不出
                case 4:  why = qtTrId("压缩包已损坏或不完整"); problem = StateView::ArchiveProblem::Corrupt; break;
                case 5:                                                    // Empty
                case 6:  why = qtTrId("压缩包内没有可显示的图片"); problem = StateView::ArchiveProblem::NoImages; break;
                case 7:  why = qtTrId("压缩包超出可读取的上限"); problem = StateView::ArchiveProblem::TooLarge; break;
                case 8:  why = qtTrId("磁盘空间不足,无法解压"); problem = StateView::ArchiveProblem::DiskFull; break;
                default: why = qtTrId("无法打开压缩包"); break;
            }
            // 片3复审/工作流高:用**常驻错误页**(showError)而非误导的「空文件夹」页
            //(带格式chips+打开文件夹按钮),否则 5s 状态栏消失后用户看不到真因。
            d->setStatusInfo(QStringLiteral("%1 — %2").arg(name, why));
            if (d->m_stateView) {
                const QString archive = payload.value(QStringLiteral("archivePath")).toString();
                const StateView::ArchiveDetail detail{
                    payload.value(QStringLiteral("archiveBrokenAt")).toInt(),
                    payload.value(QStringLiteral("archiveOtherFiles")).toInt(),
                    payload.value(QStringLiteral("archiveFolders")).toInt()};
                d->m_stateView->showArchiveError(archive.isEmpty() ? name : archive, problem, detail);
            }
            return;
        }
    } else if (seedWasDirectory) {
        if (!nav->currentPath().isEmpty()) {
            d->openCurrent();   // 目录 seed:扫描完成后打开首图(替换旧文档)
        } else {
            // 空目录:关旧文档避免残留,切整页空态(原同步分支语义——
            // 不论此前是否开着文档,「打开/拖入空文件夹」都收敛到空态)。
            // 四轮确认修正(备忘):防御 close 同计收口(同压缩包错误分支);
            // 五轮:登记先于 close()。
            if (doc && doc->isOpen()) { ++d->m_seedClosesInFlight; doc->close(); }
            d->clearThumbnails();
            const QString dirPath =
                payload.value(QStringLiteral("dirPath")).toString();
            // 复核修正(低3):枚举为空 ≠ 目录为空——目录在校验后被删除/
            // 卸载时误报「空文件夹」会误导(F21 压缩包同教训:错因须可见)。
            // 缺键(旧事件)按可达处理,行为不回退。
            if (!payload.value(QStringLiteral("dirAccessible"), true).toBool()) {
                statusBar()->showMessage(
                    qtTrId("文件夹不可访问或已被移除: %1").arg(dirPath),
                    8000);
                if (d->m_stateView) d->m_stateView->showError(
                    QFileInfo(dirPath).fileName(),
                    qtTrId("文件夹不可访问或已被移除"));
            } else if (d->m_stateView) {
                d->m_stateView->showEmptyFolder(dirPath);
                d->setStatusInfo(qtTrId("%1 — 0 张图片").arg(QFileInfo(dirPath).fileName()));
            }
        }
    } else if (nav->count() == 0) {
        // 文件 seed 但目录扫描后无可显示项(seed 已失效/被过滤):
        // 缩略图清理(openPath 原「setCurrent 失败清缩略图」的异步等价)。
        d->clearThumbnails();
    }

    // 错误态守卫:doc 打不开(error 分支已 clearThumbnails 置错误态)时
    // 不回填缩略图——否则「开坏图」的清屏被完成事件拆台(旧行为锁定)。
    // 复核修正(实现门中2):pending 排水同受此守卫——目录 seed 完成时
    // openCurrent 仅受理(currentImage 空),此刻排水 pending 打印会拿旧
    // 画布;留待 opened 处理器末尾排水(画布已是新首图)。
    if (doc && doc->isOpen() && !doc->currentImage().isNull()) {
        d->syncThumbnails();
        d->prefetchNeighbors();   // 补做 opened 时跳过的首轮预读
        d->drainPendingScanActions();
    }
    d->updateStatus();
    d->updateFindCount();   // 扫描期间输入的查找词:列表到齐后计数才准
}


// T9.2 复核修正(中2):pending 多图动作排水点——scanCompleted(文档
// 有效态)与 opened(目录 seed 开首图落定后)两处,谁后到谁排。
void MainWindow::Impl::drainPendingScanActions() {
    if (m_pendingScanActions.isEmpty()) return;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (nav && nav->isScanning()) return;   // 新扫描又开始:等下一轮完成
    const auto pending = std::exchange(m_pendingScanActions, {});
    for (const auto& act : pending) act();
}


// 片F3:拖放与粘贴共用的落地入口——目录建浏览上下文开首图,文件直开。
// 三轮确认修正(中):目录不再自铺 setCurrent——统一走 openPath 的目录
// 分支,收口语义(关旧文档防晚到 closed 盖终态、清缩略图、受理契约)单点
// 维护,拖放/粘贴不再是漏网入口。
void MainWindow::Impl::openIncomingTarget(const QString& localPath) {
    if (localPath.isEmpty()) return;
    openPath(localPath);
}

}  // namespace janus::ui
