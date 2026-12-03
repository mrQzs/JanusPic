#include "MainWindowImpl.h"
#include "janus/uikit/ICanvasViewportService.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/IThumbnailStripUiService.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDocumentPixelStorage.h"
#include "janus/core/ExactImageBackingProof.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/ServiceLocator.h"
#include "ImageView.h"
#include "PixelResidencyController.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QFile>
#include <QFileSystemWatcher>
#include <QPushButton>
#include <QScreen>
#include <QHash>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>

namespace janus::ui {
using namespace janus::uikit;
namespace {
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override { return values.value(key, fallback); }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};
QImage pixels(Qt::GlobalColor color) {
    QImage image(64, 48, QImage::Format_RGBA64);
    image.fill(color);
    // Non-8-bit channel values catch accidental display/preview round trips.
    image.setPixelColor(1, 1, QColor::fromRgba64(12345, 23456, 34567, 45678));
    image.setColorSpace(QColorSpace::SRgb);
    image.setDotsPerMeterX(4724);
    image.setText(QStringLiteral("caption"), QStringLiteral("exact edited pixels"));
    return image;
}
struct Env {
    QTemporaryDir temp;
    Config cfg;
    core::CoreContext ctx{&base::Logger::instance(), &cfg};
    std::unique_ptr<MainWindow> window;
    IImageEditUiService* edit = nullptr;
    QString path;
    explicit Env(bool gpuCanvas = false) {
        cfg.set(QStringLiteral("perf/gpuCanvas"), gpuCanvas);
        ctx.registerBuiltinImageSources();
        window = std::make_unique<MainWindow>(&ctx);
        edit = ctx.services()->get<IImageEditUiService>();
        path = temp.filePath(QStringLiteral("source.png"));
        if (!pixels(Qt::blue).save(path)) qFatal("Could not create source fixture");
        ctx.document()->open(path);
    }
};
}

class MainWindowPixelStorageTest final : public QObject {
    Q_OBJECT
    static core::EditorSession& editor(Env& e) { return *e.window->d->m_editorSession; }
    static bool ready(Env& e) {
        const bool ok = QTest::qWaitFor([&] {
            return editor(e).recoverableSnapshot(e.ctx.document()->stateRevision()).isValid();
        }, 5000);
        // These tests isolate explicit output/storage operations from directory
        // navigation policy when the accepted source file is later deleted.
        if (ok && e.window->d->m_dirWatcher)
            e.window->d->m_dirWatcher->removePaths(e.window->d->m_dirWatcher->directories());
        return ok;
    }
    static bool spill(Env& e, quint64 id) {
        auto& session = editor(e);
        const auto revision = e.ctx.document()->stateRevision();
        const auto created = session.prepareBacking(id, revision).createBacking();
        if (!created.succeeded() || !session.attachBacking(created, revision)) return false;
        const bool released = session.releaseCpu(session.prepareCpuRelease(id, revision), revision);
        e.window->d->refreshUndoActions();
        return released;
    }
    static void cancelNextRestore(MainWindow* window, bool* canceled) {
        QTimer::singleShot(0, window, [window, canceled] {
            auto* progress = window->findChild<QDialog*>(QStringLiteral("exactPixelRestoreProgress"));
            if (!progress) return;
            auto* button = progress->findChild<QPushButton*>();
            if (!button) return;
            *canceled = true;
            button->click();
        });
    }
    static bool showNative(Env& e) {
        auto* window = e.window.get();
        window->setWindowFlag(Qt::WindowStaysOnTopHint);
        const QRect available = window->screen()->availableGeometry();
        window->resize(QSize(800, 600).boundedTo(available.size()));
        window->move(available.center() - QPoint(window->width() / 2, window->height() / 2));
        window->show(); window->raise(); window->activateWindow();
        return QTest::qWaitForWindowExposed(window);
    }
private slots:
    void automaticResidencyRequiresConfiguredNativeCanvas() {
        Env e; QVERIFY(ready(e));
        e.window->d->configurePixelResidency(1, 0);
        QSignalSpy finished(e.window->d->m_pixelResidency, &PixelResidencyController::attemptFinished);
        e.window->show();
        QTest::qWait(80);
        QVERIFY(!e.window->d->m_view->rhiCanvasEnabled());
        QVERIFY(!e.window->d->m_pixelResidency->busy());
        QCOMPARE(finished.size(), 0);
        QVERIFY(editor(e).storageStats().currentResident);
        QVERIFY(dynamic_cast<core::IDocumentPixelStorage*>(e.ctx.document())->pixelStorageState().fullImageResident);
        // Regression guard: updatePixelResidency() must actually execute setEnabled(false)
        // rather than calling QWidget::update(), canceling any pending idle timer.
        e.window->d->m_pixelResidency->setEnabled(true);
        QVERIFY(e.window->d->m_pixelResidency->busy());
        e.window->d->updatePixelResidency();
        QVERIFY(!e.window->d->m_pixelResidency->busy());
    }
    void nativeAutomaticResidencyRestoresOutputsAndReusesUndoBacking() {
        if (!qEnvironmentVariableIsSet("JANUS_TEST_NATIVE_RHI")
            || QGuiApplication::platformName() != QStringLiteral("windows"))
            QSKIP("Native Windows RHI integration is exercised in the separate D3D11 CTest.");
        Env e(true); QVERIFY(ready(e));
        QVERIFY(e.window->d->m_view->rhiCanvasEnabled());
        // Injection precedes the first presentation/attempt and keeps the real
        // backend/config gate. Production options remain 64 MiB and 600 ms.
        e.window->d->configurePixelResidency(1, 20);
        auto* storage = dynamic_cast<core::IDocumentPixelStorage*>(e.ctx.document());
        QVERIFY(storage);
        const QImage original = e.edit->captureSnapshot().image;
        const auto openedVersion = editor(e).version();
        const auto documentRevision = e.ctx.document()->stateRevision();
        QVERIFY(showNative(e));
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);
        QVERIFY(!storage->pixelStorageState().fullImageResident);
        QVERIFY(e.window->d->m_view->currentSourceImage().isNull());
        const auto originalBacking = editor(e).recoverableSnapshot(documentRevision).backing;
        QVERIFY(originalBacking);
        QCOMPARE(editor(e).version(), openedVersion);
        QCOMPARE(e.ctx.document()->stateRevision(), documentRevision);
        QVERIFY(!editor(e).isModified());
        QVERIFY(QFile::remove(e.path));
        QCOMPARE(e.edit->captureSnapshot().image, original);
        QVERIFY(!editor(e).storageStats().currentResident);

        const QImage edited = pixels(Qt::red);
        QVERIFY(e.edit->applyImage(edited));
        const auto editedVersion = editor(e).version();
        QVERIFY(editor(e).isModified());
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);
        const auto editedBacking = editor(e).recoverableSnapshot(documentRevision).backing;
        QVERIFY(editedBacking && editedBacking != originalBacking);
        QCOMPARE(editor(e).version(), editedVersion);
        const auto output = e.edit->captureSnapshot();
        QCOMPARE(output.image, edited);
        QCOMPARE(output.image.format(), edited.format());
        QCOMPARE(output.image.colorSpace(), edited.colorSpace());
        e.window->onCopyImage();
        QCOMPARE(QGuiApplication::clipboard()->image().pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(!editor(e).storageStats().currentResident);

        QVERIFY(e.edit->undo());
        const auto undoVersion = editor(e).version();
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);
        QCOMPARE(editor(e).recoverableSnapshot(documentRevision).backing, originalBacking);
        QCOMPARE(editor(e).version(), undoVersion);
        QCOMPARE(e.edit->captureSnapshot().image, original);
        QVERIFY(!editor(e).isModified());
        QVERIFY(e.edit->redo());
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);
        QCOMPARE(editor(e).recoverableSnapshot(documentRevision).backing, editedBacking);
        QVERIFY(editor(e).isModified());
        const QString outputDirectory = e.temp.filePath(QStringLiteral("output"));
        QVERIFY(QDir().mkpath(outputDirectory));
        e.cfg.set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("custom"));
        e.cfg.set(QStringLiteral("ui/quickSaveDirPath"), outputDirectory);
        e.cfg.set(QStringLiteral("ui/general/confirmOverwrite"), false);
        const auto beforeSave = editor(e).version();
        e.window->onQuickSaveTo(QStringLiteral("png"));
        const QImage saved(QDir(outputDirectory).filePath(QStringLiteral("source.png")));
        QCOMPARE(saved.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(saved.pixelColor(1, 1).rgba64(), edited.pixelColor(1, 1).rgba64());
        QVERIFY(!editor(e).isModified());
        QVERIFY(!editor(e).storageStats().currentResident);
        QCOMPARE(editor(e).version(), beforeSave);
        QCOMPARE(e.ctx.document()->stateRevision(), documentRevision);
    }
    void nativeResidencyResumesAfterCropModalCompareAndShow() {
        if (!qEnvironmentVariableIsSet("JANUS_TEST_NATIVE_RHI")
            || QGuiApplication::platformName() != QStringLiteral("windows"))
            QSKIP("Native Windows RHI integration is exercised in the separate D3D11 CTest.");
        Env e(true); QVERIFY(ready(e));
        QVERIFY(e.window->d->m_view->rhiCanvasEnabled());
        e.window->d->configurePixelResidency(1, 20);
        bool cropCanceled = false;
        QVERIFY(e.edit->beginRegionSelection(0, [&](const QRect& rect) { cropCanceled = rect.isEmpty(); }));
        QVERIFY(showNative(e));
        QTest::qWait(100);
        QVERIFY(editor(e).storageStats().currentResident);
        QVERIFY(!e.window->d->m_pixelResidency->busy());
        e.window->d->m_view->cancelCropSelection();
        QVERIFY(cropCanceled);
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);

        QDialog modal(e.window.get());
        modal.setWindowModality(Qt::WindowModal);
        modal.show();
        QVERIFY(QTest::qWaitForWindowExposed(&modal));
        QVERIFY(e.edit->applyImage(pixels(Qt::red)));
        QTest::qWait(100);
        QVERIFY(editor(e).storageStats().currentResident);
        QVERIFY(!e.window->d->m_pixelResidency->busy());
        modal.hide();
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);

        QVERIFY(e.edit->applyImage(pixels(Qt::green)));
        e.window->d->m_beforeAfterAct->setChecked(true);
        QVERIFY(e.window->d->m_view->compareEnabled());
        QTest::qWait(100);
        QVERIFY(editor(e).storageStats().currentResident);
        QVERIFY(!e.window->d->m_pixelResidency->busy());
        e.window->d->m_beforeAfterAct->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);

        e.window->hide();
        QVERIFY(e.edit->applyImage(pixels(Qt::yellow)));
        QTest::qWait(100);
        QVERIFY(editor(e).storageStats().currentResident);
        QVERIFY(!e.window->d->m_pixelResidency->busy());
        QVERIFY(showNative(e));
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);
        QVERIFY(!e.window->d->m_editorSourceChanging);
        QVERIFY(!e.window->d->m_saveInProgress);

        QVERIFY(e.edit->applyImage(pixels(Qt::magenta)));
        bool promptCanceled = false;
        QTimer::singleShot(0, e.window.get(), [&] {
            if (auto* cancel = e.window->findChild<QPushButton*>(QStringLiteral("cancelLeaveEditedImage"))) {
                promptCanceled = true;
                cancel->click();
            }
        });
        QVERIFY(!e.window->d->confirmLeaveEditedImage());
        QVERIFY(promptCanceled);
        QVERIFY(!e.window->d->m_editPromptActive);
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);

        QVERIFY(e.edit->applyImage(pixels(Qt::cyan)));
        const QString outputDirectory = e.temp.filePath(QStringLiteral("guard-save"));
        QVERIFY(QDir().mkpath(outputDirectory));
        e.cfg.set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("custom"));
        e.cfg.set(QStringLiteral("ui/quickSaveDirPath"), outputDirectory);
        e.cfg.set(QStringLiteral("ui/general/confirmOverwrite"), false);
        e.window->onQuickSaveTo(QStringLiteral("png"));
        QVERIFY(!e.window->d->m_saveInProgress);
        QVERIFY(!editor(e).isModified());
        QTRY_VERIFY_WITH_TIMEOUT(!editor(e).storageStats().currentResident, 15000);
        QCOMPARE(QImage(QDir(outputDirectory).filePath(QStringLiteral("source.png"))).pixelColor(0, 0), QColor(Qt::cyan));
    }
    void nativeWindowDestructionCancelsQueuedResidency() {
        if (!qEnvironmentVariableIsSet("JANUS_TEST_NATIVE_RHI")
            || QGuiApplication::platformName() != QStringLiteral("windows"))
            QSKIP("Native Windows RHI integration is exercised in the separate D3D11 CTest.");
        Env e(true); QVERIFY(ready(e));
        QVERIFY(e.window->d->m_view->rhiCanvasEnabled());
        e.window->d->configurePixelResidency(1, 20);
        QVERIFY(showNative(e));
        QVERIFY(e.edit->applyImage(pixels(Qt::red)));
        QPointer<PixelResidencyController> controller(e.window->d->m_pixelResidency);
        e.window.reset();
        QVERIFY(controller.isNull());
        QTest::qWait(100);
        QVERIFY(e.ctx.document()->isOpen());
    }
    void editedSnapshotCopyAndSaveUseTransientExactPixels() {
        Env e; QVERIFY(ready(e));
        const QImage edited = pixels(Qt::red);
        QVERIFY(e.edit->applyImage(edited));
        auto& session = editor(e);
        QVERIFY(spill(e, session.storageStats().currentStateId));
        const auto version = session.version();
        const auto state = session.storageStats();
        QVERIFY(QFile::remove(e.path));
        const auto snapshot = e.edit->captureSnapshot();
        QVERIFY(snapshot.isValid());
        QCOMPARE(snapshot.image, edited);
        QCOMPARE(snapshot.image.format(), edited.format());
        QCOMPARE(snapshot.image.colorSpace(), edited.colorSpace());
        QCOMPARE(snapshot.image.text(QStringLiteral("caption")), edited.text(QStringLiteral("caption")));
        QCOMPARE(snapshot.version, version);
        QVERIFY(session.isModified());
        QVERIFY(!session.storageStats().currentResident);
        QVERIFY(e.window->d->m_undoAct->isEnabled());

        e.window->onCopyImage();
        const QImage copied = QGuiApplication::clipboard()->image();
        QCOMPARE(copied.size(), edited.size());
        QCOMPARE(copied.pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(!session.storageStats().currentResident);
        QCOMPARE(session.version(), version);
        QCOMPARE(session.storageStats().currentStateId, state.currentStateId);

        const QString output = e.temp.filePath(QStringLiteral("output"));
        QVERIFY(QDir().mkpath(output));
        e.cfg.set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("custom"));
        e.cfg.set(QStringLiteral("ui/quickSaveDirPath"), output);
        e.cfg.set(QStringLiteral("ui/general/confirmOverwrite"), false);
        e.window->onQuickSaveTo(QStringLiteral("png"));
        const QImage saved(QDir(output).filePath(QStringLiteral("source.png")));
        QCOMPARE(saved.size(), edited.size());
        QCOMPARE(saved.pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(!session.isModified());
        QVERIFY(!session.storageStats().currentResident);
        QCOMPARE(session.version(), version);
        QVERIFY(session.canUndo());
    }
    void canceledRestoreAndHistoryMoveDoNotChangeState() {
        Env e; QVERIFY(ready(e));
        const auto original = editor(e).storageStats().currentStateId;
        QVERIFY(e.edit->applyImage(pixels(Qt::red)));
        QVERIFY(spill(e, original));
        QVERIFY(spill(e, editor(e).storageStats().currentStateId));
        const auto version = editor(e).version();
        const auto current = editor(e).storageStats().currentStateId;
        bool canceled = false;
        cancelNextRestore(e.window.get(), &canceled);
        QVERIFY(!e.edit->captureSnapshot().isValid());
        QVERIFY(canceled);
        QCOMPARE(editor(e).version(), version);
        QVERIFY(!editor(e).storageStats().currentResident);
        canceled = false;
        cancelNextRestore(e.window.get(), &canceled);
        QVERIFY(!e.edit->undo());
        QVERIFY(canceled);
        QCOMPARE(editor(e).version(), version);
        QCOMPARE(editor(e).storageStats().currentStateId, current);
        QVERIFY(editor(e).isModified());
        QVERIFY(e.edit->undo());
        QVERIFY(!editor(e).isModified());
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::blue));
        QVERIFY(e.edit->redo());
        QVERIFY(editor(e).isModified());
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
    }
    void navigationInvalidatesAnOutstandingRestore() {
        Env e; QVERIFY(ready(e));
        QVERIFY(spill(e, editor(e).storageStats().currentStateId));
        const auto version = editor(e).version();
        QTimer::singleShot(0, e.window.get(), [&] { e.ctx.document()->close(); });
        const auto result = e.window->ensureFullCurrentImage();
        QVERIFY(!result.fullAvailable);
        QVERIFY(result.image.isNull());
        QVERIFY(!e.edit->isCurrent(version));
        QTRY_COMPARE(editor(e).state(), core::EditorSession::State::Closed);
    }
    void destroyedWindowCannotAcceptOrResetMemberGuards_data() {
        QTest::addColumn<QString>("operation");
        QTest::newRow("plugin snapshot") << QStringLiteral("snapshot");
        QTest::newRow("oriented output") << QStringLiteral("oriented");
        QTest::newRow("quick save guard") << QStringLiteral("save");
    }
    void destroyedWindowCannotAcceptOrResetMemberGuards() {
        QFETCH(QString, operation);
        Env e; QVERIFY(ready(e));
        QVERIFY(spill(e, editor(e).storageStats().currentStateId));
        QPointer<MainWindow> guard(e.window.get());
        QTimer::singleShot(0, e.window.get(), [&] { e.window.reset(); });
        if (operation == QLatin1String("snapshot")) QVERIFY(!e.edit->captureSnapshot().isValid());
        else if (operation == QLatin1String("oriented")) QVERIFY(!e.window->ensureFullOrientedCurrentImage().fullAvailable);
        else e.window->onQuickSaveTo(QStringLiteral("png"));
        QVERIFY(!guard);
    }
    void corruptBackingDoesNotFallBackToOriginalFile() {
        Env e; QVERIFY(ready(e));
        QVERIFY(e.edit->applyImage(pixels(Qt::red)));
        QVERIFY(spill(e, editor(e).storageStats().currentStateId));
        const auto snapshot = editor(e).recoverableSnapshot(e.ctx.document()->stateRevision());
        QFile file(snapshot.backing->filePath());
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("corrupt") > 0); file.close();
        QVERIFY(!e.edit->captureSnapshot().isValid());
        QCOMPARE(editor(e).version(), snapshot.version);
        QVERIFY(editor(e).isModified());
        QVERIFY(!editor(e).storageStats().currentResident);
        QVERIFY(editor(e).canUndo());
    }
    void backedCacheReopenRestoresDeletedSourceIntoNewBaseOnly() {
        Env e; QVERIFY(ready(e));
        auto* storage = dynamic_cast<core::IDocumentPixelStorage*>(e.ctx.document());
        QVERIFY(storage);
        const QImage golden = e.ctx.document()->currentImage();
        const auto proof = core::ExactImageBackingProof::create(golden);
        QVERIFY(proof.succeeded());
        const auto docResult = storage->prepareExactBacking().acceptProof(*proof.proof);
        const auto editorResult = editor(e).prepareBacking(editor(e).storageStats().currentStateId,
            e.ctx.document()->stateRevision()).acceptProof(*proof.proof);
        QVERIFY(storage->attachExactBacking(docResult));
        QVERIFY(editor(e).attachBacking(editorResult, e.ctx.document()->stateRevision()));
        QVERIFY(storage->releaseCpuPixels(storage->prepareCpuRelease()));
        QVERIFY(editor(e).releaseCpu(editor(e).prepareCpuRelease(editor(e).storageStats().currentStateId,
            e.ctx.document()->stateRevision()), e.ctx.document()->stateRevision()));
        QVERIFY(e.ctx.document()->open(e.path));
        QVERIFY(ready(e));
        QVERIFY(!editor(e).recoverableSnapshot(e.ctx.document()->stateRevision()).fullResolution);
        QVERIFY(e.ctx.document()->currentIsDownscaled());
        const auto revision = e.ctx.document()->stateRevision();
        QVERIFY(QFile::remove(e.path));
        const auto restored = e.edit->captureSnapshot();
        QVERIFY(restored.isValid());
        QCOMPARE(restored.image, golden);
        QVERIFY(restored.fullResolution);
        QVERIFY(!editor(e).isModified());
        QVERIFY(!editor(e).canUndo());
        QCOMPARE(e.ctx.document()->stateRevision(), revision);
        QVERIFY(!storage->pixelStorageState().fullImageResident);
        QVERIFY(e.ctx.document()->currentIsDownscaled()); // Document/cache were not refilled.
    }
    void beforeAfterRestoresOriginalAndReleasesViewLeaseOnClose() {
        Env e; QVERIFY(ready(e));
        const auto original = editor(e).storageStats().currentStateId;
        QVERIFY(e.edit->applyImage(pixels(Qt::red)));
        QVERIFY(spill(e, original));
        const auto version = editor(e).version();
        QVERIFY(e.window->d->m_beforeAfterAct->isEnabled());
        bool canceled = false;
        cancelNextRestore(e.window.get(), &canceled);
        e.window->d->m_beforeAfterAct->setChecked(true);
        QVERIFY(canceled);
        QVERIFY(!e.window->d->m_beforeAfterAct->isChecked());
        QVERIFY(!e.window->d->m_view->compareEnabled());
        e.window->d->m_beforeAfterAct->setChecked(true);
        QVERIFY(e.window->d->m_view->compareEnabled());
        QCOMPARE(e.window->d->m_view->compareBeforeDisplayForTest().pixelColor(0, 0), QColor(Qt::blue));
        QVERIFY(editor(e).originalImage().isNull());
        QCOMPARE(editor(e).version(), version);
        e.window->d->m_beforeAfterAct->setChecked(false);
        QVERIFY(!e.window->d->m_view->compareEnabled());
        QVERIFY(e.window->d->m_view->compareBeforeDisplayForTest().isNull());
    }
    void orientedOutputUsesTransformCapturedBeforeRestore() {
        Env e; QVERIFY(ready(e));
        QVERIFY(spill(e, editor(e).storageStats().currentStateId));
        e.window->d->m_view->rotateRight();
        const auto version = editor(e).version();
        QTimer::singleShot(0, e.window.get(), [&] { e.window->d->m_view->rotateRight(); });
        const auto result = e.window->ensureFullOrientedCurrentImage();
        QVERIFY(result.fullAvailable);
        QCOMPARE(result.image.size(), QSize(48, 64));
        QCOMPARE(e.window->d->m_view->rotation(), 180);
        QCOMPARE(result.version, version);
        QVERIFY(!editor(e).storageStats().currentResident);
    }
    void reentrantCompareToggleDoesNotLeaveCheckedAction() {
        Env e; QVERIFY(ready(e));
        QVERIFY(e.edit->applyImage(pixels(Qt::red)));
        QVERIFY(spill(e, editor(e).storageStats().currentStateId));
        QVERIFY(e.window->d->m_beforeAfterAct->isEnabled());
        bool attempted = false;
        QTimer::singleShot(0, e.window.get(), [&] {
            attempted = true;
            e.window->d->m_beforeAfterAct->setChecked(true);
        });
        QVERIFY(e.edit->captureSnapshot().isValid());
        QVERIFY(attempted);
        QVERIFY(!e.window->d->m_beforeAfterAct->isChecked());
        QVERIFY(!e.window->d->m_view->compareEnabled());
    }
    void hostServicesInvalidateBeforeChildDestruction() {
        Env e; QVERIFY(ready(e));
        auto* host = e.ctx.services()->get<IHostUiService>();
        auto* canvas = e.ctx.services()->get<ICanvasViewportService>();
        auto* thumbs = e.ctx.services()->get<IThumbnailStripUiService>();
        QVERIFY(host && canvas && thumbs && e.edit);
        QCOMPARE(host->hostWindow(), static_cast<QWidget*>(e.window.get()));
        QVERIFY(canvas->viewportWidget() != nullptr);

        QWidget* observedHost = reinterpret_cast<QWidget*>(1);
        QWidget* observedViewport = reinterpret_cast<QWidget*>(1);
        QImage observedImage;
        bool observedCurrent = true;
        int observedThumbSize = -1;
        struct ObservingChild final : QObject {
            IHostUiService* host;
            ICanvasViewportService* canvas;
            IImageEditUiService* edit;
            IThumbnailStripUiService* thumbs;
            QWidget*& outHost;
            QWidget*& outViewport;
            QImage& outImage;
            bool& outCurrent;
            int& outThumbSize;
            ObservingChild(QObject* parent, IHostUiService* h, ICanvasViewportService* c,
                           IImageEditUiService* ed, IThumbnailStripUiService* t,
                           QWidget*& oh, QWidget*& ov, QImage& oi, bool& oc, int& ots)
                : QObject(parent), host(h), canvas(c), edit(ed), thumbs(t),
                  outHost(oh), outViewport(ov), outImage(oi), outCurrent(oc), outThumbSize(ots) {}
            ~ObservingChild() override {
                outHost = host->hostWindow();
                outViewport = canvas->viewportWidget();
                outImage = canvas->displayedImage();
                outCurrent = edit->isCurrent({});
                outThumbSize = thumbs->thumbnailSize();
                host->queuePluginCommand(QStringLiteral("noop"));
            }
        };
        // Parent ObservingChild to m_view (created before installHostServices() in MainWindow()),
        // so QObjectPrivate::deleteChildren() destroys ObservingChild after ~MainWindow() has
        // destroyed `d` but before m_thumbService / m_editService are deleted.
        new ObservingChild(e.window->d->m_view, host, canvas, e.edit, thumbs,
                           observedHost, observedViewport, observedImage, observedCurrent, observedThumbSize);
        e.window.reset();
        QCOMPARE(observedHost, static_cast<QWidget*>(nullptr));
        QCOMPARE(observedViewport, static_cast<QWidget*>(nullptr));
        QVERIFY(observedImage.isNull());
        QVERIFY(!observedCurrent);
        QCOMPARE(observedThumbSize, 96);
        QVERIFY(!e.ctx.services()->get<IHostUiService>());
        QVERIFY(!e.ctx.services()->get<ICanvasViewportService>());
        QVERIFY(!e.ctx.services()->get<IImageEditUiService>());
        QVERIFY(!e.ctx.services()->get<IThumbnailStripUiService>());
    }
};
}
#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowPixelStorage, janus::ui::MainWindowPixelStorageTest)
#include "MainWindowPixelStorageTest.moc"
