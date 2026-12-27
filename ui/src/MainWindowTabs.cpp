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


void MainWindow::Impl::buildTabBar() {
    for (int n = 1; n <= 9; ++n) {
        auto* sc = new QShortcut(QKeySequence(Qt::ALT | static_cast<Qt::Key>(Qt::Key_0 + n)), q);
        connect(sc, &QShortcut::activated, q, [this, n] { switchToTabNumber(n); });
    }
    syncTabBarUi();
}


void MainWindow::Impl::ensureTabBar() {
    if (m_tabToolbar) return;
    m_tabToolbar = new QToolBar(qtTrId("标签页"), q);
    m_tabToolbar->setObjectName(QStringLiteral("viewerTabToolbar"));
    m_tabToolbar->setMovable(false);
    m_tabToolbar->setFloatable(false);
    m_tabToolbar->setContextMenuPolicy(Qt::PreventContextMenu);
    m_tabBar = new ViewerTabBar(m_tabToolbar);
    m_tabToolbar->addWidget(m_tabBar);
    q->addToolBarBreak(Qt::TopToolBarArea);
    q->addToolBar(Qt::TopToolBarArea, m_tabToolbar);
    m_tabToolbar->ensurePolished();
    QEvent styleChange(QEvent::StyleChange);
    QCoreApplication::sendEvent(m_tabToolbar, &styleChange);
    m_tabToolbar->hide();

    connect(m_tabBar, &ViewerTabBar::tabSelected, q, [this](int arg) { activateTab(arg); });
    connect(m_tabBar, &ViewerTabBar::tabCloseRequested, q, [this](int index) {
        closeTabAt(index);
    });
    connect(m_tabBar, &ViewerTabBar::tabMoved, q, [this](int from, int to) {
        if (m_tabModel && m_tabModel->moveTab(from, to)) syncTabBarUi();
    });
    connect(m_tabBar, &ViewerTabBar::newTabRequested, q, &MainWindow::onNewTab);
    connect(m_tabBar, &ViewerTabBar::closeOtherTabsRequested, q, [this](int arg) { closeOtherTabs(arg); });
    connect(m_tabBar, &ViewerTabBar::closeTabsToRightRequested, q, [this](int arg) { closeTabsToRight(arg); });
    connect(m_tabBar, &ViewerTabBar::copyTabPathRequested, q, [this](int index) {
        const auto* tab = m_tabModel ? m_tabModel->tabAt(index) : nullptr;
        if (!tab) return;
        const QString p = tab->isArchive ? tab->archivePath : tab->path;
        if (p.isEmpty()) return;
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(p));
        notify(qtTrId("已复制路径"));
    });

    m_tabBar->retintIcons(q->palette().color(QPalette::WindowText), q->devicePixelRatioF());
}


void MainWindow::Impl::syncTabBarUi() {
    if (!m_tabModel) return;
    const int count = m_tabModel->count();
    const int active = m_tabModel->activeIndex();
    if (count > 1) ensureTabBar();
    if (m_tabBar) {
        QStringList titles;
        QStringList tooltips;
        QStringList paths;
        titles.reserve(count);
        tooltips.reserve(count);
        paths.reserve(count);
        for (int i = 0; i < count; ++i) {
            const auto* tab = m_tabModel->tabAt(i);
            titles << ViewerTabModel::displayTitleFor(*tab);
            tooltips << ViewerTabModel::tooltipFor(*tab);
            paths << (tab->isArchive ? tab->archivePath : tab->path);
        }
        m_tabBar->syncTabs(titles, tooltips, paths, active);
    }
    if (m_tabToolbar) m_tabToolbar->setVisible(count > 1 && !q->isFullScreen());

    const bool docOpen = m_ctx && m_ctx->document() && m_ctx->document()->isOpen();
    if (m_closeTabAct) m_closeTabAct->setEnabled(count > 1 || docOpen);
    if (m_closeOtherTabsAct) m_closeOtherTabsAct->setEnabled(count > 1);
    if (m_nextTabAct) m_nextTabAct->setEnabled(count > 1);
    if (m_prevTabAct) m_prevTabAct->setEnabled(count > 1);
}


void MainWindow::Impl::captureActiveTabState(bool stashEditor) {
    if (!m_tabModel) return;
    auto& tab = m_tabModel->activeTab();
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const bool inArchive = nav && nav->isArchiveContext();
    const bool docOpen = doc && doc->isOpen();

    if (inArchive) {
        tab.isArchive = true;
        if (!m_lastOpenPath.isEmpty()) tab.archivePath = m_lastOpenPath;
        tab.path = tab.archivePath;
        if (docOpen) tab.activeFilePath = doc->currentPath();
        if (auto lease = nav->archiveSessionHandle()) tab.archiveLease = std::move(lease);
        QString entryName = QFileInfo(tab.activeFilePath).fileName();
        static const QRegularExpression kIdxPrefix(QStringLiteral("^(\\d{5})_"));
        const auto match = kIdxPrefix.match(entryName);
        if (match.hasMatch()) {
            tab.archiveNaturalId = match.captured(1).toInt();
            entryName.remove(0, match.capturedLength());
        } else if (nav->index() >= 0) {
            tab.archiveNaturalId = nav->index();
        }
        tab.archiveEntryDisplayPath = entryName;
        const QString pkgName = nav->archiveDisplayName().isEmpty()
            ? QFileInfo(tab.archivePath).fileName() : nav->archiveDisplayName();
        tab.title = entryName.isEmpty()
            ? pkgName : QStringLiteral("%1 — %2").arg(pkgName, entryName);
    } else if (docOpen) {
        tab.isArchive = false;
        tab.archivePath.clear();
        tab.archiveEntryDisplayPath.clear();
        tab.archiveNaturalId = -1;
        tab.archiveLease.reset();
        tab.path = doc->currentPath();
        tab.activeFilePath = tab.path;
        tab.title = QFileInfo(tab.path).fileName();
    } else if (!tab.path.isEmpty() && nav && nav->isScanning()) {
        // Keep in-flight scan target so switching away mid-scan does not blank the tab.
    }

    if (nav) {
        tab.sortMode = nav->sortMode();
        tab.sortDescending = nav->sortDescending();
        tab.nameFilter = nav->nameFilter();
        tab.nameFilterMode = static_cast<int>(nav->nameFilterMode());
    }

    if (docOpen && !doc->currentImage().isNull() && m_view && !m_view->imageSize().isEmpty()) {
        tab.page = doc->currentPage();
        tab.hasViewState = true;
        tab.zoom = m_view->zoom();
        tab.rotation = m_view->rotation();
        tab.flipH = m_view->flippedH();
        tab.flipV = m_view->flippedV();
        tab.floatPreview = m_view->floatPreviewOptions();
        const QRectF sr = m_view->sceneRect();
        if (sr.width() > 0.0 && sr.height() > 0.0) {
            const QPointF c = m_view->center();
            tab.normalizedCenter = QPointF(
                std::clamp((c.x() - sr.left()) / sr.width(), 0.0, 1.0),
                std::clamp((c.y() - sr.top()) / sr.height(), 0.0, 1.0));
        }
    }

    if (!tab.stashedEditor) {
        const bool unpersistedDirty = m_editorSession && m_editorSession->isModified()
            && !(m_editHistory && m_editHistory->persisting());
        tab.dirty = unpersistedDirty;
        if (stashEditor) {
            if (m_pixelResidency) m_pixelResidency->cancel();
            const bool hasLiveHistory = m_editorSession
                && (m_editorSession->isModified()
                    || m_editorSession->canUndo()
                    || m_editorSession->canRedo());
            if (hasLiveHistory) {
                const auto stats = m_editorSession->storageStats();
                auto fresh = std::make_unique<janus::core::EditorSession>(
                    stats.historyBudgetBytes > 0 ? stats.historyBudgetBytes : 512LL * 1024 * 1024);
                if (stats.backingBudgetBytes > 0) fresh->setBackingBudget(stats.backingBudgetBytes);
                m_editorSession->swapState(*fresh);
                tab.stashedEditor = std::move(fresh);
                if (m_editHistory) tab.stashedHistory = m_editHistory->takeTabSnapshot();
                const QFileInfo fi(tab.activeFilePath);
                tab.stashedFileSize = fi.exists() ? fi.size() : -1;
                tab.stashedFileMtime = fi.exists() ? fi.lastModified() : QDateTime();
            } else {
                if (m_editHistory) m_editHistory->flush();
            }
        }
    }
}


void MainWindow::Impl::restoreActiveTabState() {
    if (!m_tabModel) return;
    const QScopedValueRollback switching(m_switchingTabs, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    invalidateApngCandidate();
    m_pendingScanActions.clear();
    m_pendingArchiveLocateId = -1;
    m_pendingArchiveLocateDp.clear();
    if (m_loadingDelayTimer) m_loadingDelayTimer->stop();
    if (m_editRestoreCancel) m_editRestoreCancel->store(true);
    if (m_view) m_view->cancelGesture();

    auto& tab = m_tabModel->activeTab();
    if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) {
        if (!tab.sortMode.isEmpty()) nav->setSortMode(tab.sortMode, tab.sortDescending);
        const auto filterMode = static_cast<janus::core::IDirectoryNavigator::NameFilterMode>(
            std::clamp(tab.nameFilterMode, 0, 2));
        nav->setNameFilter(tab.nameFilter, filterMode);
    }
    if (m_findEdit) {
        QSignalBlocker b(m_findEdit);
        m_findEdit->setText(tab.nameFilter);
    }
    if (m_findModeSeg) {
        QSignalBlocker b(m_findModeSeg);
        m_findModeSeg->setCurrentIndex(std::clamp(tab.nameFilterMode, 0, 2));
    }
    if (m_findBar && tab.nameFilter.isEmpty()) m_findBar->hide();

    if (tab.isBlank()) {
        m_pendingTabRestoreId = 0;
        m_pendingTabTargetPage = -1;
        m_lastOpenPath.clear();
        if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) nav->reset();
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (doc && doc->isOpen()) {
            doc->close();
        } else {
            if (m_view) m_view->clearImage();
            if (m_proFormatBar) m_proFormatBar->hide();
            clearThumbnails();
            m_currentMeta = janus::core::ImageMetadata{};
            if (m_editHistory) m_editHistory->documentClosed();
            refreshUndoActions();
            q->setWindowTitle(QStringLiteral("JanusPic[*]"));
            setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));
            if (m_stateView) {
                if (m_recentMenuDirty) rebuildRecentMenu();
                m_stateView->showWelcome();
            }
        }
        syncTabBarUi();
        return;
    }

    m_pendingTabRestoreId = tab.id;
    m_pendingTabTargetPage = tab.page > 0 ? tab.page : -1;
    if (tab.isArchive && !tab.archivePath.isEmpty()) {
        // Locate by naturalId only (temp filename omits inner archive subfolder path).
        q->openPathInArchive(tab.archivePath, tab.archiveNaturalId, QString());
    } else if (!tab.path.isEmpty()) {
        openPath(tab.path, /*knownDirIntent=*/QFileInfo(tab.path).isDir(), /*leaveConfirmed=*/true);
    }
    syncTabBarUi();
}


void MainWindow::Impl::activateTab(int index) {
    if (!m_tabModel || m_switchingTabs || m_editPromptActive || m_saveInProgress) return;
    if (index < 0 || index >= m_tabModel->count() || index == m_tabModel->activeIndex()) return;
    captureActiveTabState(/*stashEditor=*/true);
    m_tabModel->setActiveIndex(index);
    restoreActiveTabState();
}


bool MainWindow::Impl::confirmDiscardBackgroundTab(int index) {
    const auto* tab = m_tabModel ? m_tabModel->tabAt(index) : nullptr;
    if (!tab || !tab->dirty) return true;
    if (m_editPromptActive || m_saveInProgress) return false;
    const QPointer<MainWindow> self(q);
    const bool previous = std::exchange(m_editPromptActive, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto promptGuard = qScopeGuard([self, previous] {
        if (self) {
            self->d->m_editPromptActive = previous;
            self->d->updatePixelResidency();
        }
    });

    enum { Cancel = 0, SwitchToView = 1, Discard = 2 };
    BrandDialog::Frame frame;
    frame.title = qtTrId("保留编辑结果");
    frame.heading = qtTrId("标签页「%1」有未保存的编辑。关闭前要切换到该标签页查看吗？")
                        .arg(tab->title.isEmpty() ? QFileInfo(tab->path).fileName() : tab->title);
    frame.iconId = QStringLiteral("save");
    frame.tone = BrandDialog::Tone::Accent;
    frame.width = 500;
    frame.part = QStringLiteral("unsavedTabEdits");
    QPointer<ChoiceDialog> box = new ChoiceDialog(
        frame,
        {{qtTrId("放弃编辑"), BrandDialog::ButtonKind::Danger, QStringLiteral("discardTabEdits"),
          Discard, true},
         {qtTrId("取消"), BrandDialog::ButtonKind::Secondary, QStringLiteral("cancelTabClose"),
          Cancel},
         {qtTrId("切换查看"), BrandDialog::ButtonKind::Primary, QStringLiteral("switchToDirtyTab"),
          SwitchToView}},
        chromeThemeMode(), q,
        QFileInfo(tab->isArchive ? tab->archivePath : tab->path).fileName());
    const auto deleteBox = qScopeGuard([box] { if (box) delete box.data(); });
    box->setObjectName(QStringLiteral("unsavedTabEditsBox"));
    const int choice = box->exec();
    if (!self || !box) return false;
    if (choice == Discard) return true;
    if (choice == SwitchToView) {
        QTimer::singleShot(0, q, [this, index] { activateTab(index); });
    }
    return false;
}


bool MainWindow::Impl::closeTabAt(int index) {
    if (!m_tabModel || m_editPromptActive || m_saveInProgress) return false;
    if (index < 0 || index >= m_tabModel->count()) return false;

    if (m_tabModel->count() == 1) {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (doc && doc->isOpen()) {
            if (!confirmLeaveEditedImage()) return false;
            doc->close();
            if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) nav->reset();
            m_tabModel->removeTab(0);
            syncTabBarUi();
        }
        return true;
    }

    const bool closingActive = (index == m_tabModel->activeIndex());
    if (closingActive) {
        if (!confirmLeaveEditedImage()) return false;
        if (m_pixelResidency) m_pixelResidency->cancel();
        m_tabModel->removeTab(index);
        restoreActiveTabState();
        return true;
    }

    if (!confirmDiscardBackgroundTab(index)) return false;
    m_tabModel->removeTab(index);
    syncTabBarUi();
    return true;
}


void MainWindow::Impl::closeOtherTabs(int keepIndex) {
    if (!m_tabModel || keepIndex < 0 || keepIndex >= m_tabModel->count()) return;
    const quint64 keepId = m_tabModel->tabAt(keepIndex)->id;
    for (int i = m_tabModel->count() - 1; i >= 0; --i) {
        if (m_tabModel->tabAt(i)->id == keepId) continue;
        if (!closeTabAt(i)) break;
    }
}


void MainWindow::Impl::closeTabsToRight(int pivotIndex) {
    if (!m_tabModel || pivotIndex < 0 || pivotIndex + 1 >= m_tabModel->count()) return;
    for (int i = m_tabModel->count() - 1; i > pivotIndex; --i) {
        if (!closeTabAt(i)) break;
    }
}


void MainWindow::Impl::switchToTabNumber(int oneBased) {
    if (!m_tabModel || m_tabModel->count() <= 1 || oneBased < 1) return;
    const int target = (oneBased == 9)
        ? (m_tabModel->count() - 1)
        : std::min(oneBased - 1, m_tabModel->count() - 1);
    activateTab(target);
}


void MainWindow::onNewTab() {
    if (!d->m_tabModel || d->m_editPromptActive || d->m_saveInProgress) return;
    if (d->m_tabModel->atCapacity()) {
        d->notify(qtTrId("最多同时打开 %1 个标签页").arg(ViewerTabModel::kMaxTabs));
        return;
    }
    d->captureActiveTabState(/*stashEditor=*/true);
    d->m_tabModel->addTab({}, /*activate=*/true);
    d->restoreActiveTabState();
}


void MainWindow::onOpenInNewTab() {
    if (!d->m_ctx || d->m_editPromptActive || d->m_saveInProgress) return;
    QStringList pats;
    if (auto* reg = d->m_ctx->imageSources())
        for (const QString& e : reg->supportedExtensions())
            pats << (QStringLiteral("*.") + e);
    pats.removeDuplicates();
    const QString filter =
        qtTrId("图片 (%1);;压缩包 (*.zip *.cbz *.rar *.cbr *.7z *.cb7);;所有文件 (*)")
            .arg(pats.join(' '));
    const QString path = QFileDialog::getOpenFileName(this, qtTrId("在新标签页中打开"), {}, filter);
    if (!path.isEmpty()) openImageInNewTab(path);
}


void MainWindow::onCloseCurrentTab() {
    if (!d->m_tabModel) return;
    d->closeTabAt(d->m_tabModel->activeIndex());
}


void MainWindow::onCloseOtherTabs() {
    if (!d->m_tabModel) return;
    d->closeOtherTabs(d->m_tabModel->activeIndex());
}


void MainWindow::onNextTab() {
    if (!d->m_tabModel || d->m_tabModel->count() <= 1) return;
    d->activateTab((d->m_tabModel->activeIndex() + 1) % d->m_tabModel->count());
}


void MainWindow::onPrevTab() {
    if (!d->m_tabModel || d->m_tabModel->count() <= 1) return;
    d->activateTab((d->m_tabModel->activeIndex() - 1 + d->m_tabModel->count()) % d->m_tabModel->count());
}


void MainWindow::openImageInNewTab(const QString& path) {
    if (path.isEmpty() || !d->m_ctx || !d->m_tabModel || d->m_editPromptActive || d->m_saveInProgress) return;
    d->m_startupOpenRequested = true;
    const int existing = d->m_tabModel->findByPath(path);
    if (existing >= 0) {
        if (existing != d->m_tabModel->activeIndex()) d->activateTab(existing);
        return;
    }
    const bool activeBlank = d->m_tabModel->activeTab().isBlank()
        && !(d->m_ctx->document() && d->m_ctx->document()->isOpen())
        && !(d->m_ctx->navigator() && d->m_ctx->navigator()->isScanning());
    if (activeBlank) {
        d->openPath(path);
        return;
    }
    if (d->m_tabModel->atCapacity()) {
        d->notify(qtTrId("最多同时打开 %1 个标签页").arg(ViewerTabModel::kMaxTabs));
        return;
    }
    d->captureActiveTabState(/*stashEditor=*/true);
    ViewerTabState next;
    next.path = path;
    next.activeFilePath = path;
    next.title = QFileInfo(path).fileName();
    d->m_tabModel->addTab(std::move(next), /*activate=*/true);
    d->restoreActiveTabState();
}


int MainWindow::tabCountForTest() const { return d->m_tabModel ? d->m_tabModel->count() : 0; }

int MainWindow::activeTabIndexForTest() const { return d->m_tabModel ? d->m_tabModel->activeIndex() : -1; }

QString MainWindow::tabTitleForTest(int index) const {
    const auto* tab = d->m_tabModel ? d->m_tabModel->tabAt(index) : nullptr;
    return tab ? ViewerTabModel::displayTitleFor(*tab) : QString();
}

bool MainWindow::tabDirtyForTest(int index) const {
    const auto* tab = d->m_tabModel ? d->m_tabModel->tabAt(index) : nullptr;
    return tab && tab->dirty;
}

bool MainWindow::tabBarVisibleForTest() const {
    return d->m_tabToolbar && d->m_tabToolbar->isVisible();
}

void MainWindow::activateTabForTest(int index) { d->activateTab(index); }

bool MainWindow::closeTabForTest(int index) { return d->closeTabAt(index); }

}  // namespace janus::ui
