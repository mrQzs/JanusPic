#include <QCoreApplication>

#include "janus/imgkernel/ScrollStitchMatcher.h"
#include "janus/uikit/ScreenshotSession.h"
#include "janus/uikit/PinWindowManager.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScrollCaptureController.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
#include "janus/uikit/VectorAnnotationDoc.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/uikit/IHostUiService.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QMessageBox>
#include <QPointer>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTimer>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

namespace {

using janus::uikit::ScreenshotAction;
using janus::uikit::ScreenshotArchiveMetadata;
using janus::uikit::ScreenshotCaptureOptions;
using janus::uikit::ScreenshotSession;
using janus::uikit::ScreenshotMode;

constexpr auto kRegionCommand = "com.janus.screenshot.capture-region";
constexpr auto kWindowCommand = "com.janus.screenshot.capture-window";
constexpr auto kFullCommand = "com.janus.screenshot.capture-fullscreen";
constexpr auto kScrollCommand = "com.janus.screenshot.capture-scroll";
constexpr auto kInstantRegionCommand = "com.janus.screenshot.capture-region-instant";
constexpr auto kLibraryCommand = "com.janus.screenshot.library";
constexpr auto kPinClipboardCommand = "com.janus.screenshot.pin-clipboard";
constexpr auto kAnnotationCommand = "com.janus.annotation.workbench";

class ImgKernelScrollFrameStitcher final : public janus::uikit::IScrollFrameStitcher {
public:
    void reset() override { m_matcher.reset(); }

    janus::uikit::ScrollCaptureStepInfo feedFrame(const QImage& frame) override {
        const auto res = m_matcher.feedFrame(frame);
        janus::uikit::ScrollCaptureStepInfo info;
        switch (res.status) {
        case janus::imgkernel::ScrollStitchStatus::FirstFrame:
            info.status = janus::uikit::ScrollCaptureStepStatus::FirstFrame; break;
        case janus::imgkernel::ScrollStitchStatus::Appended:
            info.status = janus::uikit::ScrollCaptureStepStatus::Appended; break;
        case janus::imgkernel::ScrollStitchStatus::NoMovement:
            info.status = janus::uikit::ScrollCaptureStepStatus::NoMovement; break;
        case janus::imgkernel::ScrollStitchStatus::ReachedBottom:
            info.status = janus::uikit::ScrollCaptureStepStatus::ReachedBottom; break;
        case janus::imgkernel::ScrollStitchStatus::LostLock:
            info.status = janus::uikit::ScrollCaptureStepStatus::LostLock; break;
        case janus::imgkernel::ScrollStitchStatus::LimitReached:
            info.status = janus::uikit::ScrollCaptureStepStatus::LimitReached; break;
        case janus::imgkernel::ScrollStitchStatus::InvalidInput:
            info.status = janus::uikit::ScrollCaptureStepStatus::InvalidInput; break;
        }
        info.deltaY         = res.deltaY;
        info.stitchedHeight = res.stitchedHeight;
        info.confidence     = res.confidence;
        info.detail         = res.detail;
        return info;
    }

    QImage resultImage() const override { return m_matcher.resultImage(); }
    QImage previewImage(int maxWidth, int maxHeight) const override {
        return m_matcher.previewImage(maxWidth, maxHeight);
    }
    int frameCount() const noexcept override { return m_matcher.frameCount(); }
    int currentHeight() const noexcept override { return m_matcher.currentHeight(); }
    int frameWidth() const noexcept override { return m_matcher.frameWidth(); }

private:
    janus::imgkernel::ScrollStitchMatcher m_matcher;
};

struct StoreResult {
    QString path;
    QString error;
};

QString storeCapture(const QImage& image, QString* error) {
    QDir directory(QDir::tempPath() + QStringLiteral("/JanusPic/screenshots"));
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        if (error)
            *error = qtTrId("无法创建截图临时目录：%1")
                         .arg(directory.absolutePath());
        return {};
    }

    const QString stamp =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    QTemporaryFile file(
        directory.absoluteFilePath(QStringLiteral("screenshot_%1_XXXXXX.png").arg(stamp)));
    file.setAutoRemove(true);
    if (!file.open()) {
        if (error) *error = qtTrId("无法创建截图临时文件");
        return {};
    }
    if (!image.save(&file, "PNG") || !file.flush()) {
        if (error) *error = qtTrId("无法写入截图临时文件");
        return {};
    }
    const QString path = file.fileName();
    file.setAutoRemove(false);
    file.close();
    return path;
}

class ScreenshotPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata metadata;
        metadata.id = QStringLiteral("com.janus.screenshot");
        metadata.name = QStringLiteral("Screenshot");
        metadata.version = QStringLiteral("1.0.0");
        metadata.author = QStringLiteral("JanusPic");
        metadata.license = QStringLiteral("Apache-2.0");
        metadata.abi = QStringLiteral("janus-plugin-2.3");
        metadata.category = QStringLiteral("tool");
        metadata.lazy = false;
        metadata.load_mode = QStringLiteral("in-process");
        metadata.ui_anchors = {QStringLiteral("main_menu/plugins")};
        metadata.permissions = {QStringLiteral("screen-capture"),
                                QStringLiteral("clipboard-write"),
                                QStringLiteral("file-write")};
        return metadata;
    }

    bool initialize(janus::core::ICoreContext* context) override {
        m_context = context;
        if (!m_context || !m_context->commands() || !m_context->document()) return false;

        const bool region = registerCommand(
            QString::fromLatin1(kRegionCommand), qtTrId("截图"),
            QStringLiteral("Ctrl+Shift+S"), ScreenshotMode::Region, true,
            QStringLiteral("main_menu/plugins/tools"));
        const bool window = registerCommand(
            QString::fromLatin1(kWindowCommand), qtTrId("截图"), {},
            ScreenshotMode::Region, true,
            QStringLiteral("internal/compat"));
        const bool full = registerCommand(
            QString::fromLatin1(kFullCommand), qtTrId("全屏截图"), {},
            ScreenshotMode::FullScreen, true,
            QStringLiteral("main_menu/plugins/tools"));
        const bool scroll = registerCommand(
            QString::fromLatin1(kScrollCommand), qtTrId("滚动长截图"), {},
            ScreenshotMode::ScrollRegion, true,
            QStringLiteral("main_menu/plugins/tools"));
        const bool instant = registerCommand(
            QString::fromLatin1(kInstantRegionCommand), qtTrId("截图"), {},
            ScreenshotMode::Region, false, QStringLiteral("internal/instant"));
        const bool library = registerLibraryCommand();
        const bool pinClip = registerPinClipboardCommand();
        if (region && window && full && scroll && instant && library && pinClip) {
            janus::uikit::ScrollCaptureController::registerDefaultStitcherFactory(
                []() -> std::unique_ptr<janus::uikit::IScrollFrameStitcher> {
                    return std::make_unique<ImgKernelScrollFrameStitcher>();
                });
            janus::uikit::PinWindowManager::instance().setDefaultConfigStore(m_context->config());
            m_postPipeline = std::make_unique<janus::uikit::ScreenshotPostPipeline>(m_context);
            QObject::connect(m_postPipeline.get(),
                             &janus::uikit::ScreenshotPostPipeline::jobArchived,
                             m_postPipeline.get(),
                             [this](quint64, const janus::core::ScreenshotRecord&, bool) {
                                 reapInactiveHandoffs();
                             });
            subscribeHandoffReaperEvents();
            return true;
        }

        unregisterCommands();
        m_postPipeline.reset();
        m_context = nullptr;
        return false;
    }

    void activate() override {
        if (m_postPipeline)
            m_postPipeline->resumeBackgroundWork();
        subscribeHandoffReaperEvents();
    }

    void deactivate() override {
        cancelPendingAnnotation();
        destroyCapture();
        destroyStoreTask();
        if (m_postPipeline) {
            m_postPipeline->cancelBackgroundWork();
            m_postPipeline->waitForIdle();
        }
        reapInactiveHandoffs();
        unsubscribeHandoffReaperEvents();
    }

    void shutdown() override {
        cancelPendingAnnotation();
        destroyCapture();
        destroyStoreTask();
        if (m_postPipeline) {
            m_postPipeline->cancelBackgroundWork();
            m_postPipeline->waitForIdle();
            reapInactiveHandoffs();
            m_postPipeline.reset();
        }
        unsubscribeHandoffReaperEvents();
        unregisterCommands();
        m_context = nullptr;
    }

private:
    friend struct ScreenshotPluginTestAccess;
    janus::uikit::IHostUiService* hostUi() const {
        return (m_context && m_context->services())
            ? m_context->services()->get<janus::uikit::IHostUiService>()
            : nullptr;
    }
    bool registerCommand(const QString& id, const QString& title,
                         const QString& shortcut, ScreenshotMode mode,
                         bool hideOwnerWindow, const QString& anchor) {
        janus::plugin::Command command;
        command.id = id;
        command.title = title;
        command.anchor = anchor;
        command.shortcut = shortcut;
        command.trigger = [this, mode, hideOwnerWindow] { beginCapture(mode, hideOwnerWindow); };
        if (!m_context->commands()->registerCommand(command)) return false;
        m_commandIds.push_back(id);
        return true;
    }
    bool registerLibraryCommand() {
        janus::plugin::Command command;
        command.id = QString::fromLatin1(kLibraryCommand);
        command.title = qtTrId("截屏专栏…");
        command.anchor = QStringLiteral("main_menu/plugins/tools");
        command.trigger = [this] {
            if (m_context && m_context->eventBus()) {
                m_context->eventBus()->publish(
                    QString::fromUtf8(janus::uikit::screenshot_topics::kScreenshotLibraryOpen), {});
            }
        };
        if (!m_context->commands()->registerCommand(command)) return false;
        m_commandIds.push_back(command.id);
        return true;
    }
    bool registerPinClipboardCommand() {
        janus::plugin::Command command;
        command.id = QString::fromLatin1(kPinClipboardCommand);
        command.title = qtTrId("剪贴板贴图");
        command.shortcut = QStringLiteral("F3");
        command.anchor = QStringLiteral("main_menu/plugins/tools");
        command.trigger = [this] {
            auto* pin = janus::uikit::PinWindowManager::instance().pinFromClipboard(
                m_context ? m_context->config() : nullptr);
            if (!pin) {
                if (auto* h = hostUi())
                    h->showStatusMessage(qtTrId("剪贴板中没有可贴图的图片"), 3000);
            }
        };
        if (!m_context->commands()->registerCommand(command)) return false;
        m_commandIds.push_back(command.id);
        return true;
    }
    bool shouldArchiveToLibrary() const {
        if (!m_context) return false;
        const auto* cfg = m_context->config();
        if (cfg && !cfg->get(QStringLiteral("screenshot/library/enabled"), true).toBool())
            return false;
        const bool explicitDir = cfg
            && !cfg->get(QStringLiteral("screenshot/library/dir"), QString()).toString().trimmed().isEmpty();
        return explicitDir || (m_context->imageSources() != nullptr);
    }
    ScreenshotArchiveMetadata currentOutcomeMetadata() const {
        ScreenshotArchiveMetadata meta;
        if (m_capture) {
            const auto& out = m_capture->lastOutcome();
            meta.sourceApp = out.sourceApp;
            meta.windowTitle = out.windowTitle;
            meta.annotationJson = out.annotationJson;
            meta.ocrText = out.ocrText;
            meta.captureLatencyMs = out.captureLatencyMs;
        }
        return meta;
    }
    QImage currentRawBaseImage(const QImage& fallback) const {
        if (m_capture && !m_capture->lastOutcome().rawBaseImage.isNull())
            return m_capture->lastOutcome().rawBaseImage;
        return fallback;
    }

    void unregisterCommands() {
        if (m_context && m_context->commands())
            for (const QString& id : std::as_const(m_commandIds))
                m_context->commands()->unregisterCommand(id);
        m_commandIds.clear();
    }

    void destroyCapture() {
        if (auto* capture = m_capture.data()) {
            m_capture = nullptr;
            delete capture;
        }
    }

    void destroyStoreTask() {
        if (!m_storeWatcher) return;
        auto* watcher = m_storeWatcher.data();
        m_storeWatcher = nullptr;
        if (m_activeStoreHandoffId != 0) {
            janus::uikit::ScreenshotPostPipeline::discardWorkbenchHandoff(m_activeStoreHandoffId);
            m_activeStoreHandoffId = 0;
        }
        watcher->disconnect();
        watcher->future().waitForFinished();
        if (!m_storeResultConsumed && watcher->future().isFinished()) {
            try {
                const StoreResult result = watcher->result();
                if (!result.path.isEmpty()) QFile::remove(result.path);
            } catch (...) {
            }
        }
        m_storeResultConsumed = false;
        delete watcher;
    }

    void cancelPendingAnnotation() {
        if (m_context && m_context->eventBus()) {
            if (m_openedSubscription)
                m_context->eventBus()->unsubscribe(m_openedSubscription);
            if (m_errorSubscription)
                m_context->eventBus()->unsubscribe(m_errorSubscription);
        }
        m_openedSubscription = 0;
        m_errorSubscription = 0;
        m_pendingAnnotationPath.clear();
        if (m_annotationTimeout) {
            delete m_annotationTimeout;
            m_annotationTimeout = nullptr;
        }
    }

    void armAnnotationWorkbench(const QString& path, QWidget* owner) {
        cancelPendingAnnotation();
        if (!m_context || !m_context->eventBus()) return;
        m_pendingAnnotationPath = QDir::cleanPath(path);
        QPointer<QWidget> guardedOwner(owner);
        m_openedSubscription = m_context->eventBus()->subscribe(
            QString::fromUtf8(janus::core::topics::kDocumentOpened),
            [this, guardedOwner](const QVariantMap& payload) {
                if (!m_context || m_pendingAnnotationPath.isEmpty()) return;
                const QString opened =
                    QDir::cleanPath(payload.value(QStringLiteral("path")).toString());
                if (opened != m_pendingAnnotationPath) return;

                // MainWindow also receives document.opened through a queued
                // bridge. Queue the command through MainWindow's meta-object so
                // it observes the newly installed screenshot. The delayed call
                // is implemented entirely by janus-ui/Qt and therefore carries
                // no functor code from this plugin DLL across an unload.
                cancelPendingAnnotation();
                if (guardedOwner) {
                    if (auto* host = hostUi())
                        host->queuePluginCommand(QString::fromLatin1(kAnnotationCommand));
                }
            });
        m_errorSubscription = m_context->eventBus()->subscribe(
            QString::fromUtf8(janus::core::topics::kDocumentError),
            [this](const QVariantMap& payload) {
                if (m_pendingAnnotationPath.isEmpty()) return;
                const QString failed =
                    QDir::cleanPath(payload.value(QStringLiteral("path")).toString());
                if (failed == m_pendingAnnotationPath) {
                    cancelPendingAnnotation();
                    janus::uikit::ScreenshotPostPipeline::discardWorkbenchHandoffForPath(failed);
                    QFile::remove(failed);   // failed temp capture has no consumer
                }
            });

        // Parentless but explicitly owned: it must survive an owner window being
        // closed, while plugin shutdown still deletes it synchronously.
        auto* timeout = new QTimer;
        m_annotationTimeout = timeout;
        m_annotationTimeout->setSingleShot(true);
        QObject::connect(timeout, &QTimer::timeout, timeout, [this, timeout] {
            if (m_annotationTimeout != timeout) return;
            if (m_context && m_context->eventBus()) {
                if (m_openedSubscription)
                    m_context->eventBus()->unsubscribe(m_openedSubscription);
                if (m_errorSubscription)
                    m_context->eventBus()->unsubscribe(m_errorSubscription);
            }
            m_openedSubscription = 0;
            m_errorSubscription = 0;
            m_pendingAnnotationPath.clear();
            // Do not delete a QTimer while it is handling its own timer event.
            // Disconnect plugin code immediately, retain the QPointer until Qt
            // processes deleteLater, and let shutdown reap it synchronously if
            // an unload happens first.
            timeout->disconnect();
            timeout->deleteLater();
        });
        m_annotationTimeout->start(15000);
    }

    void beginCapture(ScreenshotMode mode, bool hideOwnerWindow = true) {
        if (!m_context) return;
        auto* host = hostUi();
        QWidget* owner = host ? host->hostWindow() : nullptr;
        if (!owner) {
            QMessageBox::warning(nullptr, qtTrId("截图失败"),
                                 qtTrId("找不到可用的主窗口"));
            return;
        }
        if (m_storeWatcher) {
            // B4-08 busy:画布底部轻提示;宿主没有这个钩子时退回消息框。
            if (!host->showCaptureBusy())
                QMessageBox::information(owner, qtTrId("正在处理截图"),
                                         qtTrId("上一张截图正在保存，请稍候。"));
            return;
        }

        if (!m_capture || m_capture->owner() != owner) {
            destroyCapture();
            auto* capture = new ScreenshotSession(owner);
            m_capture = capture;
            // B4-01 选区工具条:「复制/Enter/双击」只进剪贴板(+后台入库截屏专栏);「在看图器中打开」打开主窗不弹二次弹窗;
            // 「保存…」另存到用户选的位置;FullScreen 默认 Annotate 进入工作台。
            QObject::connect(capture, &ScreenshotSession::captureRequested, owner,
                             [this, owner](const QImage& image, ScreenshotAction action) {
                                 if (action == ScreenshotAction::Annotate) {
                                     importCapture(owner, image, /*autoLaunchAnnotationWorkbench=*/true);
                                     return;
                                 }
                                 const QImage rawBase = currentRawBaseImage(image);
                                 const ScreenshotArchiveMetadata meta = currentOutcomeMetadata();
                                 if (action == ScreenshotAction::Copy) {
                                     janus::uikit::PngClipboardExporter::copyRgbaImageToClipboard(image);
                                     if (m_postPipeline && shouldArchiveToLibrary()) {
                                         m_postPipeline->submit(rawBase, image, meta,
                                                                /*copyToClipboard=*/false,
                                                                /*archiveToLibrary=*/true);
                                     }
                                     if (auto* h = hostUi())
                                         h->showStatusMessage(qtTrId("截图已复制到剪贴板"), 3000);
                                 } else if (action == ScreenshotAction::Pin) {
                                     janus::uikit::PngClipboardExporter::copyRgbaImageToClipboard(image);
                                     janus::uikit::VectorAnnotationDoc doc;
                                     if (!meta.annotationJson.trimmed().isEmpty())
                                         doc.fromJson(meta.annotationJson);
                                     QPoint topLeft(INT_MIN, INT_MIN);
                                     if (m_capture && !m_capture->lastOutcome().selectionGlobalRect.isEmpty())
                                         topLeft = m_capture->lastOutcome().selectionGlobalRect.topLeft();
                                     QPointer<janus::uikit::PinWindow> pin =
                                         janus::uikit::PinWindowManager::instance().pinImage(
                                             rawBase, doc, topLeft,
                                             m_context ? m_context->config() : nullptr);
                                     if (m_postPipeline && shouldArchiveToLibrary()) {
                                         const QString libRoot = janus::core::ScreenshotLibraryStore::defaultLibraryRootDir(
                                             m_context ? m_context->config() : nullptr);
                                         const QString dbPath = janus::core::ScreenshotLibraryStore::defaultDatabasePath(libRoot);
                                         struct PendingPinArchiveState {
                                             QPointer<janus::uikit::PinWindow> pin;
                                             QString latestJson;
                                             QImage  latestComposited;
                                             bool    modifiedBeforeArchive = false;
                                         };
                                         auto state = std::make_shared<PendingPinArchiveState>();
                                         state->pin = pin;
                                         if (pin) {
                                             const auto captureLatest = [state] {
                                                 if (!state->pin || state->pin->libraryRecordId() != 0)
                                                     return;
                                                 state->modifiedBeforeArchive = true;
                                                 state->latestJson = state->pin->annotationDoc().isEmpty()
                                                     ? QString{}
                                                     : state->pin->annotationDoc().toJson();
                                                 state->latestComposited = state->pin->compositedImage();
                                             };
                                             QObject::connect(pin.data(), &janus::uikit::PinWindow::annotationsModified,
                                                              m_postPipeline.get(), captureLatest);
                                             QObject::connect(pin.data(), &janus::uikit::PinWindow::pinClosing,
                                                              m_postPipeline.get(), [captureLatest](janus::uikit::PinWindow*) {
                                                                  captureLatest();
                                                              });
                                         }
                                         const quint64 expectedJobId = m_postPipeline->submit(
                                             rawBase, image, meta,
                                             /*copyToClipboard=*/false,
                                             /*archiveToLibrary=*/true);
                                         if (expectedJobId > 0) {
                                             auto conn = std::make_shared<QMetaObject::Connection>();
                                             *conn = QObject::connect(
                                                 m_postPipeline.get(),
                                                 &janus::uikit::ScreenshotPostPipeline::jobArchived,
                                                 m_postPipeline.get(),
                                                 [conn, expectedJobId, state, dbPath, libRoot](
                                                     quint64 jobId,
                                                     const janus::core::ScreenshotRecord& rec,
                                                     bool) {
                                                     if (jobId != expectedJobId)
                                                         return;
                                                     QObject::disconnect(*conn);
                                                     if (state->pin) {
                                                         if (state->pin->libraryRecordId() == 0)
                                                             state->pin->setLibraryBinding(rec.id, rec.origPath, dbPath, libRoot);
                                                         if (state->modifiedBeforeArchive)
                                                             state->pin->persistAnnotationsToLibrary();
                                                     } else if (state->modifiedBeforeArchive) {
                                                         janus::core::ScreenshotLibraryStore store(dbPath);
                                                         if (store.open()) {
                                                             const QString stem = QFileInfo(rec.origPath).completeBaseName();
                                                             const QString thumb = janus::uikit::ScreenshotPostPipeline::generateThumbnailFile(
                                                                 state->latestComposited, libRoot, stem);
                                                             store.updateAnnotation(rec.id, state->latestJson, thumb);
                                                         }
                                                     }
                                                 });
                                         }
                                     }
                                 } else if (action == ScreenshotAction::OpenInViewer) {
                                     importCapture(owner, image, /*autoLaunchAnnotationWorkbench=*/false);
                                 } else {
                                     if (m_postPipeline && shouldArchiveToLibrary()) {
                                         m_postPipeline->submit(rawBase, image, meta,
                                                                /*copyToClipboard=*/false,
                                                                /*archiveToLibrary=*/true);
                                     }
                                     saveCaptureAs(owner, image);
                                 }
                             });
            QObject::connect(capture, &ScreenshotSession::failed, owner,
                             [owner](const QString& message) {
                                 QMessageBox::warning(owner, qtTrId("截图失败"),
                                                      message);
                             });
            QObject::connect(capture, &ScreenshotSession::cancelNotice, owner,
                             [this](const QString& message) {
                                 if (auto* h = hostUi())
                                     h->showStatusMessage(message, 5000);
                             });
        }

        ScreenshotCaptureOptions opts;
        opts.mode = mode;
        opts.hideOwnerWindow = hideOwnerWindow;
        opts.configStore = m_context->config();
        opts.services = m_context->services();
        if (const auto* cfg = m_context->config()) {
            opts.windowIncludeShadow =
                cfg->get(QStringLiteral("screenshot/windowShadow"), true).toBool();
        }
        m_capture->beginWithOptions(opts);
    }

    void saveCaptureAs(QWidget* owner, const QImage& image) {
        if (image.isNull()) return;
        const QString name = qtTrId("截图 %1.png").arg(
            QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hhmmss")));
        const QString path = QFileDialog::getSaveFileName(
            owner, qtTrId("保存截图"),
            QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation))
                .absoluteFilePath(name),
            qtTrId("PNG 图片 (*.png);;JPEG 图片 (*.jpg *.jpeg)"));
        if (path.isEmpty()) return;
        // 大图压缩放到工作线程(共享重活配额),界面不卡。
        auto* watcher = new QFutureWatcher<bool>(owner);
        QPointer<QWidget> guardedOwner(owner);
        janus::core::ICoreContext* ctx = m_context;
        QObject::connect(watcher, &QFutureWatcher<bool>::finished, watcher,
                         [watcher, guardedOwner, ctx, path] {
            const bool ok = watcher->result();
            watcher->deleteLater();
            if (!guardedOwner) return;
            if (ok) {
                if (ctx && ctx->services())
                    if (auto* h = ctx->services()->get<janus::uikit::IHostUiService>())
                        h->showStatusMessage(
                            qtTrId("截图已保存：%1").arg(QDir::toNativeSeparators(path)), 5000);
            } else {
                QMessageBox::warning(guardedOwner, qtTrId("截图失败"),
                                     qtTrId("无法保存文件：%1").arg(QDir::toNativeSeparators(path)));
            }
        });
        watcher->setFuture(QtConcurrent::run([image, path] {
            janus::base::HeavyWorkPermit permit;
            const QString suffix = QFileInfo(path).suffix().toLower();
            const bool jpeg = suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg");
            return image.save(path, jpeg ? "JPG" : "PNG", jpeg ? 92 : -1);
        }));
    }

    void importCapture(QWidget* owner, const QImage& image,
                       bool autoLaunchAnnotationWorkbench = true) {
        if (!m_context || image.isNull()) return;
        // Clipboard feedback is immediate. PNG compression can be expensive at
        // 4K/8K, so persist it under the shared process heavy-work budget rather
        // than freezing the GUI before the document pipeline can start.
        janus::uikit::PngClipboardExporter::copyRgbaImageToClipboard(image);
        const QImage rawBase = currentRawBaseImage(image);
        const ScreenshotArchiveMetadata meta = currentOutcomeMetadata();
        QString libRoot;
        QString dbPath;
        quint64 archiveJobId = 0;
        if (m_postPipeline && shouldArchiveToLibrary()) {
            libRoot = janus::core::ScreenshotLibraryStore::defaultLibraryRootDir(
                m_context ? m_context->config() : nullptr);
            dbPath = janus::core::ScreenshotLibraryStore::defaultDatabasePath(libRoot);
            archiveJobId = m_postPipeline->submit(rawBase, image, meta,
                                                  /*copyToClipboard=*/false,
                                                  /*archiveToLibrary=*/true);
        }
        quint64 handoffId = 0;
        if (!meta.annotationJson.trimmed().isEmpty() || archiveJobId > 0) {
            handoffId = janus::uikit::ScreenshotPostPipeline::createWorkbenchHandoff(
                rawBase, image, meta.annotationJson, archiveJobId, libRoot, dbPath);
        }
        auto* watcher = new QFutureWatcher<StoreResult>;
        m_storeWatcher = watcher;
        m_activeStoreHandoffId = handoffId;
        m_storeResultConsumed = false;
        QPointer<QWidget> guardedOwner(owner);
        QObject::connect(watcher, &QFutureWatcher<StoreResult>::finished, watcher,
                         [this, watcher, guardedOwner, handoffId, autoLaunchAnnotationWorkbench] {
            if (m_storeWatcher != watcher) return;
            StoreResult result;
            try {
                result = watcher->result();
            } catch (...) {
                result.error = qtTrId("保存截图时发生未知错误");
            }
            m_storeResultConsumed = true;
            m_activeStoreHandoffId = 0;
            watcher->disconnect();
            watcher->deleteLater();
            if (!guardedOwner || !m_context) {
                if (handoffId != 0)
                    janus::uikit::ScreenshotPostPipeline::discardWorkbenchHandoff(handoffId);
                if (!result.path.isEmpty()) QFile::remove(result.path);
                return;
            }
            if (result.path.isEmpty()) {
                if (handoffId != 0)
                    janus::uikit::ScreenshotPostPipeline::discardWorkbenchHandoff(handoffId);
                QMessageBox::warning(guardedOwner, qtTrId("截图失败"),
                                     result.error);
                return;
            }
            if (handoffId != 0) {
                janus::uikit::ScreenshotPostPipeline::bindWorkbenchHandoffPath(
                    handoffId, result.path);
            }
            openStoredCapture(guardedOwner, result.path, autoLaunchAnnotationWorkbench);
        });
        watcher->setFuture(QtConcurrent::run([image] {
            janus::base::HeavyWorkPermit permit;
            StoreResult result;
            try {
                result.path = storeCapture(image, &result.error);
            } catch (...) {
                result.error = qtTrId("保存截图时发生未知错误");
            }
            return result;
        }));
    }

    void openStoredCapture(QWidget* owner, const QString& path,
                           bool autoLaunchAnnotationWorkbench = true) {
        // The temp PNG gives the regular document/navigation pipeline a stable
        // path and therefore save/edit/undo support.
        auto* document = m_context->document();
        const quint64 revision = document ? document->stateRevision() : 0;
        QPointer<QWidget> guardedOwner(owner);
        auto* guard = m_context->services()
            ? m_context->services()->get<janus::uikit::IDocumentChangeUiService>() : nullptr;
        const bool mayLeave = !guard || guard->confirmDocumentChangeTo(QFileInfo(path).fileName());
        if (!mayLeave || !guardedOwner
            || (document && document->stateRevision() != revision)) {
            // Cancelling the switch keeps both the captured PNG and clipboard.
            // Do not report this as a capture failure or delete its output.
            if (auto* host = hostUi(); host && guardedOwner) {
                host->showStatusMessage(
                    qtTrId("截图已保留，未切换当前图片：%1")
                        .arg(QDir::toNativeSeparators(path)), 10000);
                // B4-08 kept:画布底部给「打开截图 / 复制路径」。
                host->showKeptCapture(path);
            }
            return;
        }
        if (m_context->navigator()) m_context->navigator()->setCurrent(path);
        if (autoLaunchAnnotationWorkbench)
            armAnnotationWorkbench(path, owner);
        else
            cancelPendingAnnotation();
        if (!document || !document->open(path)) {
            cancelPendingAnnotation();
            janus::uikit::ScreenshotPostPipeline::discardWorkbenchHandoffForPath(path);
            QFile::remove(path);
            QMessageBox::warning(owner, qtTrId("截图失败"),
                                 qtTrId("无法在 JanusPic 中打开截图"));
            return;
        }
        janus::uikit::ScreenshotPostPipeline::markWorkbenchHandoffOpened(path);
        if (!autoLaunchAnnotationWorkbench && guardedOwner) {
            if (guardedOwner->isMinimized())
                guardedOwner->setWindowState(guardedOwner->windowState() & ~Qt::WindowMinimized);
            guardedOwner->show();
            guardedOwner->raise();
            guardedOwner->activateWindow();
            if (auto* host = hostUi())
                host->showStatusMessage(qtTrId("已在看图器中打开截图"), 3000);
        }
    }

    void subscribeHandoffReaperEvents() {
        unsubscribeHandoffReaperEvents();
        if (!m_context || !m_context->eventBus()) return;
        m_reaperOpenedSubscription = m_context->eventBus()->subscribe(
            QString::fromUtf8(janus::core::topics::kDocumentOpened),
            [this](const QVariantMap&) { reapInactiveHandoffs(); });
        m_reaperClosedSubscription = m_context->eventBus()->subscribe(
            QString::fromUtf8(janus::core::topics::kDocumentClosed),
            [this](const QVariantMap&) { reapInactiveHandoffs(); });
    }

    void unsubscribeHandoffReaperEvents() {
        if (m_context && m_context->eventBus()) {
            if (m_reaperOpenedSubscription)
                m_context->eventBus()->unsubscribe(m_reaperOpenedSubscription);
            if (m_reaperClosedSubscription)
                m_context->eventBus()->unsubscribe(m_reaperClosedSubscription);
        }
        m_reaperOpenedSubscription = 0;
        m_reaperClosedSubscription = 0;
    }

    void reapInactiveHandoffs() {
        if (!m_context) return;
        const auto* doc = m_context->document();
        const QString activePath = (doc && doc->isOpen()) ? doc->currentPath() : QString{};
        janus::uikit::ScreenshotPostPipeline::reapSettledWorkbenchHandoffs(
            activePath, m_pendingAnnotationPath);
    }

    janus::core::ICoreContext* m_context = nullptr;
    QStringList m_commandIds;
    QPointer<ScreenshotSession> m_capture;
    QPointer<QFutureWatcher<StoreResult>> m_storeWatcher;
    quint64 m_activeStoreHandoffId = 0;
    bool m_storeResultConsumed = false;
    janus::plugin::IEventBus::SubscriptionId m_openedSubscription = 0;
    janus::plugin::IEventBus::SubscriptionId m_errorSubscription = 0;
    janus::plugin::IEventBus::SubscriptionId m_reaperOpenedSubscription = 0;
    janus::plugin::IEventBus::SubscriptionId m_reaperClosedSubscription = 0;
    QString m_pendingAnnotationPath;
    QPointer<QTimer> m_annotationTimeout;
    std::unique_ptr<janus::uikit::ScreenshotPostPipeline> m_postPipeline;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ScreenshotPlugin)
