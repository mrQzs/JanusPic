#include "PixelResidencyController.h"
#include "ImageView.h"
#include "DocumentSession.h"
#include "janus/core/EditorSession.h"
#include "janus/core/ExactImageBackingProof.h"
#include "janus/core/ExactImageBackingStore.h"
#include "janus/core/ExactImagePyramid.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QTemporaryDir>
#include <QTimer>
#include <atomic>
#include <cstring>
#include <future>

using namespace janus;
using Backing = core::ExactImageBacking;
using Proof = core::ExactImageBackingProof;
using Store = core::ExactImageBackingStore;
using Controller = ui::PixelResidencyController;

namespace {
struct ImageState {
    QSize size{320, 192};
    QImage::Format format = QImage::Format_RGBA64;
    std::atomic_int live{0}, reads{0};
};
QImage pixels(const std::shared_ptr<ImageState>& state, bool edited = false) {
    struct Buffer { std::shared_ptr<ImageState> state; std::unique_ptr<uchar[]> bytes; };
    const qsizetype stride = state->size.width() * (state->format == QImage::Format_RGBA64 ? 8 : 4);
    auto* buffer = new Buffer{state, std::make_unique<uchar[]>(stride * state->size.height())};
    ++state->live;
    QImage image(buffer->bytes.get(), state->size.width(), state->size.height(), stride, state->format,
        [](void* pointer) { auto* data = static_cast<Buffer*>(pointer); --data->state->live; delete data; }, buffer);
    image.fill(edited ? QColor(210, 30, 60, 193) : QColor(20, 60, 190, 211));
    if (state->format == QImage::Format_RGBA64)
        reinterpret_cast<QRgba64*>(image.scanLine(7))[11] = qRgba64(51401, 1003, 65534, edited ? 41011 : 32001);
    // DocumentSession normalizes decoder output to sRGB. Keep the decoder's
    // external buffer in that working space so the cleanup counter measures
    // the accepted source owner, not an earlier color-conversion temporary.
    image.setColorSpace(QColorSpace(edited ? QColorSpace::DisplayP3 : QColorSpace::SRgb));
    image.setDotsPerMeterX(4171); image.setDotsPerMeterY(4223);
    image.setDevicePixelRatio(1.75); image.setOffset({7, 9});
    image.setText(QStringLiteral("accepted"), edited ? QStringLiteral("edited") : QStringLiteral("original"));
    return image;
}
class Stream final : public core::IImageStream {
    std::shared_ptr<ImageState> state;
public:
    explicit Stream(std::shared_ptr<ImageState> value) : state(std::move(value)) {}
    QSize size() const noexcept override { return state->size; }
    QImage readFrame(int) override { ++state->reads; return pixels(state); }
};
class Registry final : public core::IImageSourceRegistry {
public:
    std::shared_ptr<ImageState> state = std::make_shared<ImageState>();
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override { return std::make_unique<Stream>(state); }
    QStringList supportedExtensions() const override { return {QStringLiteral("residency")}; }
    QStringList sourceNames() const override { return {QStringLiteral("residency-test")}; }
};
struct Env {
    QTemporaryDir temp;
    Registry registry;
    plugin::EventBus bus;
    core::DocumentSession doc{&registry, &bus, nullptr};
    core::EditorSession editor;
    ui::ImageView view;
    std::shared_ptr<Store> store;
    bool eligible = true;
    std::unique_ptr<Controller> controller;
    explicit Env(bool large = false, qint64 budget = 256ll * 1024 * 1024) {
        if (large) { registry.state->size = {4096, 4096}; registry.state->format = QImage::Format_ARGB32; }
        doc.setCacheBudget(512ll * 1024 * 1024, 256ll * 1024 * 1024);
        Store::Options options;
        options.rootDirectory = temp.filePath(QStringLiteral("store"));
        options.maximumBytes = budget; options.minimumFreeBytes = 0;
        store = Store::create(options).store;
        view.resize(480, 360); view.show();
    }
    bool open(const QString& name = QStringLiteral("original.residency")) {
        const QString path = temp.filePath(name);
        QFile file(path); if (!file.open(QIODevice::WriteOnly)) return false;
        file.write("fixture"); file.close();
        if (!doc.open(path) || !QTest::qWaitFor([&] { return doc.idleForDiagnostics(); }, 15000)
            || doc.currentImage().isNull() || doc.currentIsDownscaled()) return false;
        editor.opened(doc.currentPath(), 0, doc.currentImage(), true, doc.stateRevision());
        if (auto provider = doc.currentPyramid()) {
            auto preview = doc.currentImage().scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            preview.setDevicePixelRatio(1);
            view.setPyramidImage(preview, provider);
        } else view.setImage(doc.currentImage());
        return QTest::qWaitForWindowExposed(&view);
    }
    void makeController(bool lowThreshold = true, qint64 threshold = 0) {
        Controller::Options options;
        if (lowThreshold) options.minimumSourceBytes = 1;
        if (threshold > 0) options.minimumSourceBytes = threshold;
        options.idleDelayMs = 0; options.presentationTimeoutMs = 5000; options.backing.store = store;
        controller = std::make_unique<Controller>(&editor, &doc, &view, [this] { return eligible; }, options);
    }
    QStringList files() const { return QDir(store->sessionDirectory()).entryList({QStringLiteral("janus-exact-*")}, QDir::Files, QDir::Name); }
    bool released() const { return !doc.pixelStorageState().fullImageResident && !editor.storageStats().currentResident; }
};
void sameMetadata(const QImage& image, const Backing::Descriptor& descriptor) {
    QCOMPARE(image.size(), descriptor.size); QCOMPARE(image.format(), descriptor.format);
    QCOMPARE(image.bytesPerLine(), descriptor.bytesPerLine);
    QCOMPARE(image.colorSpace(), descriptor.colorSpace); QCOMPARE(image.colorSpace().iccProfile(), descriptor.colorSpace.iccProfile());
    QCOMPARE(image.devicePixelRatio(), descriptor.devicePixelRatio);
    QCOMPARE(image.dotsPerMeterX(), descriptor.dotsPerMeterX); QCOMPARE(image.dotsPerMeterY(), descriptor.dotsPerMeterY);
    QCOMPARE(image.offset(), descriptor.offset); QCOMPARE(image.text(QStringLiteral("accepted")), descriptor.text.value(QStringLiteral("accepted")));
}
} // namespace

class PixelResidencyControllerTest : public QObject {
    Q_OBJECT
private slots:
    void disabledThresholdAndHostEligibilityPreventWrites() {
        Env e; QVERIFY(e.store); QVERIFY(e.open());
        e.makeController(); e.controller->request();
        QTest::qWait(30);
        QVERIFY(!e.controller->busy()); QVERIFY(e.files().isEmpty());
        QVERIFY(e.doc.pixelStorageState().fullImageResident); QVERIFY(e.editor.storageStats().currentResident);
        e.makeController(false); e.controller->setEnabled(true);
        QTRY_VERIFY(!e.controller->busy()); QVERIFY(e.files().isEmpty());
        e.makeController(); e.eligible = false; e.controller->setEnabled(true);
        QTest::qWait(30); QVERIFY(!e.controller->busy()); QVERIFY(e.files().isEmpty());
        QCOMPARE(e.registry.state->live.load(), 1);
    }
    void largeMemoryPyramidReleasesEveryOwnerAfterRealRasterFrame() {
        Env e(true); QVERIFY(e.store); QVERIFY(e.open()); QVERIFY(e.doc.currentPyramid());
        QVERIFY(e.view.hasPyramid()); QVERIFY(e.doc.currentImage().sizeInBytes() >= 64ll * 1024 * 1024);
        const auto revision = e.doc.stateRevision(); const auto version = e.editor.version();
        const auto stateId = e.editor.storageStats().currentStateId;
        bool sawBarrier = false, ownersPresentAtBarrier = false, sameTrustedFile = false, threadRejected = false;
        connect(&e.view, &ui::ImageView::exactSourcePresented, &e.view, [&](quint64) {
            sawBarrier = true;
            ownersPresentAtBarrier = e.doc.pixelStorageState().fullImageResident && e.editor.storageStats().currentResident;
            const auto documentProof = e.doc.residentBackingProof();
            const auto editorProof = e.editor.residentBackingProof(stateId, revision);
            sameTrustedFile = documentProof && editorProof && documentProof->backing() == editorProof->backing();
            threadRejected = std::async(std::launch::async, [&] {
                return !e.doc.residentBackingProof() && !e.editor.residentBackingProof(stateId, revision);
            }).get();
        });
        e.makeController(false);
        QSignalSpy finished(e.controller.get(), &Controller::attemptFinished);
        int heartbeatsDuringWrite = 0;
        QTimer heartbeat; heartbeat.setInterval(1);
        connect(&heartbeat, &QTimer::timeout, &e.view, [&] {
            const auto names = e.files();
            if (!names.isEmpty()) {
                const auto size = QFileInfo(QDir(e.store->sessionDirectory()).filePath(names.front())).size();
                if (size > 0 && size < 64ll * 1024 * 1024) ++heartbeatsDuringWrite;
            }
        });
        heartbeat.start(); e.controller->setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(e.released(), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(e.registry.state->live.load(), 0, 10000);
        heartbeat.stop();
        QVERIFY(sawBarrier); QVERIFY(ownersPresentAtBarrier); QVERIFY(sameTrustedFile); QVERIFY(threadRejected);
        QVERIFY2(heartbeatsDuringWrite > 0, "The GUI must dispatch timers while the actual file is still being written.");
        QCOMPARE(e.files().size(), 1); QCOMPARE(finished.size(), 1); QVERIFY(finished[0][0].toBool());
        QCOMPARE(e.doc.stateRevision(), revision); QCOMPARE(e.editor.version(), version);
        QCOMPARE(e.editor.storageStats().currentStateId, stateId); QVERIFY(!e.editor.isModified());
        QVERIFY(e.view.currentSourceImage().isNull()); QVERIFY(!e.view.rasterPixmapAllocatedForTest());
        QVERIFY(std::dynamic_pointer_cast<const core::ExactImagePyramid>(e.doc.currentPyramid()));
        QVERIFY(e.doc.cacheUsedBytes() <= 2ll * 1024 * 1024);
        QVERIFY(!e.doc.residentBackingProof()); QVERIFY(!e.editor.residentBackingProof(stateId, revision));
        const auto snapshot = e.editor.recoverableSnapshot(revision); QVERIFY(snapshot.backing);
        QCOMPARE(e.store->statistics().reservedBytes, snapshot.backing->storedBytes());
        const auto originalReads = e.registry.state->reads.load();
        QVERIFY(QFile::remove(e.doc.currentPath()));
        const auto restored = std::async(std::launch::async, [snapshot] { return snapshot.materialize(); }).get();
        QVERIFY(restored.succeeded()); sameMetadata(restored.image, snapshot.backing->descriptor());
        QCOMPARE(restored.image.pixelColor(0, 0), QColor(20, 60, 190, 211));
        QCOMPARE(e.registry.state->reads.load(), originalReads); QVERIFY(!e.editor.storageStats().currentResident);
        const auto docRestore = e.doc.preparePixelRestore().materialize(); QVERIFY(docRestore.succeeded());
        QCOMPARE(e.doc.acceptPixelRestore(docRestore).pixelColor(0, 0), restored.image.pixelColor(0, 0));
    }
    void originalAndEditedGroupsStayDistinctAndUndoReusesFiles() {
        Env e; QVERIFY(e.store); QVERIFY(e.open());
        const auto originalId = e.editor.storageStats().currentStateId;
        auto editedOwner = std::make_shared<ImageState>();
        QImage edited = pixels(editedOwner, true);
        const QImage golden = edited.copy();
        QVERIFY(e.editor.tryApply(edited, e.editor.version(), e.doc.stateRevision())); e.view.setImage(edited); edited = {};
        const auto editedId = e.editor.storageStats().currentStateId;
        e.makeController(); QSignalSpy finished(e.controller.get(), &Controller::attemptFinished);
        e.controller->setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(e.released(), 10000);
        QTRY_COMPARE(e.registry.state->live.load(), 0); QTRY_COMPARE(editedOwner->live.load(), 0);
        QCOMPARE(e.files().size(), 2); QCOMPARE(finished.size(), 2); QVERIFY(e.editor.isModified());
        const auto original = e.editor.originalSnapshot(e.doc.stateRevision());
        const auto current = e.editor.recoverableSnapshot(e.doc.stateRevision());
        QVERIFY(original.backing); QVERIFY(current.backing); QVERIFY(original.backing != current.backing);
        QCOMPARE(original.backing->descriptor().text.value(QStringLiteral("accepted")), QStringLiteral("original"));
        QCOMPARE(current.backing->descriptor().text.value(QStringLiteral("accepted")), QStringLiteral("edited"));
        const auto restoredEdited = current.materialize(); QVERIFY(restoredEdited.succeeded());
        QCOMPARE(restoredEdited.image, golden); sameMetadata(restoredEdited.image, current.backing->descriptor());
        const auto paths = e.files(); const auto charged = e.store->statistics().reservedBytes;

        e.controller->setEnabled(false);
        auto undo = e.editor.prepareUndo(e.doc.stateRevision()); QVERIFY(undo.isValid());
        auto undoResult = std::async(std::launch::async, [undo] { return undo.restore(); }).get(); undo = {};
        QVERIFY(e.editor.commitHistoryMove(undoResult, e.doc.stateRevision()));
        e.view.setImage(undoResult.image()); undoResult = {};
        auto trusted = e.editor.residentBackingProof(originalId, e.doc.stateRevision()); QVERIFY(trusted);
        QCOMPARE(trusted->backing(), original.backing);
        QVERIFY(trusted->matchesSource(e.editor.snapshot(e.doc.stateRevision()).image));
        QVERIFY(!e.editor.residentBackingProof(originalId, e.doc.stateRevision() + 1));
        QVERIFY(!e.editor.residentBackingProof(editedId, e.doc.stateRevision())); // backed-only redo state
        const bool foreignThreadRejected = std::async(std::launch::async, [&] {
            return !e.editor.residentBackingProof(originalId, e.doc.stateRevision()) && !e.doc.residentBackingProof();
        }).get();
        QVERIFY(foreignThreadRejected);
        auto detached = e.editor.snapshot(e.doc.stateRevision()).image; detached.setOffset({99, 88});
        QVERIFY(!trusted->matchesSource(detached)); detached = {}; trusted.reset();
        QVERIFY(!e.editor.isModified());
        e.controller->setEnabled(true);
        QTRY_VERIFY(!e.editor.storageStats().currentResident);
        QCOMPARE(e.files(), paths); QCOMPARE(e.store->statistics().reservedBytes, charged);
        QCOMPARE(e.editor.recoverableSnapshot(e.doc.stateRevision()).backing, original.backing);
        QVERIFY(!e.editor.isModified());

        e.controller->setEnabled(false);
        auto redo = e.editor.prepareRedo(e.doc.stateRevision()); QVERIFY(redo.isValid());
        auto redoResult = redo.restore(); redo = {};
        QVERIFY(e.editor.commitHistoryMove(redoResult, e.doc.stateRevision()));
        e.view.setImage(redoResult.image()); redoResult = {};
        e.controller->setEnabled(true);
        QTRY_VERIFY(!e.editor.storageStats().currentResident);
        QCOMPARE(e.files(), paths); QCOMPARE(e.store->statistics().reservedBytes, charged);
        QCOMPARE(e.editor.recoverableSnapshot(e.doc.stateRevision()).backing, current.backing);
        QVERIFY(e.editor.isModified());
    }
    void currentOnlyGroupDoesNotReplaceSmallOriginal() {
        Env e; QVERIFY(e.store); QVERIFY(e.open());
        const auto originalId = e.editor.storageStats().currentStateId;
        auto editedOwner = std::make_shared<ImageState>(); editedOwner->size = {1024, 512};
        QImage edited = pixels(editedOwner, true);
        QVERIFY(e.editor.tryApply(edited, e.editor.version(), e.doc.stateRevision()));
        e.view.setImage(edited); edited = {};
        const auto version = e.editor.version();
        e.makeController(true, 1024 * 1024); // original < threshold < edited
        QSignalSpy finished(e.controller.get(), &Controller::attemptFinished);
        e.controller->setEnabled(true);
        QTRY_VERIFY(!e.editor.storageStats().currentResident);
        QTRY_COMPARE(editedOwner->live.load(), 0);
        QCOMPARE(e.files().size(), 1); QCOMPARE(finished.size(), 1);
        QVERIFY(e.doc.pixelStorageState().fullImageResident); QVERIFY(!e.doc.pixelStorageState().exactBackingAvailable);
        QCOMPARE(e.registry.state->live.load(), 1);
        const auto original = e.editor.originalSnapshot(e.doc.stateRevision());
        QCOMPARE(original.stateId, originalId); QVERIFY(!original.image.isNull()); QVERIFY(!original.backing);
        const auto current = e.editor.recoverableSnapshot(e.doc.stateRevision()); QVERIFY(current.backing);
        QCOMPARE(current.backing->descriptor().size, QSize(1024, 512));
        QCOMPARE(e.doc.currentImage().size(), QSize(320, 192));
        QCOMPARE(e.editor.version(), version); QVERIFY(e.editor.isModified());
    }
    void hiddenAndCanceledBarrierKeepCpuThenRetryExistingBacking() {
        Env e; QVERIFY(e.store); QVERIFY(e.open());
        e.makeController(); e.view.hide(); e.controller->setEnabled(true);
        QTest::qWait(30); QVERIFY(!e.controller->busy()); QVERIFY(e.files().isEmpty());
        e.view.setUpdatesEnabled(false);
        e.view.show(); QVERIFY(QTest::qWaitForWindowExposed(&e.view));
        // Prevent painting while allowing a real worker/attach/replacement.
        e.controller->request();
        QTRY_VERIFY_WITH_TIMEOUT(e.doc.pixelStorageState().exactBackingAvailable, 10000);
        QVERIFY(e.doc.pixelStorageState().fullImageResident); QVERIFY(e.editor.storageStats().currentResident);
        const auto paths = e.files(); QCOMPARE(paths.size(), 1);
        const auto backing = e.editor.recoverableSnapshot(e.doc.stateRevision()).backing; QVERIFY(backing);
        e.view.hide();
        QTRY_VERIFY(!e.controller->busy());
        QVERIFY(e.doc.pixelStorageState().fullImageResident); QVERIFY(e.editor.storageStats().currentResident);
        QCOMPARE(e.registry.state->live.load(), 1);
        e.view.setUpdatesEnabled(true); e.view.show(); QVERIFY(QTest::qWaitForWindowExposed(&e.view));
        QTRY_VERIFY(e.released()); QTRY_COMPARE(e.registry.state->live.load(), 0);
        QCOMPARE(e.files(), paths); QCOMPARE(e.editor.recoverableSnapshot(e.doc.stateRevision()).backing, backing);
    }
    void staleVersionCannotReleaseNewDocumentOrAcceptOldViewAck() {
        Env e; QVERIFY(e.store); QVERIFY(e.open());
        e.makeController(); e.view.setUpdatesEnabled(false); e.controller->setEnabled(true);
        QTRY_VERIFY(e.doc.pixelStorageState().exactBackingAvailable);
        const auto oldVersion = e.editor.version();
        e.eligible = false; e.controller->cancel();
        e.doc.close(); e.editor.closed(e.doc.stateRevision()); e.view.clearImage();
        QVERIFY(e.open(QStringLiteral("next.residency")));
        e.view.exactSourcePresented(1); // A delayed old presentation must be inert.
        QTest::qWait(20);
        QVERIFY(e.editor.version() != oldVersion);
        QVERIFY(e.doc.pixelStorageState().fullImageResident); QVERIFY(e.editor.storageStats().currentResident);
        QVERIFY(!e.doc.pixelStorageState().exactBackingAvailable);
        QVERIFY(!e.editor.recoverableSnapshot(e.doc.stateRevision()).backing);
        e.view.setUpdatesEnabled(true);
    }
    void editRequestDuringOldPresentationIsNotLost() {
        Env e; QVERIFY(e.store); QVERIFY(e.open());
        // Suspend only raster painting, keeping QGraphicsView's own scene
        // update bookkeeping active while the first real backing is attached.
        e.makeController(); e.view.viewport()->setUpdatesEnabled(false); e.controller->setEnabled(true);
        QSignalSpy canceled(&e.view, &ui::ImageView::exactSourceReplacementCanceled);
        QSignalSpy presented(&e.view, &ui::ImageView::exactSourcePresented);
        QSignalSpy finished(e.controller.get(), &Controller::attemptFinished);
        QTRY_VERIFY(e.doc.pixelStorageState().exactBackingAvailable);
        QVERIFY(e.editor.storageStats().currentResident);
        auto editedOwner = std::make_shared<ImageState>(); QImage edited = pixels(editedOwner, true);
        QVERIFY(e.editor.tryApply(edited, e.editor.version(), e.doc.stateRevision()));
        e.view.setImage(edited); edited = {};
        e.view.viewport()->setUpdatesEnabled(true);
        // The old view's cancellation is queued, so this sees its old pending
        // barrier. No later external request is allowed to rescue this test.
        e.controller->request();
        QTRY_VERIFY_WITH_TIMEOUT(e.released(), 10000);
        QCOMPARE(canceled.size(), 1); QCOMPARE(presented.size(), 1);
        QVERIFY(canceled[0][0].toULongLong() != presented[0][0].toULongLong());
        QCOMPARE(finished.size(), 2);
        QVERIFY(finished[0][0].toBool()); QVERIFY(finished[1][0].toBool());
        QTRY_COMPARE(e.registry.state->live.load(), 0); QTRY_COMPARE(editedOwner->live.load(), 0);
        QCOMPARE(e.files().size(), 2);
        QCOMPARE(e.editor.recoverableSnapshot(e.doc.stateRevision()).backing->descriptor().text.value(QStringLiteral("accepted")),
                 QStringLiteral("edited"));
        QVERIFY(e.editor.isModified());
    }
    void editRequestDuringOldWorkerIsNotLost() {
        Env e(true); QVERIFY(e.store); QVERIFY(e.open()); e.makeController();
        auto editedOwner = std::make_shared<ImageState>(); QImage edited = pixels(editedOwner, true);
        bool changedDuringWrite = false, editAccepted = false;
        QTimer edit; edit.setInterval(1);
        connect(&edit, &QTimer::timeout, &e.view, [&] {
            const auto names = e.files();
            if (names.isEmpty()) return;
            const auto size = QFileInfo(QDir(e.store->sessionDirectory()).filePath(names.front())).size();
            if (size <= 0 || size >= 64ll * 1024 * 1024) return;
            edit.stop(); changedDuringWrite = true;
            editAccepted = e.editor.tryApply(edited, e.editor.version(), e.doc.stateRevision());
            e.view.setImage(edited); edited = {};
            e.controller->request(); // Only trigger, while the old worker exists.
        });
        edit.start(); e.controller->setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(changedDuringWrite, 10000); QVERIFY(editAccepted);
        QTRY_VERIFY_WITH_TIMEOUT(e.released(), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(e.registry.state->live.load(), 0, 10000);
        QTRY_COMPARE(editedOwner->live.load(), 0);
        QCOMPARE(e.files().size(), 2);
        QCOMPARE(e.editor.recoverableSnapshot(e.doc.stateRevision()).backing->descriptor().text.value(QStringLiteral("accepted")),
                 QStringLiteral("edited"));
        QVERIFY(e.editor.isModified());
    }
    void failedQuotaKeepsCpuAndSuppressesRepeatWrites() {
        Env e(false, 1024); QVERIFY(e.store); QVERIFY(e.open());
        e.makeController(); QSignalSpy finished(e.controller.get(), &Controller::attemptFinished);
        e.controller->setEnabled(true); QTRY_COMPARE(finished.size(), 1);
        QVERIFY(!finished[0][0].toBool());
        for (int i = 0; i < 3; ++i) { e.controller->request(); QTest::qWait(20); }
        QCOMPARE(finished.size(), 1); QVERIFY(e.files().isEmpty());
        QCOMPARE(e.store->statistics().reservedBytes, qint64(0));
        QVERIFY(e.doc.pixelStorageState().fullImageResident); QVERIFY(e.editor.storageStats().currentResident);
        QVERIFY(!e.doc.pixelStorageState().exactBackingAvailable); QCOMPARE(e.registry.state->live.load(), 1);
        QVERIFY(!e.view.currentSourceImage().isNull());
    }
    void destroyingControllerDuringActualWriteLeavesOwnersAndNoFile() {
        Env e(true); QVERIFY(e.store); QVERIFY(e.open());
        e.makeController(false);
        bool destroyedDuringWrite = false;
        QTimer interrupt; interrupt.setInterval(1);
        connect(&interrupt, &QTimer::timeout, &e.view, [&] {
            const auto names = e.files();
            if (names.isEmpty()) return;
            const auto size = QFileInfo(QDir(e.store->sessionDirectory()).filePath(names.front())).size();
            if (size > 0 && size < 64ll * 1024 * 1024) {
                interrupt.stop(); destroyedDuringWrite = true; e.controller.reset();
            }
        });
        interrupt.start(); e.controller->setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(destroyedDuringWrite, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(e.store->statistics().reservedBytes, qint64(0), 10000);
        QVERIFY(e.files().isEmpty()); QVERIFY(e.doc.pixelStorageState().fullImageResident);
        QVERIFY(e.editor.storageStats().currentResident); QCOMPARE(e.registry.state->live.load(), 1);
        QVERIFY(!e.doc.pixelStorageState().exactBackingAvailable);
        QVERIFY(!e.editor.recoverableSnapshot(e.doc.stateRevision()).backing);
    }
    void activeResidentBudgetPreservesMemoryPyramidAndSpillsWhenTightened() {
        Env e(true); QVERIFY(e.store); QVERIFY(e.open());
        Controller::Options options;
        options.minimumSourceBytes = 64ll * 1024 * 1024;
        options.activeResidentBudgetBytes = 256ll * 1024 * 1024;
        options.idleDelayMs = 0; options.presentationTimeoutMs = 5000; options.backing.store = e.store;
        e.controller = std::make_unique<Controller>(&e.editor, &e.doc, &e.view, [&] { return e.eligible; }, options);
        e.controller->setEnabled(true);
        QTest::qWait(40);
        QVERIFY(!e.controller->busy());
        QVERIFY(e.files().isEmpty());
        QVERIFY(e.doc.pixelStorageState().fullImageResident);
        QVERIFY(e.editor.storageStats().currentResident);
        QVERIFY(e.view.hasPyramid());
        QVERIFY(!std::dynamic_pointer_cast<const core::ExactImagePyramid>(e.doc.currentPyramid()));
        QCOMPARE(e.registry.state->live.load(), 1);

        // Tightening the active budget below the 64 MiB source triggers ExactImageBacking spill.
        e.controller->setActiveResidentBudgetBytes(32ll * 1024 * 1024);
        QTRY_VERIFY_WITH_TIMEOUT(e.released(), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(e.registry.state->live.load(), 0, 10000);
        QVERIFY(std::dynamic_pointer_cast<const core::ExactImagePyramid>(e.doc.currentPyramid()));
        QCOMPARE(e.files().size(), 1);
    }
    void activeResidentBudgetSpillsInactiveUndoHistoryWhileKeepingActivePyramid() {
        Env e(true); QVERIFY(e.store); QVERIFY(e.open());
        auto editedState = std::make_shared<ImageState>();
        editedState->size = {4096, 4096}; editedState->format = QImage::Format_ARGB32;
        QImage edited = pixels(editedState, true);
        QVERIFY(e.editor.tryApply(edited, e.editor.version(), e.doc.stateRevision()));
        auto editedPyramid = core::makeMemoryPyramid(edited);
        auto preview = edited.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        preview.setDevicePixelRatio(1);
        e.view.setPyramidImage(preview, editedPyramid);
        editedPyramid.reset(); edited = {};

        Controller::Options options;
        options.minimumSourceBytes = 64ll * 1024 * 1024;
        options.activeResidentBudgetBytes = 256ll * 1024 * 1024;
        options.idleDelayMs = 0; options.presentationTimeoutMs = 5000; options.backing.store = e.store;
        e.controller = std::make_unique<Controller>(&e.editor, &e.doc, &e.view, [&] { return e.eligible; }, options);
        e.controller->setEnabled(true);

        // The inactive 64 MiB base document + undo state spills to ExactImageBacking,
        // while the active 64 MiB edited MemoryPyramid stays resident in RAM.
        QTRY_VERIFY_WITH_TIMEOUT(!e.doc.pixelStorageState().fullImageResident, 20000);
        QTRY_COMPARE_WITH_TIMEOUT(e.registry.state->live.load(), 0, 10000);
        QTRY_VERIFY(!e.controller->busy());
        QCOMPARE(e.editor.storageStats().historyCpuBytes, qint64(0));
        QVERIFY(e.editor.storageStats().currentResident);
        QCOMPARE(editedState->live.load(), 1);
        QVERIFY(e.view.hasPyramid());
        QVERIFY(!e.editor.recoverableSnapshot(e.doc.stateRevision()).backing);
        QCOMPARE(e.files().size(), 1);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PixelResidencyController, PixelResidencyControllerTest)
#include "PixelResidencyControllerTest.moc"
