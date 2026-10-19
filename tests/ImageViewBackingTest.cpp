#include "ImageView.h"
#include "RhiResidencyWidget.h"
#include "PyramidRenderer.h"
#include "MagnifierPanel.h"
#include "AnimFixtures.h"
#include "janus/core/ExactImageBackingProof.h"
#include "janus/core/ExactImagePyramid.h"
#include <QtTest>
#include <QApplication>
#include <QMovie>
#include <QPainter>
#include <QScreen>
#include <QTemporaryDir>
#include <atomic>

using namespace janus;
namespace {
struct ImageOwner {
    std::atomic_int live{0};
};
QImage source(const std::shared_ptr<ImageOwner>& owner, QSize size = {1024, 768},
              QImage::Format format = QImage::Format_ARGB32) {
    struct Buffer { std::shared_ptr<ImageOwner> owner; std::unique_ptr<uchar[]> pixels; };
    const int stride = size.width() * (format == QImage::Format_Grayscale8 ? 1 : 4);
    auto* buffer = new Buffer{owner, std::make_unique<uchar[]>(qsizetype(stride) * size.height())};
    ++owner->live;
    QImage image(buffer->pixels.get(), size.width(), size.height(), stride, format,
        [](void* value) { auto* b = static_cast<Buffer*>(value); --b->owner->live; delete b; }, buffer);
    image.fill(Qt::red);
    if (format != QImage::Format_Grayscale8) {
        QPainter painter(&image);
        painter.fillRect(size.width() / 2, 0, size.width() / 2, size.height(), Qt::blue);
        painter.fillRect(0, size.height() / 2, size.width() / 2, size.height() / 2, Qt::green);
    }
    return image;
}
QImage preview(const QImage& image) {
    return image.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_ARGB32_Premultiplied).copy();
}
bool nativeEnabled() {
    return qEnvironmentVariableIntValue("JANUS_TEST_NATIVE_RHI") == 1
        && QGuiApplication::platformName() == QLatin1String("windows");
}
bool closeColor(QColor a, QColor b) {
    return qAbs(a.red() - b.red()) <= 3 && qAbs(a.green() - b.green()) <= 3 && qAbs(a.blue() - b.blue()) <= 3;
}
QColor rasterPixel(ui::ImageView& view, QPoint scenePoint) {
    const QImage capture = view.viewport()->grab().toImage();
    const QPoint p = view.mapFromScene(scenePoint);
    return capture.pixelColor(qRound(p.x() * capture.devicePixelRatio()), qRound(p.y() * capture.devicePixelRatio()));
}
void place(ui::ImageView& view) {
    view.resize(640, 480);
    if (nativeEnabled()) {
        view.setWindowFlag(Qt::WindowStaysOnTopHint);
        const auto rect = view.screen()->availableGeometry();
        view.move(rect.center() - QPoint(view.width() / 2, view.height() / 2));
    }
    view.show();
}
class SameSizedProvider final : public core::IImagePyramid {
public:
    QList<QSize> levelSizes() const override { return {{1024, 768}}; }
    QImage readRegion(int, const QRect& region, const std::atomic_bool*) const override {
        QImage image(region.size(), QImage::Format_ARGB32); image.fill(Qt::black); return image;
    }
};
}
class ImageViewBackingTest : public QObject {
    Q_OBJECT
private slots:
    void rasterReplacementPreservesViewAndDropsAllCurrentHolders() {
        auto owner = std::make_shared<ImageOwner>();
        QImage image = source(owner);
        const QImage small = preview(image), golden = image.copy();
        auto proof = core::ExactImageBackingProof::create(image); QVERIFY(proof.succeeded());
        ui::ImageView view; place(view); QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.setImage(image); view.setMagnifierEnabled(true); view.setMagnifierEnabled(false);
        view.setOrientation(90, true, false); view.setZoom(1.25); view.setCenter({430, 480});
        const auto token = view.sourcePresentationToken(); const auto center = view.center();
        QSignalSpy presented(&view, &ui::ImageView::exactSourcePresented);
        view.viewport()->setUpdatesEnabled(false);
        QVERIFY(view.tryReplaceSourceWithExactBacking(*proof.proof, small, token, 1));
        QCOMPARE(presented.size(), 0); // Installation is not a presentation acknowledgement.
        QCOMPARE(view.sourcePresentationToken(), token);
        QCOMPARE(view.rotation(), 90); QVERIFY(view.flippedH()); QCOMPARE(view.zoom(), 1.25);
        QVERIFY(QLineF(center, view.center()).length() <= 1.5);
        QVERIFY(view.currentSourceImage().isNull()); QVERIFY(!view.rasterPixmapAllocatedForTest());
        image = {}; proof = {};
        QTRY_COMPARE(owner->live.load(), 0); // Also clears the disabled loupe's old full frame.
        QTest::qWait(40); // Process queued work without allowing an actual raster paint.
        QCOMPARE(presented.size(), 0);
        view.viewport()->setUpdatesEnabled(true);
        QTRY_COMPARE(presented.size(), 1); QCOMPARE(presented[0][0].toULongLong(), quint64(1));
        QTransform matrix; matrix.rotate(90); matrix.scale(-1, 1);
        const auto oriented = golden.transformed(matrix);
        const QPoint sample = view.center().toPoint();
        QTRY_VERIFY(closeColor(rasterPixel(view, sample), oriented.pixelColor(sample)));
        ui::MagnifierPanel* loupe = nullptr;
        for (auto* child : view.viewport()->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (child->inherits("janus::ui::MagnifierPanel")) loupe = static_cast<ui::MagnifierPanel*>(child);
        QVERIFY(loupe); QVERIFY(!loupe->hasSource());
    }
    void memoryProviderWithoutSourceImageRequiresPrivateOwnerProof() {
        auto owner = std::make_shared<ImageOwner>();
        QImage image = source(owner, {4096, 4096}, QImage::Format_Grayscale8);
        const QImage small = preview(image);
        auto proof = core::ExactImageBackingProof::create(image); QVERIFY(proof.succeeded());
        auto memory = core::makeMemoryPyramid(image);
        QVERIFY(core::memoryPyramidMatchesBackingProof(memory, *proof.proof));
        const auto copied = core::makeMemoryPyramid(image.copy());
        QVERIFY(!core::memoryPyramidMatchesBackingProof(copied, *proof.proof));
        QVERIFY(!core::memoryPyramidMatchesBackingProof(std::make_shared<SameSizedProvider>(), *proof.proof));
        ui::ImageView view; place(view); QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.setPyramidImage(small, memory); QVERIFY(view.currentSourceImage().isNull());
        QSignalSpy presented(&view, &ui::ImageView::exactSourcePresented);
        QVERIFY(view.tryReplaceSourceWithExactBacking(*proof.proof, {}, view.sourcePresentationToken(), 1));
        image = {}; memory.reset(); proof = {};
        QTRY_COMPARE_WITH_TIMEOUT(owner->live.load(), 0, 10000);
        QTRY_COMPARE(presented.size(), 1);
        QCOMPARE(view.imageSize(), QSize(4096, 4096));
    }
    void rejectsUntrustedPartialStaleAndOverlappingReplacements() {
        auto owner = std::make_shared<ImageOwner>(); QImage image = source(owner);
        const auto small = preview(image);
        auto proof = core::ExactImageBackingProof::create(image); QVERIFY(proof.succeeded());
        auto different = core::ExactImageBackingProof::create(image.copy()); QVERIFY(different.succeeded());
        ui::ImageView view; place(view); QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.setImage(image, false);
        QVERIFY(!view.tryReplaceSourceWithExactBacking(*proof.proof, small, view.sourcePresentationToken(), 1));
        view.setImage(image);
        const auto oldToken = view.sourcePresentationToken();
        view.setImage(image);
        QVERIFY(!view.tryReplaceSourceWithExactBacking(*proof.proof, small, oldToken, 1));
        QVERIFY(!view.tryReplaceSourceWithExactBacking(*different.proof, small, view.sourcePresentationToken(), 1));
        QVERIFY(!view.tryReplaceSourceWithExactBacking(*proof.proof, {}, view.sourcePresentationToken(), 1));
        view.setPyramidImage(small, std::make_shared<SameSizedProvider>());
        QVERIFY(!view.tryReplaceSourceWithExactBacking(*proof.proof, small, view.sourcePresentationToken(), 1));
        view.setImage(image);
        const auto token = view.sourcePresentationToken();
        QVERIFY(view.tryReplaceSourceWithExactBacking(*proof.proof, small, token, 1));
        QVERIFY(!view.requestExactBackingPresentation(proof.proof->backing(), token, 2));
        QVERIFY(!view.requestExactBackingPresentation(different.proof->backing(), token, 3));
        view.clearImage();
        QVERIFY(!view.requestExactBackingPresentation(proof.proof->backing(), token, 4));
    }
    void hideCancelsAcknowledgementAndSameBackingCanRetry() {
        auto owner = std::make_shared<ImageOwner>(); QImage image = source(owner);
        const auto small = preview(image);
        auto proof = core::ExactImageBackingProof::create(image); QVERIFY(proof.succeeded());
        const auto backing = proof.proof->backing();
        ui::ImageView view; place(view); QVERIFY(QTest::qWaitForWindowExposed(&view)); view.setImage(image);
        const auto token = view.sourcePresentationToken();
        QSignalSpy presented(&view, &ui::ImageView::exactSourcePresented);
        QSignalSpy cancelled(&view, &ui::ImageView::exactSourceReplacementCanceled);
        view.hide();
        QVERIFY(!view.tryReplaceSourceWithExactBacking(*proof.proof, small, token, 1));
        QVERIFY(!view.currentSourceImage().isNull());
        view.show(); QVERIFY(QTest::qWaitForWindowExposed(&view));
        QVERIFY(view.tryReplaceSourceWithExactBacking(*proof.proof, small, token, 2));
        view.hide(); image = {}; proof = {};
        QTRY_COMPARE(cancelled.size(), 1); QCOMPARE(cancelled[0][0].toULongLong(), quint64(2));
        QCOMPARE(presented.size(), 0);
        QTRY_COMPARE(owner->live.load(), 0);
        QVERIFY(!view.requestExactBackingPresentation(backing, token, 3));
        view.show(); QVERIFY(QTest::qWaitForWindowExposed(&view));
        QVERIFY(view.requestExactBackingPresentation(backing, token, 3));
        QTRY_COMPARE(presented.size(), 1); QCOMPARE(presented[0][0].toULongLong(), quint64(3));
        QVERIFY(!view.requestExactBackingPresentation(backing, token, 3));
        QVERIFY(view.requestExactBackingPresentation(backing, token, 4));
        view.viewport()->repaint(); // Cancel even a queued, already painted acknowledgement.
        view.cancelExactBackingPresentation(3); // A stale coordinator must not cancel token 4.
        QVERIFY(!view.requestExactBackingPresentation(backing, token, 5));
        view.cancelExactBackingPresentation(4);
        QTRY_COMPARE(cancelled.size(), 2); QCOMPARE(cancelled[1][0].toULongLong(), quint64(4));
        QCOMPARE(presented.size(), 1);
        QVERIFY(view.currentSourceImage().isNull()); QCOMPARE(view.imageSize(), QSize(1024, 768));
        QVERIFY(view.requestExactBackingPresentation(backing, token, 5));
        QTRY_COMPARE(presented.size(), 2); QCOMPARE(presented[1][0].toULongLong(), quint64(5));
    }
    void navigationAndAnimationInvalidateAlreadyQueuedPaint() {
        auto owner = std::make_shared<ImageOwner>(); QImage image = source(owner);
        const auto small = preview(image);
        auto proof = core::ExactImageBackingProof::create(image); QVERIFY(proof.succeeded());
        ui::ImageView view; place(view); QVERIFY(QTest::qWaitForWindowExposed(&view)); view.setImage(image);
        QSignalSpy presented(&view, &ui::ImageView::exactSourcePresented);
        QSignalSpy cancelled(&view, &ui::ImageView::exactSourceReplacementCanceled);
        QVERIFY(view.tryReplaceSourceWithExactBacking(*proof.proof, small, view.sourcePresentationToken(), 1));
        view.viewport()->repaint(); // Actual paint queues an ack, not yet delivered.
        view.setImage(image);
        QTRY_COMPARE(cancelled.size(), 1); QCOMPARE(presented.size(), 0);
        QVERIFY(view.tryReplaceSourceWithExactBacking(*proof.proof, small, view.sourcePresentationToken(), 2));
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const auto gif = animfx::writeAnimGif(QDir(dir.path())); QVERIFY(!gif.isEmpty());
        view.setMovie(new QMovie(gif));
        QTRY_COMPARE(cancelled.size(), 2); QCOMPARE(presented.size(), 0);
        QVERIFY(!view.tryReplaceSourceWithExactBacking(*proof.proof, small, view.sourcePresentationToken(), 3));
        view.clearImage(); // Close the movie file before the temporary directory is destroyed.
    }
    void sourceChangedReentryKeepsTheNewNavigation() {
        auto owner = std::make_shared<ImageOwner>(); QImage image = source(owner);
        const auto small = preview(image);
        auto proof = core::ExactImageBackingProof::create(image); QVERIFY(proof.succeeded());
        QImage next(80, 60, QImage::Format_ARGB32); next.fill(Qt::cyan);
        ui::ImageView view; place(view); QVERIFY(QTest::qWaitForWindowExposed(&view)); view.setImage(image);
        auto* renderer = view.findChild<ui::PyramidRenderer*>(QStringLiteral("imagePyramidRenderer"));
        QVERIFY(renderer);
        bool navigated = false;
        connect(renderer, &ui::PyramidRenderer::sourceChanged, &view, [&] {
            if (navigated) return;
            navigated = true;
            view.setImage(next);
        });
        QSignalSpy presented(&view, &ui::ImageView::exactSourcePresented);
        const auto oldToken = view.sourcePresentationToken();
        QVERIFY(!view.tryReplaceSourceWithExactBacking(*proof.proof, small, oldToken, 1));
        QVERIFY(navigated); QVERIFY(view.sourcePresentationToken() != oldToken);
        QCOMPARE(view.currentSourceImage(), next); QCOMPARE(view.imageSize(), next.size());
        QTest::qWait(40); QCOMPARE(presented.size(), 0);
    }
    void nativeStaticRhiReplacementUsesSubmittedFrameAndReleasesCpuTile() {
        if (!nativeEnabled()) QSKIP("Requires native D3D11 composition");
        QVERIFY(ui::ImageView::rhiCanvasSupported());
        auto owner = std::make_shared<ImageOwner>(); QImage image = source(owner, {800, 600});
        image.setDevicePixelRatio(2); // Source metadata must not double the transform.
        const auto small = preview(image);
        QTransform orientation; orientation.rotate(90); orientation.scale(-1, 1);
        const auto golden = image.transformed(orientation).copy();
        auto proof = core::ExactImageBackingProof::create(image); QVERIFY(proof.succeeded());
        ui::ImageView view; view.setRhiCanvasEnabled(true); place(view);
        QVERIFY(QTest::qWaitForWindowExposed(&view)); view.setImage(image);
        view.setOrientation(90, true, false); view.setZoom(1.0); view.setCenter({300, 400});
        QTRY_VERIFY(view.rhiCanvasActive());
        auto* rhi = view.findChild<ui::RhiResidencyWidget*>(); QVERIFY(rhi);
        QVERIFY(!rhi->cpuTile().isNull()); const auto oldGeneration = rhi->generation();
        const auto oldRevision = rhi->presentationRevision();
        const auto center = view.center(); const auto token = view.sourcePresentationToken();
        QSignalSpy presented(&view, &ui::ImageView::exactSourcePresented);
        rhi->setUpdatesEnabled(false);
        QVERIFY(view.tryReplaceSourceWithExactBacking(*proof.proof, small, token, 1));
        QCOMPARE(presented.size(), 0); QVERIFY(rhi->cpuTile().isNull());
        QVERIFY(rhi->generation() != oldGeneration); QVERIFY(rhi->presentationRevision() != oldRevision);
        rhi->frameSubmitted(oldGeneration, rhi->presentationRevision());
        rhi->frameSubmitted(rhi->generation(), oldRevision);
        QTest::qWait(40); // Deliver queued notifications without submitting any new GPU frame.
        QCOMPARE(presented.size(), 0); // Neither an old generation nor revision opens the barrier.
        rhi->setUpdatesEnabled(true);
        image = {}; proof = {};
        QTRY_COMPARE(presented.size(), 1); QTRY_COMPARE(owner->live.load(), 0);
        QVERIFY(view.rhiCanvasActive()); QVERIFY(rhi->pyramidSource());
        QCOMPARE(view.sourcePresentationToken(), token); QCOMPARE(view.rotation(), 90); QVERIFY(view.flippedH());
        QCOMPARE(view.zoom(), 1.0); QVERIFY(QLineF(center, view.center()).length() <= 1.5);
        const auto capture = rhi->grabRenderedImage(); QVERIFY(!capture.isNull());
        const QPoint sample = view.mapFromScene(QPoint(200, 200));
        const QPoint pixel(qRound(sample.x() * qreal(capture.width()) / rhi->width()),
                           qRound(sample.y() * qreal(capture.height()) / rhi->height()));
        QVERIFY(capture.valid(pixel)); QVERIFY(closeColor(capture.pixelColor(pixel), golden.pixelColor(200, 200)));
    }
    void nativeBackendFailureFallsBackBeforeAcknowledgement() {
        if (!nativeEnabled()) QSKIP("Requires native D3D11 composition");
        QVERIFY(ui::ImageView::rhiCanvasSupported());
        auto owner = std::make_shared<ImageOwner>(); QImage image = source(owner, {800, 600});
        const auto small = preview(image);
        auto proof = core::ExactImageBackingProof::create(image); QVERIFY(proof.succeeded());
        ui::ImageView view; view.setRhiCanvasEnabled(true); place(view);
        QVERIFY(QTest::qWaitForWindowExposed(&view)); view.setImage(image); QTRY_VERIFY(view.rhiCanvasActive());
        auto* rhi = view.findChild<ui::RhiResidencyWidget*>(); QVERIFY(rhi);
        QSignalSpy presented(&view, &ui::ImageView::exactSourcePresented);
        QVERIFY(view.tryReplaceSourceWithExactBacking(*proof.proof, small, view.sourcePresentationToken(), 1));
        rhi->renderFailed(rhi->generation(), QStringLiteral("injected rendering failure"));
        QVERIFY(!view.rhiCanvasActive()); QCOMPARE(presented.size(), 0);
        image = {}; proof = {};
        QTRY_COMPARE(presented.size(), 1); QTRY_COMPARE(owner->live.load(), 0);
        QVERIFY(rhi->cpuTile().isNull()); QCOMPARE(rhi->sourceTextureBytes(), 0);
        // Read actual desktop composition, not GetDC(hwnd)'s stale GDI surface.
        const QPoint origin = view.mapToGlobal(QPoint()) - view.screen()->geometry().topLeft();
        const QImage capture = view.screen()->grabWindow(0, origin.x(), origin.y(), view.width(), view.height()).toImage();
        QVERIFY(!capture.isNull());
        const auto point = view.viewport()->mapTo(&view, view.mapFromScene(QPoint(200, 150)));
        const QPoint pixel(qRound(point.x() * capture.devicePixelRatio()), qRound(point.y() * capture.devicePixelRatio()));
        QVERIFY(capture.valid(pixel)); QVERIFY(closeColor(capture.pixelColor(pixel), Qt::red));
    }
};
QTEST_MAIN(ImageViewBackingTest)
#include "ImageViewBackingTest.moc"
