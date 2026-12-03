#include "DocumentSession.h"
#include "janus/core/EditorSession.h"
#include "janus/core/ExactImagePyramid.h"
#include "janus/plugin/EventBus.h"
#include <QtTest>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <QScopeGuard>
#include <future>
#include <cstring>

using namespace janus;
namespace {
struct SourceState {
    QSize size{800, 600};
    bool deep = true, native = false;
    bool scaledNative = false;
    bool premultiplied = false;
    int customStride = 0;
    std::atomic_bool holdFirstFull{false};
    std::atomic_int reads{0}, liveBuffers{0}, regions{0};
};
class VirtualPyramid final : public core::IImagePyramid {
    std::shared_ptr<SourceState> s;
public:
    explicit VirtualPyramid(std::shared_ptr<SourceState> state) : s(std::move(state)) {}
    QList<QSize> levelSizes() const override { return {{48000, 32000}, {750, 500}, {375, 250}}; }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        if ((cancel && cancel->load()) || level < 0 || level > 2 || !QRect({}, levelSizes()[level]).contains(region)) return {};
        ++s->regions;
        QImage image(region.size(), QImage::Format_RGBA64);
        image.fill(QColor(20, 60, 90));
        image.setColorSpace(QColorSpace(QColorSpace::SRgb));
        return image;
    }
};
class Stream final : public core::IImageStream, public core::ITiledImageStream {
    std::shared_ptr<SourceState> s;
public:
    explicit Stream(std::shared_ptr<SourceState> state) : s(std::move(state)) {}
    QSize size() const noexcept override { return s->native ? QSize(48000, 32000) : s->size; }
    int frameCount() const noexcept override { return 3; }
    std::shared_ptr<const core::IImagePyramid> pyramid(int) const override {
        return s->native ? std::make_shared<VirtualPyramid>(s) : nullptr;
    }
    QImage readFrame(int page) override {
        const int read = ++s->reads;
        if (s->native) return {}; // A production region source must never full-decode.
        QElapsedTimer timer; timer.start();
        while (read == 1 && s->holdFirstFull.load()) {
            if (timer.elapsed() > 10000) return {};
            QThread::msleep(1);
        }
        struct Buffer { std::shared_ptr<SourceState> state; std::unique_ptr<uchar[]> bytes; };
        const int stride = s->customStride ? s->customStride : s->size.width() * (s->deep ? 8 : 4);
        auto* buffer = new Buffer{s, std::make_unique<uchar[]>(qsizetype(stride) * s->size.height())};
        ++s->liveBuffers;
        QImage image(buffer->bytes.get(), s->size.width(), s->size.height(), stride,
                     s->deep ? QImage::Format_RGBA64 : (s->premultiplied ? QImage::Format_ARGB32_Premultiplied : QImage::Format_ARGB32),
                     [](void* value) { auto* b = static_cast<Buffer*>(value); --b->state->liveBuffers; delete b; }, buffer);
        image.fill(QColor(20 + page, 60, 90, 200));
        if (s->deep) reinterpret_cast<QRgba64*>(image.scanLine(7))[11] = qRgba64(51401, 1003, 65534, 32001 + page);
        image.setColorSpace(QColorSpace(QColorSpace::SRgb));
        image.setDotsPerMeterX(4171); image.setDotsPerMeterY(4223);
        image.setDevicePixelRatio(1.75); image.setOffset({7, 9});
        image.setText("accepted", QString::number(page));
        return image;
    }
    QImage readFrameScaled(int page, const QSize& target) override {
        if (!s->scaledNative) return IImageStream::readFrameScaled(page, target);
        QImage image(target, QImage::Format_ARGB32);
        image.fill(QColor(20 + page, 60, 90));
        return image;
    }
};
class Registry final : public core::IImageSourceRegistry {
public:
    std::shared_ptr<SourceState> state = std::make_shared<SourceState>();
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override { return std::make_unique<Stream>(state); }
    QStringList supportedExtensions() const override { return {"test"}; }
    QStringList sourceNames() const override { return {"pixel-storage-fixture"}; }
};
struct Fixture {
    Registry registry;
    plugin::EventBus bus;
    core::DocumentSession doc{&registry, &bus, nullptr};
    int events = 0;
    Fixture() {
        for (const auto* topic : {"document.opened", "document.loading", "document.error", "document.closed"})
            bus.subscribe(QString::fromLatin1(topic), [this](const QVariantMap&) { ++events; });
    }
};
void compareExact(const QImage& actual, const QImage& expected) {
    QCOMPARE(actual.size(), expected.size());
    QCOMPARE(actual.format(), expected.format());
    QCOMPARE(actual.colorSpace(), expected.colorSpace());
    QCOMPARE(actual.devicePixelRatio(), expected.devicePixelRatio());
    QCOMPARE(actual.dotsPerMeterX(), expected.dotsPerMeterX());
    QCOMPARE(actual.dotsPerMeterY(), expected.dotsPerMeterY());
    QCOMPARE(actual.offset(), expected.offset());
    QCOMPARE(actual.text("accepted"), expected.text("accepted"));
    QCOMPARE(actual.bytesPerLine(), expected.bytesPerLine());
    QVERIFY(std::memcmp(actual.constBits(), expected.constBits(), size_t(expected.sizeInBytes())) == 0);
}
}
class DocumentPixelStorageTest : public QObject {
    Q_OBJECT
private slots:
    void roundTripPreservesExactPixelsAndEditorHistory() {
        Fixture f;
        QVERIFY(f.doc.open("accepted.test"));
        QTRY_VERIFY(f.doc.idleForDiagnostics());
        QVERIFY(!f.doc.currentImage().isNull());
        const QImage golden = f.doc.currentImage().copy();
        core::EditorSession editor;
        editor.opened(f.doc.currentPath(), 0, f.doc.currentImage(), true, f.doc.stateRevision());
        auto edited = golden.copy(); edited.setPixelColor(5, 6, Qt::magenta);
        QVERIFY(editor.tryApply(edited, editor.version(), f.doc.stateRevision()));
        const auto editorVersion = editor.version();
        const auto revision = f.doc.stateRevision();
        const int events = f.events;
        const auto content = f.doc.pixelStorageState().contentId;
        auto request = f.doc.prepareExactBacking();
        QVERIFY(request.isValid());
        auto completed = std::async(std::launch::async, [request] { return request.create(); }).get();
        request = {};
        QVERIFY(completed.succeeded());
        QVERIFY(f.doc.attachExactBacking(completed));
        QVERIFY(f.doc.releaseCpuPixels(f.doc.prepareCpuRelease()));
        QCOMPARE(f.doc.stateRevision(), revision);
        QCOMPARE(f.doc.pixelStorageState().contentId, content);
        QCOMPARE(f.events, events);
        QVERIFY(!f.doc.pixelStorageState().fullImageResident);
        QVERIFY(f.doc.pixelStorageState().exactBackingAvailable);
        QVERIFY(f.doc.currentIsDownscaled());
        QVERIFY(f.doc.currentImage().width() <= 512);
        const auto provider = std::dynamic_pointer_cast<const core::ExactImagePyramid>(f.doc.currentPyramid());
        QVERIFY(provider);
        const auto roi = provider->readRegion(0, {10, 6, 3, 3});
        QCOMPARE(roi.pixelColor(1, 1).rgba64(), golden.pixelColor(11, 7).rgba64());
        QCOMPARE(roi.devicePixelRatio(), 1.0);
        auto restored = std::async(std::launch::async, [request = f.doc.preparePixelRestore()] { return request.materialize(); }).get();
        QVERIFY(restored.succeeded());
        QVERIFY(restored.pixelBytesRead() > 0);
        compareExact(f.doc.acceptPixelRestore(restored), golden);
        QCOMPARE(f.doc.pixelStorageState().fullImageResident, false); // No owner refill.
        QCOMPARE(editor.version(), editorVersion);
        QVERIFY(editor.isModified()); QVERIFY(editor.canUndo());
        QCOMPARE(editor.snapshot(revision).image.pixelColor(5, 6), QColor(Qt::magenta));
        compareExact(editor.undo(revision), golden);
        QCOMPARE(f.registry.state->reads.load(), 1);
    }
    void releasesSessionCacheAndMemoryPyramidButExternalLeasesRemain() {
        Fixture f;
        f.registry.state->size = {4096, 4096};
        f.registry.state->deep = false;
        QVERIFY(f.doc.open("memory-pyramid.test"));
        QTRY_VERIFY_WITH_TIMEOUT(f.doc.idleForDiagnostics(), 15000);
        QCOMPARE(f.registry.state->liveBuffers.load(), 1);
        QVERIFY(f.doc.currentPyramid());
        auto externalProvider = f.doc.currentPyramid();
        auto complete = f.doc.prepareExactBacking().create();
        QVERIFY(complete.succeeded());
        QVERIFY(f.doc.attachExactBacking(complete));
        const auto release = f.doc.prepareCpuRelease();
        QVERIFY(f.doc.releaseCpuPixels(release));
        QCOMPARE(f.registry.state->liveBuffers.load(), 1); // External provider pins original.
        externalProvider.reset();
        QCOMPARE(f.registry.state->liveBuffers.load(), 0); // Session and cache released together.
        QVERIFY(f.doc.cacheUsedBytes() <= 2 * 1024 * 1024);
        const auto reads = f.registry.state->reads.load();
        QVERIFY(f.doc.open("memory-pyramid.test"));
        QTRY_VERIFY(f.doc.idleForDiagnostics());
        QVERIFY(f.doc.pixelStorageState().exactBackingAvailable);
        QVERIFY(!f.doc.pixelStorageState().fullImageResident);
        QCOMPARE(f.registry.state->reads.load(), reads);
        auto restored = f.doc.preparePixelRestore().materialize();
        QVERIFY(restored.succeeded());
        QCOMPARE(f.doc.acceptPixelRestore(restored).size(), QSize(4096, 4096));
        QCOMPARE(f.registry.state->liveBuffers.load(), 0);
    }
    void staleOperations_data() {
        QTest::addColumn<int>("operation");
        QTest::newRow("same-path-reopen") << 0;
        QTest::newRow("page-navigation") << 1;
        QTest::newRow("close") << 2;
        QTest::newRow("invalidate") << 3;
        QTest::newRow("different-document") << 4;
    }
    void compactPreviewDoesNotRetainHugeExternalStride() {
        Fixture f;
        f.registry.state->size = {64, 64};
        f.registry.state->deep = false;
        f.registry.state->premultiplied = true;
        f.registry.state->customStride = 32768;
        QVERIFY(f.doc.open("external-stride.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        QCOMPARE(f.doc.currentImage().bytesPerLine(), 32768);
        const auto golden = f.doc.currentImage().pixelColor(5, 6);
        const auto complete = f.doc.prepareExactBacking().create();
        QVERIFY(complete.succeeded());
        QVERIFY(f.doc.attachExactBacking(complete));
        QVERIFY(f.doc.releaseCpuPixels(f.doc.prepareCpuRelease()));
        QCOMPARE(f.doc.currentImage().bytesPerLine(), 64 * 4);
        QCOMPARE(f.doc.currentImage().sizeInBytes(), 64 * 64 * 4);
        QCOMPARE(f.doc.pixelStorageState().residentBytes, 2 * 64 * 64 * 4);
        QCOMPARE(f.doc.cacheUsedBytes(), 2 * 64 * 64 * 4);
        QCOMPARE(f.registry.state->liveBuffers.load(), 0);
        const auto restored = f.doc.acceptPixelRestore(f.doc.preparePixelRestore().materialize());
        QCOMPARE(restored.bytesPerLine(), 32768);
        QCOMPARE(restored.pixelColor(5, 6), golden);
        QCOMPARE(restored.format(), QImage::Format_ARGB32_Premultiplied);
    }
    void staleOperations() {
        QFETCH(int, operation);
        Fixture f;
        QVERIFY(f.doc.open("first.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        auto complete = f.doc.prepareExactBacking().create();
        QVERIFY(complete.succeeded());
        auto restore = f.doc.preparePixelRestore().materialize();
        if (operation == 0) f.doc.open("first.test");
        if (operation == 1) f.doc.setCurrentPage(1);
        if (operation == 2) f.doc.close();
        if (operation == 3) f.doc.invalidate("first.test");
        if (operation == 4) f.doc.open("second.test");
        QTRY_VERIFY(f.doc.idleForDiagnostics());
        QVERIFY(!f.doc.attachExactBacking(complete));
        QVERIFY(f.doc.acceptPixelRestore(restore).isNull());
        QVERIFY(!f.doc.pixelStorageState().exactBackingAvailable);
    }
    void staleReleaseAndCrossSessionResultsAreRejected() {
        Fixture a, b;
        QVERIFY(a.doc.open("same.test")); QVERIFY(b.doc.open("same.test"));
        QTRY_VERIFY(a.doc.idleForDiagnostics() && b.doc.idleForDiagnostics());
        const auto complete = a.doc.prepareExactBacking().create();
        QVERIFY(!b.doc.attachExactBacking(complete));
        QVERIFY(a.doc.attachExactBacking(complete));
        const auto release = a.doc.prepareCpuRelease();
        a.doc.setCacheBudget(32 * 1024 * 1024, 16 * 1024 * 1024); // Invalidates cache token.
        QVERIFY(!a.doc.releaseCpuPixels(release));
        QVERIFY(a.doc.pixelStorageState().fullImageResident);
        QVERIFY(a.doc.releaseCpuPixels(a.doc.prepareCpuRelease()));
        QVERIFY(!a.doc.releaseCpuPixels(release));
    }
    void backingRestoreIsIndependentOfOriginalFileAndPageCache() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const auto path = dir.filePath("original.test");
        QFile input(path); QVERIFY(input.open(QIODevice::WriteOnly)); input.write("original"); input.close();
        Fixture f;
        QVERIFY(f.doc.open(path)); QTRY_VERIFY(f.doc.idleForDiagnostics());
        f.doc.setCurrentPage(2); QTRY_VERIFY(f.doc.idleForDiagnostics());
        const auto golden = f.doc.currentImage().copy();
        auto complete = f.doc.prepareExactBacking().create();
        QVERIFY(f.doc.attachExactBacking(complete));
        QVERIFY(f.doc.releaseCpuPixels(f.doc.prepareCpuRelease()));
        f.doc.setCurrentPage(0); f.doc.setCurrentPage(2); QTRY_VERIFY(f.doc.idleForDiagnostics());
        QCOMPARE(f.doc.currentPage(), 2); QCOMPARE(f.doc.pageCount(), 3);
        QVERIFY(f.doc.pixelStorageState().exactBackingAvailable);
        QVERIFY(QFile::remove(path));
        const auto revision = f.doc.stateRevision();
        const int reads = f.registry.state->reads.load(), events = f.events;
        compareExact(f.doc.decodeCurrentFullSync(), golden);
        QCOMPARE(f.doc.stateRevision(), revision); QCOMPARE(f.events, events);
        QCOMPARE(f.registry.state->reads.load(), reads);
        QVERIFY(!f.doc.pixelStorageState().fullImageResident);
    }
    void failuresPreserveExistingPixelsAndMetadataQueriesDoNotReadFile() {
        Fixture f;
        QVERIFY(f.doc.open("failure.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        const auto revision = f.doc.stateRevision();
        core::ExactImageBacking::CreateOptions tiny; tiny.maximumBytes = 32;
        const auto rejected = f.doc.prepareExactBacking().create(tiny);
        QVERIFY(!rejected.succeeded()); QVERIFY(!f.doc.attachExactBacking(rejected));
        QVERIFY(f.doc.pixelStorageState().fullImageResident);
        std::atomic_bool cancelled{true};
        QVERIFY(!f.doc.prepareExactBacking().create({}, &cancelled).succeeded());
        auto complete = f.doc.prepareExactBacking().create();
        QVERIFY(f.doc.attachExactBacking(complete)); QVERIFY(f.doc.releaseCpuPixels(f.doc.prepareCpuRelease()));
        const auto previewKey = f.doc.currentImage().cacheKey();
        QCOMPARE(f.doc.preparePixelRestore().materialize(nullptr, 1).error(), core::ExactImageBacking::Error::LimitExceeded);
        QCOMPARE(f.doc.preparePixelRestore().materialize(&cancelled).error(), core::ExactImageBacking::Error::Canceled);
        QFile backing(complete.backing()->filePath()); QVERIFY(backing.open(QIODevice::WriteOnly | QIODevice::Truncate)); backing.close();
        const auto state = f.doc.pixelStorageState(); // Metadata remains available without file I/O.
        QVERIFY(state.exactBackingAvailable); QCOMPARE(state.fullSize, QSize(800, 600));
        auto corrupt = f.doc.preparePixelRestore().materialize();
        QVERIFY(!corrupt.succeeded()); QVERIFY(f.doc.acceptPixelRestore(corrupt).isNull());
        QCOMPARE(f.doc.currentImage().cacheKey(), previewKey); QCOMPARE(f.doc.stateRevision(), revision);
    }
    void nativeLargeProviderNeverMaterializesFullFrame() {
        Fixture f; f.registry.state->native = true;
        f.doc.setViewportHint({1000, 700});
        QVERIFY(f.doc.open("native-48k.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        QVERIFY(!f.doc.currentImage().isNull());
        QCOMPARE(f.doc.pixelStorageState().fullSize, QSize(48000, 32000));
        const auto provider = f.doc.currentPyramid(); QVERIFY(provider);
        QVERIFY(!f.doc.prepareExactBacking().isValid());
        QVERIFY(!f.doc.prepareCpuRelease().isValid());
        QVERIFY(!f.doc.preparePixelRestore().isValid());
        QCOMPARE(f.doc.currentPyramid(), provider);
        QCOMPARE(f.registry.state->reads.load(), 0);
        QVERIFY(f.registry.state->regions.load() > 0);
    }
    void lateFullDecodeCannotRepopulateReleasedCurrentOrCache() {
        Fixture f;
        f.registry.state->size = {2048, 1024};
        f.registry.state->scaledNative = true;
        f.doc.setViewportHint({100, 100});
        QVERIFY(f.doc.open("late-full.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        QVERIFY(f.doc.currentIsDownscaled());
        f.registry.state->holdFirstFull = true;
        const auto unblock = qScopeGuard([&] { f.registry.state->holdFirstFull = false; });
        f.doc.requestFullResolution();
        QTRY_COMPARE(f.registry.state->reads.load(), 1);
        // A synchronous accepted decode overtakes the old background request.
        { const auto full = f.doc.decodeCurrentFullSync(); QVERIFY(!full.isNull()); }
        QVERIFY(!f.doc.currentIsDownscaled());
        const auto complete = f.doc.prepareExactBacking().create();
        QVERIFY(f.doc.attachExactBacking(complete)); QVERIFY(f.doc.releaseCpuPixels(f.doc.prepareCpuRelease()));
        const auto epoch = f.doc.pixelStorageState().storageEpoch;
        const auto revision = f.doc.stateRevision();
        f.registry.state->holdFirstFull = false;
        QTRY_VERIFY(f.doc.idleForDiagnostics());
        QCOMPARE(f.doc.pixelStorageState().storageEpoch, epoch);
        QCOMPARE(f.doc.stateRevision(), revision);
        QVERIFY(!f.doc.pixelStorageState().fullImageResident);
        QCOMPARE(f.registry.state->liveBuffers.load(), 0);
        QVERIFY(f.doc.open("late-full.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        QVERIFY(f.doc.pixelStorageState().exactBackingAvailable);
        QVERIFY(!f.doc.pixelStorageState().fullImageResident);
        QCOMPARE(f.registry.state->reads.load(), 2);
    }
    void oneProofBacksDocumentAndEditedHistoryWithoutResettingEither() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        Fixture f;
        QVERIFY(f.doc.open("shared-proof.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        const auto revision = f.doc.stateRevision();
        const auto golden = f.doc.currentImage().copy();
        core::EditorSession editor;
        editor.opened(f.doc.currentPath(), 0, f.doc.currentImage(), true, revision);
        const auto originalId = editor.storageStats().currentStateId;
        auto edited = golden.copy(); edited.setPixelColor(10, 20, Qt::yellow);
        QVERIFY(editor.tryApply(edited, editor.version(), revision));
        const auto version = editor.version();
        auto docRequest = f.doc.prepareExactBacking();
        auto editorRequest = editor.prepareBacking(originalId, revision);
        QVERIFY(docRequest.isValid()); QVERIFY(editorRequest.isValid());
        core::ExactImageBacking::CreateOptions options; options.directory = directory.path();
        auto proof = core::ExactImageBackingProof::create(f.doc.currentImage(), options);
        QVERIFY(proof.succeeded());
        const auto backing = proof.proof->backing();
        auto documentResult = docRequest.acceptProof(*proof.proof);
        auto editorResult = editorRequest.acceptProof(*proof.proof);
        QVERIFY(documentResult.succeeded()); QVERIFY(editorResult.succeeded());
        QCOMPARE(documentResult.backing(), backing);
        QCOMPARE(editorResult.backing(), backing);
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files).size(), 1);
        QVERIFY(f.doc.attachExactBacking(documentResult));
        QVERIFY(editor.attachBacking(editorResult, revision));
        docRequest = {}; editorRequest = {}; proof = {};
        QVERIFY(f.doc.releaseCpuPixels(f.doc.prepareCpuRelease()));
        QCOMPARE(f.registry.state->liveBuffers.load(), 1); // Editor history still owns the same original.
        QVERIFY(editor.releaseCpu(editor.prepareCpuRelease(originalId, revision), revision));
        QCOMPARE(f.registry.state->liveBuffers.load(), 0); // Neither completion pins source/proof.
        QCOMPARE(f.doc.stateRevision(), revision); QCOMPARE(editor.version(), version);
        QVERIFY(editor.isModified()); QVERIFY(editor.canUndo());
        QCOMPARE(editor.snapshot(revision).image.pixelColor(10, 20), QColor(Qt::yellow));
        QCOMPARE(editor.originalSnapshot(revision).backing, backing);
        compareExact(f.doc.acceptPixelRestore(f.doc.preparePixelRestore().materialize()), golden);
        const auto undo = editor.prepareUndo(revision).restore();
        QVERIFY(undo.succeeded()); QVERIFY(editor.commitHistoryMove(undo, revision));
        compareExact(editor.snapshot(revision).image, golden);
        QCOMPARE(f.registry.state->reads.load(), 1);
    }
    void documentProofRejectsWrongOwnerEditsAndStaleCommit() {
        Fixture f;
        QVERIFY(f.doc.open("proof-identity.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        auto request = f.doc.prepareExactBacking();
        const auto samePixels = f.doc.currentImage().copy();
        auto copiedProof = core::ExactImageBackingProof::create(samePixels);
        QVERIFY(copiedProof.succeeded());
        QCOMPARE(request.acceptProof(*copiedProof.proof).error(), core::ExactImageBacking::Error::InvalidInput);
        auto edited = f.doc.currentImage(); edited.setPixelColor(5, 6, Qt::red);
        auto editedProof = core::ExactImageBackingProof::create(edited);
        QVERIFY(editedProof.succeeded());
        QVERIFY(!request.acceptProof(*editedProof.proof).succeeded());
        auto proof = core::ExactImageBackingProof::create(f.doc.currentImage());
        QVERIFY(proof.succeeded());
        QVERIFY(!core::DocumentBackingRequest{}.acceptProof(*proof.proof).succeeded());
        std::atomic_bool cancelled{true};
        QCOMPARE(request.acceptProof(*proof.proof, &cancelled).error(), core::ExactImageBacking::Error::Canceled);
        auto complete = request.acceptProof(*proof.proof);
        QVERIFY(complete.succeeded());
        const auto revision = f.doc.stateRevision();
        QVERIFY(f.doc.open("proof-identity.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        QVERIFY(f.doc.stateRevision() > revision);
        QVERIFY(!f.doc.attachExactBacking(complete));
        QVERIFY(!f.doc.pixelStorageState().exactBackingAvailable);
        QVERIFY(f.doc.pixelStorageState().fullImageResident);
    }
    void adoptedProofUsesCompactPreviewAndIndependentFileLease() {
        Fixture f;
        f.registry.state->size = {64, 64}; f.registry.state->deep = false;
        f.registry.state->premultiplied = true; f.registry.state->customStride = 32768;
        QVERIFY(f.doc.open("proof-stride.test")); QTRY_VERIFY(f.doc.idleForDiagnostics());
        auto request = f.doc.prepareExactBacking();
        auto proof = core::ExactImageBackingProof::create(f.doc.currentImage());
        QVERIFY(proof.succeeded());
        const QString path = proof.proof->backing()->filePath();
        auto complete = request.acceptProof(*proof.proof);
        QVERIFY(complete.succeeded()); QVERIFY(f.doc.attachExactBacking(complete));
        request = {}; proof = {};
        QVERIFY(f.doc.releaseCpuPixels(f.doc.prepareCpuRelease()));
        QCOMPARE(f.registry.state->liveBuffers.load(), 0);
        QCOMPARE(f.doc.pixelStorageState().residentBytes, 2 * 64 * 64 * 4);
        QCOMPARE(f.doc.currentImage().bytesPerLine(), 256);
        const auto restored = f.doc.acceptPixelRestore(f.doc.preparePixelRestore().materialize());
        QCOMPARE(restored.bytesPerLine(), 32768);
        f.doc.close(); f.doc.setCacheBudget(1024, 1024);
        QVERIFY(QFileInfo::exists(path)); // Completed worker result still leases the file.
        complete = {};
        QVERIFY(!QFileInfo::exists(path)); // Restored QImage has no file dependency.
        QVERIFY(!restored.isNull());
    }
};
#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(DocumentPixelStorage, DocumentPixelStorageTest)
#include "DocumentPixelStorageTest.moc"
