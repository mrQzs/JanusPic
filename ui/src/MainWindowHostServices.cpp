#include <QCoreApplication>
#include "MainWindowImpl.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/ICanvasViewportService.h"
#include "janus/uikit/IGpuGradingPreviewService.h"
#include "RhiResidencyWidget.h"
#include "UmaImageAllocator.h"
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
#include <QMutex>
#include <QMutexLocker>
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
class PixelResidencyWindowObserver final : public QObject {
public:
    PixelResidencyWindowObserver(std::function<void(bool)> changed, QObject* parent)
        : QObject(parent), m_changed(std::move(changed)) { qApp->installEventFilter(this); }
protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide
            || event->type() == QEvent::WindowStateChange) {
            if (auto* widget = qobject_cast<QWidget*>(object); widget && widget->isWindow())
                m_changed(event->type() == QEvent::Show && widget->isModal());
        }
        return false;
    }
private:
    std::function<void(bool)> m_changed;
};
}  // namespace



class ThumbnailStripUiService final : public QObject, public IThumbnailStripUiService {
public:
    explicit ThumbnailStripUiService(MainWindow* window) : QObject(window), m_window(window) {}
    void invalidate() { m_window = nullptr; }

    bool addControl(const QString& id, QWidget* widget) override;
    bool removeControl(const QString& id) override;
    void refresh() override;
    void setThumbnailSize(int px) override;
    int  thumbnailSize() const override;

private:
    QPointer<MainWindow> m_window;
};


bool ThumbnailStripUiService::addControl(const QString& id, QWidget* widget) {
    return (QThread::currentThread() == thread() && m_window)
        ? m_window->d->addThumbnailControl(id, widget) : false;
}


bool ThumbnailStripUiService::removeControl(const QString& id) {
    return (QThread::currentThread() == thread() && m_window)
        ? m_window->d->removeThumbnailControl(id) : false;
}


void ThumbnailStripUiService::refresh() {
    if (QThread::currentThread() == thread() && m_window) {
        m_window->d->syncThumbnails();
        m_window->d->updateStatus();
    }
}


void ThumbnailStripUiService::setThumbnailSize(int px) {
    if (QThread::currentThread() == thread() && m_window) m_window->d->setThumbnailSize(px);
}


int ThumbnailStripUiService::thumbnailSize() const {
    return (QThread::currentThread() == thread() && m_window)
        ? m_window->d->thumbnailSize() : kThumbSizeDefault;
}


// P11：编辑类插件的显示图通道（IImageEditUiService 的窗口侧实现）。
class ImageEditUiService final : public QObject, public IImageEditUiService,
                                 public IDocumentChangeUiService,
                                 public IHostUiService,
                                 public ICanvasViewportService {
public:
    explicit ImageEditUiService(MainWindow* window) : QObject(window), m_window(window) {}
    void invalidate() {
        QMutexLocker locker(&m_windowMutex);
        m_window = nullptr;
    }

    bool confirmDocumentChange() override {
        return QThread::currentThread() == thread() && m_window
            && m_window->d->confirmLeaveEditedImage();
    }

    bool confirmDocumentChangeTo(const QString& targetName) override {
        return QThread::currentThread() == thread() && m_window
            && m_window->d->confirmLeaveEditedImage(targetName);
    }

    QImage currentImage() const override {
        if (QThread::currentThread() != thread() || !m_window) return {};
        const auto full = m_window->ensureFullCurrentImage();
        return full.fullAvailable ? full.image : QImage();
    }

    bool applyImage(const QImage& image) override {
        // Compatibility for immediate GUI actions, not delayed work.
        if (image.isNull()) return false;
        const QPointer<ImageEditUiService> self(this);
        const auto snapshot = captureSnapshot();
        return self && snapshot.isValid() && self->applyImage(image, snapshot.version);
    }

    janus::core::EditorSnapshot captureSnapshot() const override {
        if (QThread::currentThread() != thread() || !m_window) return {};
        const QPointer<const ImageEditUiService> self(this);
        const auto full = m_window->ensureFullCurrentImage();
        if (!self || !m_window || !full.fullAvailable || !m_window->d->m_editorSession) return {};
        if (m_window->d->m_view)
            if (auto* animation = m_window->d->m_view->animPlayback()) animation->pause();
        auto* doc = m_window->d->m_ctx ? m_window->d->m_ctx->document() : nullptr;
        const auto metadata = doc ? m_window->d->m_editorSession->recoverableSnapshot(doc->stateRevision())
                                  : janus::core::EditorPixelSnapshot{};
        if (!metadata.isValid() || metadata.version != full.version) return {};
        // Preserve the plugin ABI. Only this returned snapshot owns the
        // materialized pixels; backed-only session/history owners stay released.
        return {full.image, metadata.path, metadata.page, metadata.fullResolution,
                metadata.animated, metadata.version};
    }

    bool isCurrent(const janus::core::EditorVersion& expected) const override {
        if (QThread::currentThread() != thread() || !m_window
            || m_window->d->m_editorSourceChanging) return false;
        auto* doc = m_window->d->m_ctx ? m_window->d->m_ctx->document() : nullptr;
        return doc && doc->isOpen()
            && m_window->d->m_editorSession->isCurrent(expected, doc->stateRevision());
    }

    bool applyImage(const QImage& image, const janus::core::EditorVersion& expected) override {
        return isCurrent(expected) && m_window->d->applyEditorImage(image, expected);
    }

    bool applyRaster(const QImage& image, const QString& title, const QString& detail,
                     const janus::core::EditorVersion& expected) override {
        if (!isCurrent(expected) || image.isNull()) return false;
        janus::core::EditStep step;
        step.kind = janus::core::EditStep::Kind::Raster;
        step.title = title;
        step.detail = detail;
        return m_window->d->applyEditorImage(image, expected, &step);
    }

    bool applyOperation(const QString& opId, const QVariantMap& params, const QImage& result,
                        const janus::core::EditorVersion& expected) override {
        if (!isCurrent(expected) || result.isNull()) return false;
        janus::core::EditStep step;
        if (const auto* op = m_window->d->m_editHistory ? m_window->d->m_editHistory->operation(opId) : nullptr) {
            step.opId = opId;
            step.opVersion = op->version();
            step.params = params;
            step.title = op->titleFor(params);
            step.detail = op->summarize(params);
        } else {   // 操作没注册(插件版本不配套):退成像素步骤,至少能撤销、能留下
            step.kind = janus::core::EditStep::Kind::Raster;
            step.title = opId;
        }
        return m_window->d->applyEditorImage(result, expected, &step);
    }

    bool undo() override {
        return QThread::currentThread() == thread() && m_window
            && m_window->d->moveEditorHistory(false);
    }
    bool redo() override {
        return QThread::currentThread() == thread() && m_window
            && m_window->d->moveEditorHistory(true);
    }

    void setRegionSelectionHint(const QString& action, const QString& hint,
                                const QString& iconId, int style) override {
        if (QThread::currentThread() != thread() || !m_window || !m_window->d->m_view) return;
        // 图标在这里按浮层强调色栅格化,画布本身不依赖图标库。
        const QPixmap icon = iconId.isEmpty() ? QPixmap()
            : janus::uikit::IconRepository::pixmap(
                  iconId, janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent,
                                                   m_window->d->chromeThemeMode()), 15);
        m_window->d->m_view->setCropHint(action, hint, icon, style);
    }

    bool beginRegionSelection(double aspectRatio,
                              std::function<void(const QRect&)> done) override {
        if (QThread::currentThread() != thread() || !m_window || !m_window->d->m_view || !done)
            return false;
        const QPointer<ImageEditUiService> self(this);
        const auto snapshot = captureSnapshot();
        if (!self || !m_window || !snapshot.isValid()) {
            if (self && m_window && m_window->d->m_view) m_window->d->m_view->setCropHint({}, {}, {}, 0);
            return false;
        }
        ImageView* view = m_window->d->m_view;
        if (!view || view->cropSelectionActive()) return false;   // 进行中的圈选保留自己的提示

        // 单次会话：选择或取消任一信号触发后即断开（以临时上下文对象承载连接）。
        auto* once = new QObject(view);
        QObject::connect(view, &ImageView::cropSelected, once,
                         [self, view, once, done, version = snapshot.version](const QRect& rect) {
                             QObject::disconnect(view, nullptr, once, nullptr);
                             done((self && self->isCurrent(version)) ? rect : QRect());
                             once->deleteLater();
                         });
        QObject::connect(view, &ImageView::cropCanceled, once,
                         [view, once, done]() {
                             QObject::disconnect(view, nullptr, once, nullptr);
                             done(QRect());
                             once->deleteLater();
                         });
        view->beginCropSelection(aspectRatio);
        if (self && m_window) m_window->d->updatePixelResidency();
        if (!view->cropSelectionActive()) {   // 无图等原因未进入圈选
            view->setCropHint({}, {}, {}, 0);   // 提示不能留给下一次圈选
            once->deleteLater();
            return false;
        }
        return true;
    }

    // 新品牌(简报 §2.8 C):每套主题只有一个强调族,打开编辑工具不再换色。
    // 接口保留(插件 ABI),登记即接受、不改主题。
    void adoptEditorDialog(QWidget*) override {}


    // IHostUiService
    QWidget* hostWindow() const override {
        return (QThread::currentThread() == thread()) ? m_window.data() : nullptr;
    }
    void showStatusMessage(const QString& text, int timeoutMs) override {
        if (QThread::currentThread() == thread() && m_window && m_window->statusBar())
            m_window->statusBar()->showMessage(text, timeoutMs);
    }
    void queuePluginCommand(const QString& commandId) override {
        QMutexLocker locker(&m_windowMutex);
        if (m_window)
            QMetaObject::invokeMethod(m_window.data(), &MainWindow::onPluginCommand,
                                      Qt::QueuedConnection, commandId);
    }
    void showEditFeedback(const QString& kind, const QString& title,
                          const QString& detail, const QString& commandId) override {
        if (QThread::currentThread() == thread() && m_window)
            m_window->showEditFeedback(kind, title, detail, commandId);
    }
    bool showCaptureBusy() override {
        if (QThread::currentThread() != thread() || !m_window) return false;
        m_window->showCaptureBusy();
        return true;
    }
    void showKeptCapture(const QString& path) override {
        if (QThread::currentThread() == thread() && m_window)
            m_window->showKeptCapture(path);
    }

    // ICanvasViewportService
    QWidget* viewportWidget() const override {
        return (QThread::currentThread() == thread() && m_window && m_window->d->m_view)
            ? m_window->d->m_view->viewport() : nullptr;
    }
    QImage displayedImage() const override {
        return (QThread::currentThread() == thread() && m_window && m_window->d->m_view)
            ? m_window->d->m_view->displayedImage() : QImage();
    }
    QPointF mapViewportToImage(const QPoint& viewportPos) const override {
        return (QThread::currentThread() == thread() && m_window && m_window->d->m_view)
            ? m_window->d->m_view->mapToScene(viewportPos) : QPointF();
    }

private:
    mutable QMutex m_windowMutex;
    QPointer<MainWindow> m_window;
};


// Return a transient exact lease for a released editor state. Only a newly
// opened preview is promoted to a full editor baseline; existing edits/history
// are never reset or repopulated just because an output operation needs pixels.
MainWindow::EnsureFullResult MainWindow::ensureFullCurrentImage() {
    if (QThread::currentThread() != thread() || d->m_editorSourceChanging) return {};
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return {};
    const auto snapshot = d->m_editorSession->recoverableSnapshot(doc->stateRevision());
    if (!snapshot.isValid()) return {};
    if (snapshot.fullResolution && !snapshot.image.isNull())
        return {snapshot.image, true, snapshot.version};

    const QPointer<MainWindow> self(this);
    const bool previous = std::exchange(d->m_editorSourceChanging, true);
    if (d->m_pixelResidency) d->m_pixelResidency->cancel();
    const auto presenting = qScopeGuard([self, previous] {
        if (self) {
            self->d->m_editorSourceChanging = previous;
            self->d->updatePixelResidency();
        }
    });
    auto stillCurrent = [&] {
        if (!self) return false;
        auto* currentDoc = self->d->m_ctx ? self->d->m_ctx->document() : nullptr;
        return currentDoc == doc && currentDoc && currentDoc->isOpen()
            && self->d->m_editorSession->isCurrent(snapshot.version, currentDoc->stateRevision())
            && self->d->m_editorSession->storageStats().currentStateId == snapshot.stateId;
    };
    QImage full;
    if (snapshot.fullResolution) {
        const auto restored = restorePixelLease(this, d->currentFileName(), [snapshot](const std::atomic_bool* cancel) {
            return snapshot.materialize(cancel);
        });
        if (!stillCurrent() || !restored) return {};
        if (restored->succeeded()) full = restored->image;
    } else if (auto* storage = dynamic_cast<core::IDocumentPixelStorage*>(doc);
               storage && storage->pixelStorageState().exactBackingAvailable) {
        // A backed cache hit opens with a bounded preview. Restore the accepted
        // document file, including after deletion of the original source path.
        const auto request = storage->preparePixelRestore();
        if (!request.isValid()) return {};
        const auto restored = restorePixelLease(this, d->currentFileName(), [request](const std::atomic_bool* cancel) {
            return request.materialize(cancel);
        });
        if (!stillCurrent() || !restored) return {};
        full = storage->acceptPixelRestore(*restored);
    } else {
        // Existing decoder contract for ordinary previews/native providers.
        // DocumentSession is GUI-thread owned; this legacy call is not moved
        // into the exact-file worker or used for a backed state.
        QApplication::setOverrideCursor(Qt::WaitCursor);
        full = doc->decodeCurrentFullSync();
        QApplication::restoreOverrideCursor();
        if (!self) return {};
        auto* currentDoc = d->m_ctx ? d->m_ctx->document() : nullptr;
        // The legacy decoder advances the document revision on success. Its
        // preview editor must still be unchanged; promoteFullResolution then
        // explicitly adopts that new decoded revision. A backing restore above
        // never has this exception and must match the captured revision exactly.
        if (currentDoc != doc || !currentDoc || !currentDoc->isOpen()
            || currentDoc->currentPath() != snapshot.path || currentDoc->currentPage() != snapshot.page
            || currentDoc->stateRevision() < snapshot.version.document
            || d->m_editorSession->version() != snapshot.version
            || d->m_editorSession->storageStats().currentStateId != snapshot.stateId) return {};
    }
    if (full.isNull()) {
        const QString msg = qtTrId("原图无法完整解码,已取消以避免输出缩小图");
        statusBar()->showMessage(msg, 5000);
        if (isFullScreen() && d->m_view)
            QToolTip::showText(d->m_view->mapToGlobal(d->m_view->rect().center()), msg, d->m_view);
        return {};
    }
    if (snapshot.fullResolution) return {full, true, snapshot.version};
    if (!d->m_editorSession->promoteFullResolution(full, snapshot.version, doc->stateRevision()))
        return {};
    if (d->m_editHistory) d->m_editHistory->adoptBaseState(d->currentEditorStateId());
    const auto version = d->m_editorSession->version();
    d->invalidateApngCandidate();
    if (d->m_view) {
        d->m_view->captureReplaceState();
        d->m_view->setImage(full);
        d->m_view->restoreReplaceState();
    }
    d->refreshUndoActions();
    return {full, true, version};
}


MainWindow::EnsureFullResult MainWindow::ensureFullOrientedCurrentImage() {
    const QPointer<MainWindow> self(this);
    // View transforms do not advance EditorVersion. Capture them before the
    // nested restore so an output cannot silently acquire a later orientation.
    QTransform orientation;
    if (d->m_view) {
        if (d->m_view->rotation()) orientation.rotate(d->m_view->rotation());
        if (d->m_view->flippedH()) orientation.scale(-1, 1);
        if (d->m_view->flippedV()) orientation.scale(1, -1);
    }
    const auto full = ensureFullCurrentImage();
    if (!self || !full.fullAvailable || full.image.isNull()) return {};
    QImage image = orientation.isIdentity()
        ? full.image : full.image.transformed(orientation, Qt::FastTransformation);
    const bool available = !image.isNull();
    return {std::move(image), available, full.version};
}


qint64 MainWindow::Impl::defaultActiveResidentBudgetBytes() const {
    if (!m_ctx || !m_ctx->config()) return 256LL * 1024 * 1024;
    const qint64 mb = std::max<qint64>(0, m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB"), 256).toLongLong());
    const qint64 mp = std::max<qint64>(0, m_ctx->config()->get(QStringLiteral("memory/maxFrameMP"), 32).toLongLong());
    const qint64 cacheBytes = mb > std::numeric_limits<qint64>::max() / (1024LL * 1024)
        ? std::numeric_limits<qint64>::max() : mb * 1024LL * 1024;
    const qint64 frameBytes = mp > std::numeric_limits<qint64>::max() / janus::core::kFrameBudgetBytesPerMegapixel
        ? std::numeric_limits<qint64>::max() : mp * janus::core::kFrameBudgetBytesPerMegapixel;
    return std::min(cacheBytes, frameBytes);
}


void MainWindow::Impl::configurePixelResidency(qint64 minimumSourceBytes, int idleDelayMs,
                                               qint64 activeResidentBudgetBytes) {
    delete std::exchange(m_pixelResidency, nullptr);
    if (!m_editorSession || !m_view || !m_ctx || !m_ctx->document()) return;
    PixelResidencyController::Options options;
    options.minimumSourceBytes = minimumSourceBytes;
    options.idleDelayMs = idleDelayMs;
    if (activeResidentBudgetBytes >= 0) {
        m_pixelResidencyUsesConfigBudget = false;
        options.activeResidentBudgetBytes = activeResidentBudgetBytes;
    } else if (minimumSourceBytes >= 64LL * 1024 * 1024) {
        m_pixelResidencyUsesConfigBudget = true;
        options.activeResidentBudgetBytes = defaultActiveResidentBudgetBytes();
    } else {
        m_pixelResidencyUsesConfigBudget = false;
        options.activeResidentBudgetBytes = 0;
    }
    m_pixelResidency = new PixelResidencyController(m_editorSession.get(), m_ctx->document(),
        m_view, [this] { return pixelResidencyEligible(); }, options, q);
    connect(m_pixelResidency, &PixelResidencyController::storageChanged, q, [this] {
        // Storage changes do not create an edit, reopen a document or refill
        // the released owners. Readiness and metadata remain query-only.
        refreshUndoActions();
        updateStatus();
        updateHud();
    });
    const auto recheck = [this] { updatePixelResidency(); };
    connect(m_view, &ImageView::compareChanged, m_pixelResidency, recheck);
    connect(m_view, &ImageView::cropSelected, m_pixelResidency, recheck);
    connect(m_view, &ImageView::cropCanceled, m_pixelResidency, recheck);
    new PixelResidencyWindowObserver([this](bool openingModal) {
        if (openingModal) m_pixelResidency->cancel();
        updatePixelResidency();
    }, m_pixelResidency);
    updatePixelResidency();
}


bool MainWindow::Impl::pixelResidencyEligible() const {
    return q->isVisible() && !q->isMinimized() && !m_quitting && !m_editorSourceChanging
        && !m_editPromptActive && !m_saveInProgress && !QApplication::activeModalWidget()
        && m_view && !m_view->compareEnabled() && !m_view->cropSelectionActive();
}


void MainWindow::Impl::updatePixelResidency() {
    if (!m_pixelResidency) return;
    const auto applyResidency = [this] {
        const bool enabled = m_ctx && m_ctx->config()
            && m_ctx->config()->get(QStringLiteral("perf/gpuCanvas"), false).toBool()
            && m_view && m_view->rhiCanvasEnabled();
        m_pixelResidency->setEnabled(enabled);
    };
    applyResidency();
    // Many callers still hold a source/save/prompt scope guard. Recheck once
    // after it unwinds, including zero-delay test options and canceled dialogs.
    if (m_pixelResidencyRetryQueued) return;
    m_pixelResidencyRetryQueued = true;
    QTimer::singleShot(0, q, [this, applyResidency] {
        m_pixelResidencyRetryQueued = false;
        if (m_pixelResidency) applyResidency();
    });
}


class GpuGradingPreviewService final : public QObject,
                                       public janus::uikit::IGpuGradingPreviewService {
public:
    explicit GpuGradingPreviewService(ImageView* view, QObject* parent = nullptr)
        : QObject(parent), m_view(view) {}

    void invalidate() noexcept {
        m_valid = false;
        m_view.clear();
    }

    bool isGpuGradingAvailable() const noexcept override {
        return m_valid && ImageView::rhiCanvasSupported();
    }

    std::unique_ptr<janus::uikit::IGpuGradingPreviewCanvas> createPreviewCanvas(QWidget* parent) override {
        if (!isGpuGradingAvailable()) return nullptr;
        const auto displayProfile = m_view
            ? m_view->displayColorProfile()
            : janus::core::DisplayProfileInfo{};
        const auto displaySettings = m_view
            ? m_view->displayColorSettings()
            : janus::core::DisplayColorSettings{};
        const auto floatPreview = m_view
            ? m_view->floatPreviewOptions()
            : janus::core::FloatPreviewOptions{};

        class RhiGradingCanvas final : public janus::uikit::IGpuGradingPreviewCanvas {
        public:
            RhiGradingCanvas(QWidget* host,
                             janus::core::DisplayProfileInfo profile,
                             janus::core::DisplayColorSettings colorSettings,
                             janus::core::FloatPreviewOptions floatOpts)
                : m_rhi(std::make_unique<RhiResidencyWidget>(host))
                , m_rhiGuard(m_rhi.get())
                , m_displayProfile(std::move(profile))
                , m_displayColorSettings(colorSettings)
                , m_floatPreview(floatOpts) {
                m_rhi->setObjectName(QStringLiteral("caGpuPreview"));
                m_rhi->setAttribute(Qt::WA_TransparentForMouseEvents);
                m_rhi->setFocusPolicy(Qt::NoFocus);
                m_rhi->setHighDepthEnabled(true);
                auto backend = RhiResidencyWidget::Backend::Null;
                switch (GpuProbe::preferredRhiBackend()) {
                case GpuProbe::RhiBackend::Direct3D11: backend = RhiResidencyWidget::Backend::Direct3D11; break;
                case GpuProbe::RhiBackend::Direct3D12: backend = RhiResidencyWidget::Backend::Direct3D12; break;
                case GpuProbe::RhiBackend::Metal:      backend = RhiResidencyWidget::Backend::Metal; break;
                case GpuProbe::RhiBackend::Vulkan:     backend = RhiResidencyWidget::Backend::Vulkan; break;
                case GpuProbe::RhiBackend::OpenGL:     backend = RhiResidencyWidget::Backend::OpenGL; break;
                case GpuProbe::RhiBackend::Null:       break;
                }
                if (backend == RhiResidencyWidget::Backend::Null || !m_rhi->setBackend(backend)) {
                    m_usable = false;
                }
                m_rhi->setCanvasBackground(QColor(0x16, 0x18, 0x1c), false, Qt::white, Qt::gray, 0);
            }
            ~RhiGradingCanvas() override {
                // F-B9: Decouple unique_ptr lifetime from Qt parent-child destruction order.
                if (!m_rhiGuard) {
                    (void)m_rhi.release();
                } else if (m_rhi) {
                    m_rhi->setParent(nullptr);
                    m_rhi.reset();
                }
            }
            QWidget* widget() override { return m_rhiGuard.data(); }
            bool isHardwareReady() const noexcept override {
                return m_usable && m_rhiGuard
                    && m_rhi->residencyState() != RhiResidencyWidget::ResidencyState::DeviceLost
                    && m_rhi->supportsGpuColorPipeline();
            }
            void setSourceImage(const QImage& source) override {
                if (!m_usable || !m_rhiGuard) return;
                // F-B5b: Bind the active monitor ICC & HDR 3D-LUT so wide-gamut / HDR grading
                // preview matches the main ImageView canvas identically.
                if (!source.isNull()) {
                    const auto hdr = janus::core::inspectHdrImage(source);
                    m_rhi->setDisplayLut3D(janus::core::bakeDisplayColorLut3D(
                        source.colorSpace(), hdr.transfer, m_displayColorSettings,
                        m_displayProfile, m_floatPreview));
                } else {
                    m_rhi->clearDisplayLut3D();
                }
                m_rhi->setTile(UmaImageAllocator::promoteIfEligible(source));
            }
            void setGradingParams(const janus::uikit::GpuLiveGradingParams& params) override {
                if (!m_usable || !m_rhiGuard) return;
                m_rhi->setLiveGradingParams(params);
            }
        private:
            std::unique_ptr<RhiResidencyWidget> m_rhi;
            QPointer<RhiResidencyWidget> m_rhiGuard;
            janus::core::DisplayProfileInfo m_displayProfile;
            janus::core::DisplayColorSettings m_displayColorSettings;
            janus::core::FloatPreviewOptions m_floatPreview;
            bool m_usable = true;
        };
        auto canvas = std::make_unique<RhiGradingCanvas>(
            parent, displayProfile, displaySettings, floatPreview);
        if (!canvas->isHardwareReady()) return nullptr;
        return canvas;
    }

private:
    QPointer<ImageView> m_view;
    bool m_valid = true;
};

void MainWindow::Impl::installHostServices() {
    if (!m_ctx || !m_ctx->services()) return;
    m_thumbService = new ThumbnailStripUiService(q);
    m_ctx->services()->registerService<IThumbnailStripUiService>(m_thumbService.data());
    m_editService = new ImageEditUiService(q); // owned by the window
    m_ctx->services()->registerService<IImageEditUiService>(m_editService.data());
    m_ctx->services()->registerService<IDocumentChangeUiService>(m_editService.data());
    m_ctx->services()->registerService<IHostUiService>(m_editService.data());
    m_ctx->services()->registerService<ICanvasViewportService>(m_editService.data());
    m_gpuGradingService = new GpuGradingPreviewService(m_view, q);
    m_ctx->services()->registerService<janus::uikit::IGpuGradingPreviewService>(m_gpuGradingService.data());
}

void MainWindow::Impl::uninstallHostServices() {
    if (m_ctx && m_ctx->services()) {
        m_ctx->services()->unregisterService<IThumbnailStripUiService>();
        m_ctx->services()->unregisterService<IImageEditUiService>();
        m_ctx->services()->unregisterService<IDocumentChangeUiService>();
        m_ctx->services()->unregisterService<IHostUiService>();
        m_ctx->services()->unregisterService<ICanvasViewportService>();
        m_ctx->services()->unregisterService<janus::uikit::IGpuGradingPreviewService>();
    }
    if (m_thumbService) {
        m_thumbService->invalidate();
        m_thumbService = nullptr;
    }
    if (m_editService) {
        m_editService->invalidate();
        m_editService = nullptr;
    }
    if (m_gpuGradingService) {
        m_gpuGradingService->invalidate();
        m_gpuGradingService = nullptr;
    }
}


}  // namespace janus::ui
