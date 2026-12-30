#include "RhiResidencyWidget.h"
#include "ImageView.h"
#include "PyramidRenderer.h"
#include "UmaImageAllocator.h"
#include "janus/ui/GpuProbe.h"
#include "NativeWindowCapture.h"

#include <QColorSpace>
#include <QDir>
#include <QEvent>
#include <QLabel>
#include <QPainter>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <qrhiwidget.h>
#include <limits>
#include <vector>

using Widget = janus::ui::RhiResidencyWidget;
using Result = Widget::ReadbackResult;
using janus::ui::PyramidRenderer;

namespace {
class TileProvider final : public janus::core::IImagePyramid {
public:
    QList<QSize> sizes{{48000, 32000}, {16000, 10667}, {5333, 3556}, {1778, 1185}, {593, 395}};
    QColor color{200, 30, 60, 128};
    bool patterned = false;
    bool deep = false;
    bool failReads = false;
    mutable std::atomic_int calls{0}, fullReads{0};
    QList<QSize> levelSizes() const override { return sizes; }
    QImage readRegion(int level, const QRect &region, const std::atomic_bool *cancel) const override
    {
        ++calls;
        if (region.width() > 258 || region.height() > 258
            || !QRect(QPoint(), sizes.value(level)).contains(region)) {
            ++fullReads;
            return {};
        }
        if (failReads || (cancel && cancel->load()))
            return {};
        QImage result(region.size(), deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32_Premultiplied);
        if (deep)
            result.setColorSpace(QColorSpace::DisplayP3);
        if (!patterned) {
            result.fill(color);
        } else {
            for (int y = 0; y < result.height(); ++y)
                for (int x = 0; x < result.width(); ++x) {
                    const int sx = x + region.x(), sy = y + region.y();
                    result.setPixelColor(x, y, deep
                        ? QColor::fromRgba64(quint16((sx % 64) * 4 * 257 + 13),
                            quint16((sy % 64) * 4 * 257 + 17), 43719, sx % 17 == 0 ? 0 : 32768)
                        : QColor((sx % 64) * 4, (sy % 64) * 4, 170, sx % 17 == 0 ? 0 : 128));
                }
        }
        return result;
    }
};

QImage overviewFor(const QColor &color)
{
    QImage overview(96, 64, QImage::Format_ARGB32_Premultiplied);
    overview.fill(color);
    return overview;
}

QImage pattern()
{
    QImage image(8, 8, QImage::Format_RGBA8888);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            image.setPixelColor(x, y, y < 4 ? (x < 4 ? QColor(255, 0, 0) : QColor(0, 255, 0))
                                          : (x < 4 ? QColor(0, 0, 255) : QColor(240, 160, 80, 128)));
    image.setColorSpace(QColorSpace::DisplayP3);
    image.setDotsPerMeterX(3780);
    image.setDotsPerMeterY(4724);
    image.setDevicePixelRatio(1.5);
    return image;
}

Result resultFor(const QSignalSpy &spy, quint64 id)
{
    for (const auto &args : spy)
        if (args.at(0).toULongLong() == id)
            return qvariant_cast<Result>(args.at(2));
    return {};
}

int countFor(const QSignalSpy &spy, quint64 id)
{
    int count = 0;
    for (const auto &args : spy)
        count += args.at(0).toULongLong() == id;
    return count;
}

bool nativeEnabled()
{
#ifdef Q_OS_WIN
    return qEnvironmentVariableIntValue("JANUS_TEST_NATIVE_RHI") == 1
        && QGuiApplication::platformName() == QStringLiteral("windows");
#else
    return false;
#endif
}

bool nativeReadbackEnabled()
{
#if defined(Q_OS_WIN)
    return nativeEnabled();
#elif defined(Q_OS_MACOS)
    return qEnvironmentVariableIntValue("JANUS_TEST_NATIVE_RHI") == 1
        && QGuiApplication::platformName() == QStringLiteral("cocoa");
#else
    return false;
#endif
}

Widget::Backend nativeReadbackBackend()
{
#ifdef Q_OS_MACOS
    return Widget::Backend::Metal;
#else
    return Widget::Backend::Direct3D11;
#endif
}

QColor logicalPixel(const QImage &image, const QSize &logicalSize, const QPoint &point)
{
    return image.pixelColor(qRound(point.x() * image.width() / qreal(logicalSize.width())),
                            qRound(point.y() * image.height() / qreal(logicalSize.height())));
}

QImage desktopCapture(QWidget &window)
{
    return janus::test::captureNativeWindowClient(window);
}
} // namespace

class RhiResidencyWidgetTest final : public QObject {
    Q_OBJECT
private slots:
    void pyramidSourceAndReadbackContracts()
    {
        Widget widget;
        auto renderer = std::make_unique<PyramidRenderer>();
        auto provider = std::make_shared<TileProvider>();
        renderer->setSource(provider, overviewFor(provider->color));
        QVERIFY(widget.setPyramidSource(renderer.get()));
        QCOMPARE(widget.pyramidSource(), renderer.get());
        QCOMPARE(widget.pyramidDiagnostics().sourceGeneration, renderer->generation());
        QVERIFY(widget.cpuTile().isNull());
        QVERIFY(!widget.readbackTile().succeeded());
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 request = widget.requestReadback();
        QTRY_COMPARE(completed.size(), 1);
        QCOMPARE(resultFor(completed, request).status, Result::Status::Failed);
        QVERIFY(resultFor(completed, request).error.contains(QStringLiteral("tiled mode")));
        QCOMPARE(widget.pendingReadbackCount(), 0);
        widget.setPyramidCacheBudget(1);
        widget.setPyramidUploadBudget(1);
        QVERIFY(widget.pyramidDiagnostics().budgetBytes >= 2 * 258ll * 258 * 4);
        QCOMPARE(widget.pyramidDiagnostics().uploadBudgetBytes, 258ll * 258 * 4);
        const quint64 generation = widget.generation();
        renderer->clear();
        QVERIFY(widget.generation() > generation);
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
        QCOMPARE(widget.sourceTextureBytes(), qint64(0));
        renderer.reset();
        QVERIFY(!widget.pyramidSource());
        widget.setTile(pattern());
        QVERIFY(!widget.pyramidSource());
        QVERIFY(widget.readbackTile().succeeded());
        QVERIFY(widget.setPyramidSource(nullptr));
        QVERIFY(widget.cpuTile().isNull());
        QCOMPARE(provider->calls.load(), 0);
    }

    void sourceAdmissionAndTransformValidation()
    {
        if (QGuiApplication::platformName() != QStringLiteral("windows"))
            QVERIFY(!janus::ui::GpuProbe::d3d11Supported());
        Widget widget;
        QCOMPARE(Widget::maximumSourceBytes(), qint64(64 * 1024 * 1024));
        QCOMPARE(widget.maximumTextureDimension(), 8192);
        QVERIFY(widget.supportsSourceSize(QSize(4096, 4096)));
        QVERIFY(widget.supportsSourceSize(QSize(8192, 2048)));
        QVERIFY(!widget.supportsSourceSize(QSize(8193, 1)));
        QVERIFY(!widget.supportsSourceSize(QSize(4097, 4096)));
        QVERIFY(!widget.supportsSourceSize(QSize(0, 3)));
        QVERIFY(!widget.supportsSourceSize(QSize(INT_MAX, INT_MAX)));
        QTransform valid;
        valid.translate(11, -15);
        valid.rotate(90);
        valid.scale(2.5, -3);
        QVERIFY(widget.setSourceToViewportTransform(valid));
        const quint64 revision = widget.presentationRevision();
        QVERIFY(widget.setSourceToViewportTransform(valid));
        QCOMPARE(widget.presentationRevision(), revision);
        QVERIFY(!widget.setSourceToViewportTransform(QTransform::fromScale(0, 1)));
        QTransform perspective;
        perspective.setMatrix(1, 0, 0.1, 0, 1, 0, 0, 0, 1);
        QVERIFY(!widget.setSourceToViewportTransform(perspective));
        QVERIFY(!widget.setSourceToViewportTransform(
            QTransform::fromTranslate(std::numeric_limits<qreal>::infinity(), 0)));
        QCOMPARE(widget.presentationRevision(), revision);
        widget.resetSourceToViewportTransform();
        QCOMPARE(widget.presentationRevision(), revision + 1);
        QSignalSpy failed(&widget, &Widget::renderFailed);
        QImage oversized(8193, 1, QImage::Format_RGB32);
        oversized.fill(Qt::cyan);
        widget.setTile(oversized);
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
        QCOMPARE(widget.cpuTile().format(), QImage::Format_RGB32);
        QCOMPARE(failed.count(), 0);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.first().first().toULongLong(), widget.generation());
        QVERIFY(!failed.first().at(1).toString().isEmpty());
        QVERIFY(widget.readbackTile().succeeded());
        widget.setTile(pattern());
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::UploadPending);
        QVERIFY(widget.testAttribute(Qt::WA_TransparentForMouseEvents));
    }

    void cpuFallbackAndGenerationAreDeterministic()
    {
        Widget widget;
        QCOMPARE(widget.backend(), Widget::Backend::Null);
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
        QVERIFY(!widget.hardwareAccelerated());
        QVERIFY(widget.activeBackendName().isEmpty());
        QVERIFY(!widget.readbackTile().succeeded());
        const QImage tile = pattern();
        widget.setTile(tile);
        QCOMPARE(widget.generation(), quint64(1));
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::UploadPending);
        const auto fallback = widget.readbackTile();
        QCOMPARE(fallback.source, Widget::ReadbackSource::CpuFallback);
        QVERIFY(fallback.succeeded());
        QCOMPARE(fallback.image, tile);
        QCOMPARE(fallback.image.colorSpace(), tile.colorSpace());
        widget.setTile({});
        QCOMPARE(widget.generation(), quint64(2));
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
        QVERIFY(!widget.readbackTile().succeeded());
    }

    void asynchronousFallbackAndEmptyFailure()
    {
        Widget widget;
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 empty = widget.requestReadback();
        QCOMPARE(completed.count(), 0);
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(resultFor(completed, empty).status, Result::Status::Failed);
        QVERIFY(!resultFor(completed, empty).error.isEmpty());
        const QImage tile = pattern();
        widget.setTile(tile);
        const quint64 request = widget.requestReadback();
        QCOMPARE(completed.count(), 1);
        QTRY_COMPARE(completed.count(), 2);
        const auto result = resultFor(completed, request);
        QVERIFY(result.succeeded());
        QCOMPARE(result.source, Widget::ReadbackSource::CpuFallback);
        QCOMPARE(result.image, tile);
        QCOMPARE(result.image.dotsPerMeterX(), tile.dotsPerMeterX());
        QCOMPARE(result.image.dotsPerMeterY(), tile.dotsPerMeterY());
        QCOMPARE(result.image.devicePixelRatio(), tile.devicePixelRatio());
        QCOMPARE(widget.pendingReadbackCount(), 0);
    }

    void cancellationAndSourceChangesCompleteExactlyOnce()
    {
        Widget widget;
        widget.setTile(pattern());
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 canceled = widget.requestReadback();
        widget.cancelReadback(canceled);
        widget.cancelReadback(canceled);
        const quint64 changed = widget.requestReadback();
        widget.setTile(QImage(3, 7, QImage::Format_RGBA8888));
        const quint64 current = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 3);
        QCOMPARE(resultFor(completed, canceled).status, Result::Status::Canceled);
        QCOMPARE(resultFor(completed, changed).status, Result::Status::Canceled);
        QCOMPARE(resultFor(completed, current).image.size(), QSize(3, 7));
        QCOMPARE(countFor(completed, canceled), 1);
        QCOMPARE(countFor(completed, changed), 1);
        for (const auto &args : completed) {
            const quint64 id = args.at(0).toULongLong();
            QCOMPARE(args.at(1).toULongLong(), id == current ? quint64(2) : quint64(1));
        }
        QCoreApplication::processEvents();
        QCOMPARE(completed.count(), 3);
    }

    void queueIsBoundedAndRecovers()
    {
        Widget widget;
        widget.setTile(pattern());
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        QList<quint64> requests;
        for (int i = 0; i < 5; ++i)
            requests << widget.requestReadback();
        QCOMPARE(widget.pendingReadbackCount(), 4);
        QTRY_COMPARE(completed.count(), 5);
        for (int i = 0; i < 4; ++i)
            QVERIFY(resultFor(completed, requests[i]).succeeded());
        QCOMPARE(resultFor(completed, requests.last()).status, Result::Status::Failed);
        const quint64 retry = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 6);
        QVERIFY(resultFor(completed, retry).succeeded());
    }

    void sourceChangeBeforeQueuedSignalCancelsSuccess()
    {
        Widget widget;
        widget.setTile(pattern());
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 request = widget.requestReadback();
        auto *renderer = widget.findChild<QRhiWidget *>();
        QVERIFY(renderer);
        QCoreApplication::sendPostedEvents(renderer, QEvent::MetaCall);
        QCOMPARE(completed.count(), 0);
        widget.setTile({});
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(resultFor(completed, request).status, Result::Status::Canceled);
    }

    void destroyingQueuedRequestDoesNotDeliver()
    {
        int callbacks = 0;
        auto widget = std::make_unique<Widget>();
        widget->setTile(pattern());
        connect(widget.get(), &Widget::readbackFinished, this, [&] { ++callbacks; });
        widget->requestReadback();
        widget.reset();
        QCoreApplication::processEvents();
        QCOMPARE(callbacks, 0);
    }

    void nullResourceLifecycleLocksBackend()
    {
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Null));
        widget.setTile(pattern());
        widget.resize(64, 64);
        QVERIFY(widget.grabRenderedImage().isNull());
        widget.show();
        QCoreApplication::processEvents();
        if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            QVERIFY(widget.activeBackendName().isEmpty());
            QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
            QVERIFY(widget.grabRenderedImage().isNull());
            QVERIFY(!widget.setBackend(Widget::Backend::Direct3D11));
            return;
        }
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        QCOMPARE(widget.activeBackendName(), QStringLiteral("Null"));
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        QVERIFY(!widget.hardwareAccelerated());
        QVERIFY(!widget.setBackend(Widget::Backend::Direct3D11));
        QCOMPARE(widget.backend(), Widget::Backend::Null);
        // Synchronous access never claims a hardware texture read.
        QCOMPARE(widget.readbackTile().source, Widget::ReadbackSource::CpuFallback);
        widget.setTile({});
        widget.grabRenderedImage();
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
    }

    void d3d11RendersImageAndResizes()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        QVERIFY(janus::ui::GpuProbe::d3d11Supported());
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        widget.setTile(pattern());
        widget.resize(256, 128);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        const QImage frame = widget.grabRenderedImage();
        QVERIFY(!frame.isNull());
        QCOMPARE(widget.activeBackendName(), QStringLiteral("D3D11"));
        qInfo() << "D3D11 adapter:" << widget.adapterName() << "hardware:" << widget.hardwareAccelerated();
        QVERIFY(!widget.adapterName().isEmpty());
        if (qEnvironmentVariableIntValue("QSG_RHI_PREFER_SOFTWARE_RENDERER") == 1)
            QVERIFY(!widget.hardwareAccelerated());
        QCOMPARE(frame.format(), QImage::Format_RGBA8888_Premultiplied);
        QCOMPARE(frame.pixelColor(frame.width() / 2 - frame.height() / 4, frame.height() / 4), QColor(Qt::red));
        QCOMPARE(frame.pixelColor(frame.width() / 2 + frame.height() / 4, frame.height() / 4), QColor(Qt::green));
        QCOMPARE(frame.pixelColor(frame.width() / 2 - frame.height() / 4, 3 * frame.height() / 4), QColor(Qt::blue));
        const QColor alpha = frame.pixelColor(frame.width() / 2 + frame.height() / 4, 3 * frame.height() / 4);
        QVERIFY(qAbs(alpha.red() - 240) <= 1);
        QVERIFY(qAbs(alpha.green() - 160) <= 1);
        QVERIFY(qAbs(alpha.blue() - 80) <= 1);
        QCOMPARE(alpha.alpha(), 128);
        QCOMPARE(frame.pixelColor(1, frame.height() / 2).alpha(), 0);
        const QString captureDir = qEnvironmentVariable("JANUS_RHI_CAPTURE_DIR");
        if (!captureDir.isEmpty()) {
            QVERIFY(QDir().mkpath(captureDir));
            QVERIFY(frame.save(QDir(captureDir).filePath(QStringLiteral("d3d11-landscape.png"))));
        }
        QVERIFY(!widget.setBackend(Widget::Backend::OpenGL));
        widget.resize(128, 256);
        const QImage portrait = widget.grabRenderedImage();
        QVERIFY(portrait.height() > portrait.width());
        QCOMPARE(portrait.pixelColor(portrait.width() / 2, 1).alpha(), 0);
        QCOMPARE(portrait.pixelColor(portrait.width() / 4, portrait.height() / 2 - portrait.width() / 4), QColor(Qt::red));
        QVERIFY(widget.sourceTextureBytes() > 0);
        widget.hide();
        widget.setTile({});
        QCOMPARE(widget.sourceTextureBytes(), qint64(0));
    }

    void d3d11PyramidBudgetPanAndReplacement()
    {
        if (!nativeEnabled())
            QSKIP("Native D3D11 validation requires JANUS_TEST_NATIVE_RHI=1 and windows.");
        auto renderer = std::make_unique<PyramidRenderer>();
        auto provider = std::make_shared<TileProvider>();
        renderer->setCacheBudget(300000); // only one cached display tile
        renderer->setSource(provider, overviewFor(provider->color));
        // Preheat before the GPU consumer exists: center tiles get evicted,
        // and the scheduler deliberately will not decode them again forever.
        renderer->requestViewport(QRectF(1000, 1000, 640, 480), 1);
        QTRY_COMPARE_WITH_TIMEOUT(renderer->inFlight(), 0, 5000);
        QCOMPARE(renderer->cacheCount(), 1);
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        widget.resize(640, 480);
        widget.setPyramidCacheBudget(800ll * 1024);
        widget.setPyramidUploadBudget(1); // clamps to exactly one maximum tile
        QVERIFY(widget.setPyramidSource(renderer.get()));
        QVERIFY(widget.setSourceToViewportTransform(QTransform::fromTranslate(-1000, -1000)));
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_VERIFY_WITH_TIMEOUT(widget.pyramidDiagnostics().drawableTiles > 0, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(renderer->inFlight(), 0, 5000);
        QTest::qWait(100);
        auto diagnostics = widget.pyramidDiagnostics();
        QVERIFY(diagnostics.residentBytes > 0);
        QVERIFY(diagnostics.residentBytes <= diagnostics.budgetBytes);
        QVERIFY(diagnostics.maximumFrameUploadBytes <= diagnostics.uploadBudgetBytes);
        QVERIFY(diagnostics.maximumFrameUploadBytes > 0);
        QVERIFY(diagnostics.residentTiles < diagnostics.visibleTiles);
        const quint64 uploads = diagnostics.totalUploads;
        const int reads = provider->calls.load();
        widget.grabRenderedImage();
        QTest::qWait(100);
        QCOMPARE(widget.pyramidDiagnostics().totalUploads, uploads);
        QCOMPARE(provider->calls.load(), reads);
        QVERIFY(widget.setSourceToViewportTransform(QTransform::fromTranslate(-30000, -20000)));
        QTRY_VERIFY_WITH_TIMEOUT(widget.pyramidDiagnostics().totalUploads > uploads, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(renderer->inFlight(), 0, 5000);
        diagnostics = widget.pyramidDiagnostics();
        QVERIFY(diagnostics.residentBytes <= diagnostics.budgetBytes);
        QVERIFY(diagnostics.maximumFrameUploadBytes <= diagnostics.uploadBudgetBytes);
        QCOMPARE(provider->fullReads.load(), 0);
        QVERIFY(provider->calls.load() > reads);
        auto next = std::make_shared<TileProvider>();
        next->color = QColor(30, 170, 220, 128);
        renderer->setSource(next, overviewFor(QColor(80, 80, 80, 128)));
        QCOMPARE(widget.pyramidDiagnostics().residentBytes, qint64(0));
        QCOMPARE(widget.sourceTextureBytes(), qint64(0));
        QCOMPARE(widget.pyramidDiagnostics().sourceGeneration, renderer->generation());
        QTRY_VERIFY_WITH_TIMEOUT(widget.pyramidDiagnostics().drawableTiles > 0, 5000);
        const QImage frame = widget.grabRenderedImage();
        bool detailedPixelsFound = false;
        for (int y = 16; y < frame.height(); y += 32)
            for (int x = 16; x < frame.width(); x += 32) {
                const QColor current = frame.pixelColor(x, y);
                QCOMPARE(current.alpha(), 128); // never alpha-over overview
                QVERIFY(qAbs(current.red() - provider->color.red()) > 10); // no stale red source tiles
                if (qAbs(current.red() - next->color.red()) <= 1
                    && qAbs(current.green() - next->color.green()) <= 1)
                    detailedPixelsFound = true;
            }
        QVERIFY(detailedPixelsFound); // cannot pass using the gray overview alone
        QCOMPARE(next->fullReads.load(), 0);
        // Missing overview and failed detail reads still leave the checker
        // confined to the transformed source, with the surrounding stage.
        auto unavailable = std::make_shared<TileProvider>();
        unavailable->failReads = true;
        renderer->setSource(unavailable);
        QTransform small;
        small.translate(16, 16);
        small.scale(0.001, 0.001);
        QVERIFY(widget.setSourceToViewportTransform(small));
        const QColor stage(10, 20, 30), checkerA(80, 90, 100), checkerB(150, 160, 170);
        widget.setCanvasBackground(stage, true, checkerA, checkerB, 16);
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        const QImage emptyFrame = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(emptyFrame, widget.size(), {4, 4}), stage);
        QCOMPARE(logicalPixel(emptyFrame, widget.size(), {20, 20}), checkerA);
        QCOMPARE(logicalPixel(emptyFrame, widget.size(), {36, 20}), checkerB);
        QCOMPARE(widget.pyramidDiagnostics().drawableTiles, 0);
        QCOMPARE(unavailable->fullReads.load(), 0);
        widget.hide();
        renderer.reset();
        QVERIFY(!widget.pyramidSource());
        QCOMPARE(widget.sourceTextureBytes(), qint64(0));
        QCOMPARE(widget.pyramidDiagnostics().residentBytes, qint64(0));
    }

    void d3d11PyramidHalosRotationAndDpr()
    {
        if (!nativeEnabled())
            QSKIP("Native D3D11 validation requires JANUS_TEST_NATIVE_RHI=1 and windows.");
        auto provider = std::make_shared<TileProvider>();
        provider->sizes = {{1600, 1100}, {533, 367}, {180, 120}};
        provider->patterned = true;
        provider->deep = true; // source precision/ICC stay in the CPU region cache
        PyramidRenderer renderer;
        renderer.setSource(provider, overviewFor(QColor(255, 0, 0, 128)));
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        widget.resize(600, 600);
        widget.setPyramidCacheBudget(8ll * 1024 * 1024);
        widget.setPyramidUploadBudget(1024 * 1024);
        QVERIFY(widget.setPyramidSource(&renderer));
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTransform orientation;
        orientation.rotate(90);
        orientation.scale(-1, 1);
        orientation = QImage::trueMatrix(orientation, 1600, 1100);
        const qreal scale = 0.3 / widget.devicePixelRatioF();
        QTransform display;
        display.translate(30, 25);
        display.scale(scale, scale);
        const QTransform transform = orientation * display;
        QVERIFY(widget.setSourceToViewportTransform(transform));
        QTRY_VERIFY_WITH_TIMEOUT(!renderer.visibleTiles().isEmpty()
            && renderer.visibleTiles().first().key.level == 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(widget.pyramidDiagnostics().drawableTiles
            == widget.pyramidDiagnostics().visibleTiles, 5000);
        bool horizontalBoundary = false;
        bool verticalBoundary = false;
        for (const auto &tile : renderer.visibleTiles()) {
            QCOMPARE(tile.key.level, 1);
            horizontalBoundary |= tile.coreRect.x() == 256;
            verticalBoundary |= tile.coreRect.y() == 256;
        }
        QVERIFY(horizontalBoundary && verticalBoundary);
        const QImage frame = widget.grabRenderedImage();
        const QImage framePremul = frame.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const qreal dpr = frame.width() / qreal(widget.width());
        qInfo() << "Tiled viewport DPR:" << dpr << "physical source scale:" << scale * dpr;
        QImage oracle(frame.size(), QImage::Format_ARGB32_Premultiplied);
        oracle.setDevicePixelRatio(dpr);
        oracle.fill(Qt::transparent);
        {
            QPainter painter(&oracle);
            painter.setWorldTransform(transform);
            renderer.paint(&painter, QRectF(0, 0, 1600, 1100), scale * dpr);
        }
        // Non-power-of-two level ratios and quarter-turn+flip put the 256
        // boundary on fractional screen coordinates. Compare premul values
        // around both seams against the existing CPU tile renderer.
        for (const QPointF sourcePoint : {QPointF(256.0 * 1600 / 533, 100.0 * 1100 / 367),
                                         QPointF(100.0 * 1600 / 533, 256.0 * 1100 / 367)}) {
            const QPoint center = (transform.map(sourcePoint) * dpr).toPoint();
            for (int dy = -4; dy <= 4; ++dy)
                for (int dx = -4; dx <= 4; ++dx) {
                    const QPoint point = center + QPoint(dx, dy);
                    const QRgb actual = framePremul.pixel(point);
                    const QRgb expected = oracle.pixel(point);
                    QVERIFY2(qAbs(qAlpha(actual) - qAlpha(expected)) <= 3,
                        qPrintable(QStringLiteral("alpha seam at %1,%2: %3 != %4")
                            .arg(point.x()).arg(point.y()).arg(qAlpha(actual)).arg(qAlpha(expected))));
                    QVERIFY(qAbs(qRed(actual) - qRed(expected)) <= 3);
                    QVERIFY(qAbs(qGreen(actual) - qGreen(expected)) <= 3);
                    QVERIFY(qAbs(qBlue(actual) - qBlue(expected)) <= 3);
                }
        }
        QCOMPARE(provider->fullReads.load(), 0);
        QVERIFY(widget.pyramidDiagnostics().maximumFrameUploadBytes <= widget.pyramidDiagnostics().uploadBudgetBytes);
        renderer.requestRegion(QRect(10, 10, 2, 2));
        QTRY_VERIFY(!renderer.cachedRegion(QRect(10, 10, 2, 2)).isNull());
        const QImage rawRegion = renderer.cachedRegion(QRect(10, 10, 2, 2));
        QCOMPARE(rawRegion.format(), QImage::Format_RGBA64);
        QCOMPARE(rawRegion.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        QCOMPARE(rawRegion.pixelColor(0, 0).rgba64().red(), quint16(40 * 257 + 13));
        QVERIFY(!widget.readbackTile().succeeded());
        // Virtual source coordinates beyond float's exact-integer range must
        // still address individual pixels without allocating a huge raster.
        auto huge = std::make_shared<TileProvider>();
        huge->sizes = {{17000000, 512}};
        huge->patterned = true;
        renderer.setSource(huge);
        widget.resize(320, 128);
        constexpr int originX = 16777217;
        QTransform oneToOne;
        oneToOne.scale(1 / widget.devicePixelRatioF(), 1 / widget.devicePixelRatioF());
        oneToOne.translate(-originX, -40);
        QVERIFY(widget.setSourceToViewportTransform(oneToOne));
        QTRY_VERIFY_WITH_TIMEOUT(widget.pyramidDiagnostics().visibleTiles > 0
            && widget.pyramidDiagnostics().drawableTiles == widget.pyramidDiagnostics().visibleTiles, 5000);
        const QImage precise = widget.grabRenderedImage();
        for (int x : {10, 253, 254, 255, 256}) {
            const int sx = originX + x;
            const QColor actual = precise.pixelColor(x, 10);
            QCOMPARE(actual.alpha(), sx % 17 == 0 ? 0 : 128);
            if (actual.alpha()) {
                QVERIFY(qAbs(actual.red() - (sx % 64) * 4) <= 1);
                QVERIFY(qAbs(actual.green() - 200) <= 1);
            }
        }
        QCOMPARE(huge->fullReads.load(), 0);
    }

    void d3d11TransparentEdgeHasNoHalo()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        QImage source(2, 1, QImage::Format_RGBA8888);
        source.setPixelColor(0, 0, QColor(0, 0, 255, 255));
        source.setPixelColor(1, 0, QColor(255, 0, 0, 0));
        widget.setTile(source);
        widget.resize(128, 64);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        const QImage frame = widget.grabRenderedImage();
        QVERIFY(!frame.isNull());
        const QColor edge = frame.pixelColor(frame.width() / 2, frame.height() / 2);
        QVERIFY(edge.alpha() > 80 && edge.alpha() < 180);
        QCOMPARE(edge.red(), 0);
        QCOMPARE(edge.green(), 0);
        QVERIFY(edge.blue() >= 254);
    }

    void d3d11SourceTransformAndFrames()
    {
        if (!nativeEnabled())
            QSKIP("Native D3D11 validation requires JANUS_TEST_NATIVE_RHI=1 and windows.");
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        widget.resize(160, 128);
        const QImage source = pattern(); // DPR=1.5 must not shrink source coordinates.
        widget.setTile(source);
        QTransform transform;
        transform.translate(20, 16);
        transform.scale(10, 10);
        QVERIFY(widget.setSourceToViewportTransform(transform));
        QSignalSpy submitted(&widget, &Widget::frameSubmitted);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_VERIFY(!submitted.isEmpty());
        QCOMPARE(submitted.last().at(0).toULongLong(), widget.generation());
        QCOMPARE(submitted.last().at(1).toULongLong(), widget.presentationRevision());
        QImage frame = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(frame, widget.size(), {40, 36}), QColor(Qt::red));
        QCOMPARE(logicalPixel(frame, widget.size(), {80, 36}), QColor(Qt::green));
        QCOMPARE(logicalPixel(frame, widget.size(), {40, 76}), QColor(Qt::blue));
        QCOMPARE(logicalPixel(frame, widget.size(), {3, 3}).alpha(), 0);
        const quint64 generation = widget.generation();
        QTransform orientation;
        orientation.rotate(90);
        orientation.scale(-1, 1);
        orientation = QImage::trueMatrix(orientation, source.width(), source.height());
        QTransform display;
        display.translate(35, 24);
        display.scale(8, 8);
        submitted.clear();
        QVERIFY(widget.setSourceToViewportTransform(orientation * display));
        const quint64 revision = widget.presentationRevision();
        QTRY_VERIFY(!submitted.isEmpty());
        QCOMPARE(widget.generation(), generation);
        QCOMPARE(submitted.last().at(1).toULongLong(), revision);
        frame = widget.grabRenderedImage();
        for (const QPoint sourcePoint : {QPoint(2, 2), QPoint(6, 2), QPoint(2, 6)}) {
            const QPoint target = display.map(orientation.map(QPointF(sourcePoint))).toPoint();
            QCOMPARE(logicalPixel(frame, widget.size(), target), source.pixelColor(sourcePoint));
        }
        // Queued notifications for a discarded presentation/source must never
        // masquerade as the new one. The next real frame identifies both IDs.
        submitted.clear();
        widget.setTile(source);
        widget.setTile(source.flipped(Qt::Horizontal));
        QTRY_VERIFY(!submitted.isEmpty());
        for (const auto &args : submitted)
            QCOMPARE(args.first().toULongLong(), widget.generation());
    }

    void d3d11CanvasBackgroundAndOverlay()
    {
        if (!nativeEnabled())
            QSKIP("Native D3D11 validation requires JANUS_TEST_NATIVE_RHI=1 and windows.");
        QWidget parent;
        parent.setWindowFlag(Qt::WindowStaysOnTopHint, true);
        parent.resize(160, 128);
        parent.move(parent.screen()->availableGeometry().center() - QPoint(80, 64));
        Widget widget(&parent);
        widget.setGeometry(parent.rect());
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        QImage source(8, 8, QImage::Format_RGBA8888);
        source.fill(QColor(250, 0, 0, 0));
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                source.setPixelColor(x, y, QColor(200, 0, 0, 128));
        widget.setTile(source);
        QTransform transform;
        transform.translate(32, 16);
        transform.scale(8, 8);
        QVERIFY(widget.setSourceToViewportTransform(transform));
        const QColor stage(20, 30, 40), checkerA(100, 120, 140), checkerB(180, 160, 140);
        widget.setCanvasBackground(stage, true, checkerA, checkerB, 8, QPointF(32, 16));
        QLabel overlay(&parent);
        overlay.setGeometry(48, 32, 20, 20);
        overlay.setStyleSheet(QStringLiteral("background: #00ff00;"));
        overlay.raise();
        QSignalSpy submitted(&widget, &Widget::frameSubmitted);
        parent.show();
        parent.raise();
        parent.activateWindow();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        QTRY_VERIFY(!submitted.isEmpty());
        const QImage frame = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(frame, widget.size(), {3, 3}), stage);
        QCOMPARE(logicalPixel(frame, widget.size(), {68, 20}), checkerA);
        QCOMPARE(logicalPixel(frame, widget.size(), {76, 20}), checkerB);
        const QColor mixed = logicalPixel(frame, widget.size(), {36, 20});
        QVERIFY(qAbs(mixed.red() - 150) <= 1);
        QVERIFY(qAbs(mixed.green() - 60) <= 1);
        QVERIFY(qAbs(mixed.blue() - 70) <= 1);
        QCOMPARE(mixed.alpha(), 255);
        // Capture the real composed native window, not grabFramebuffer's
        // isolated texture: normal QWidget overlays must remain above RHI.
        QTest::qWait(100);
        const QImage composed = desktopCapture(parent);
        QVERIFY(!composed.isNull());
        QCOMPARE(logicalPixel(composed, parent.size(), {56, 40}), QColor(Qt::green));
        QCOMPARE(logicalPixel(composed, parent.size(), {3, 3}), stage);
        const QString captureDir = qEnvironmentVariable("JANUS_RHI_CAPTURE_DIR");
        if (!captureDir.isEmpty()) {
            QVERIFY(QDir().mkpath(captureDir));
            QVERIFY(composed.save(QDir(captureDir).filePath(QStringLiteral("d3d11-canvas-overlay.png"))));
        }
        overlay.hide();
        const auto exposedPixel = [&] {
            return logicalPixel(desktopCapture(parent), parent.size(), {56, 40});
        };
        QTRY_COMPARE_WITH_TIMEOUT(exposedPixel(), logicalPixel(frame, widget.size(), {56, 40}), 3000);
        widget.setCanvasBackground(stage, false, checkerA, checkerB, 8);
        const QImage plain = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(plain, widget.size(), {68, 20}), stage);
        widget.resetCanvasBackground();
        const QImage transparent = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(transparent, widget.size(), {68, 20}).alpha(), 0);
    }

    void d3d11AsyncReadbackPreservesSource()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        QImage tile = pattern();
        // Invisible RGB under alpha zero must survive source readback too.
        tile.setPixelColor(0, 0, QColor(21, 43, 65, 0));
        widget.setTile(tile);
        widget.resize(96, 96);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 request = widget.requestReadback();
        QCOMPARE(completed.count(), 0);
        // No grabFramebuffer or finish: normal render frames must drive this.
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 4000);
        const auto result = resultFor(completed, request);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(result.source, Widget::ReadbackSource::RhiTexture);
        QCOMPARE(result.image, tile);
        QCOMPARE(result.image.colorSpace(), tile.colorSpace());
        QCOMPARE(result.image.dotsPerMeterX(), tile.dotsPerMeterX());
        QCOMPARE(result.image.dotsPerMeterY(), tile.dotsPerMeterY());
        QCOMPARE(result.image.devicePixelRatio(), tile.devicePixelRatio());
        QCOMPARE(widget.pendingReadbackCount(), 0);
        widget.hide();
        const quint64 hidden = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 2);
        QCOMPARE(resultFor(completed, hidden).source, Widget::ReadbackSource::CpuFallback);
    }

    void d3d11CancelReplaceAndDestroy()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        auto widget = std::make_unique<Widget>();
        QVERIFY(widget->setBackend(Widget::Backend::Direct3D11));
        widget->setTile(pattern());
        widget->resize(96, 96);
        widget->show();
        QVERIFY(QTest::qWaitForWindowExposed(widget.get()));
        QTRY_COMPARE(widget->residencyState(), Widget::ResidencyState::TextureResident);
        QSignalSpy completed(widget.get(), &Widget::readbackFinished);
        auto *renderer = widget->findChild<QRhiWidget *>();
        QVERIFY(renderer);
        bool submittedFrame = false;
        QImage next(15, 7, QImage::Format_RGBA8888);
        next.fill(Qt::cyan);
        const quint64 canceled = widget->requestReadback();
        const quint64 stale = widget->requestReadback();
        const auto cancelConnection = connect(renderer, &QRhiWidget::frameSubmitted,
            widget.get(), [&] {
                if (submittedFrame)
                    return;
                submittedFrame = true;
                widget->cancelReadback(canceled);
                widget->setTile(next);
            });
        QTRY_VERIFY_WITH_TIMEOUT(submittedFrame, 4000);
        disconnect(cancelConnection);
        QTRY_COMPARE(completed.count(), 2);
        const quint64 fresh = widget->requestReadback();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 3, 4000);
        QCOMPARE(resultFor(completed, canceled).status, Result::Status::Canceled);
        QCOMPARE(resultFor(completed, stale).status, Result::Status::Canceled);
        QCOMPARE(resultFor(completed, fresh).source, Widget::ReadbackSource::RhiTexture);
        QCOMPARE(resultFor(completed, fresh).image, next);
        QCOMPARE(countFor(completed, canceled), 1);
        QCOMPARE(countFor(completed, stale), 1);
        bool destroyFrame = false;
        connect(renderer, &QRhiWidget::frameSubmitted, widget.get(), [&] {
            if (!destroyFrame) {
                destroyFrame = true;
                // Never destroy a QWidget inside Qt's composition stack.
                QTimer::singleShot(0, this, [&] { widget.reset(); });
            }
        });
        widget->requestReadback();
        QTRY_VERIFY(!widget);
        QVERIFY(destroyFrame);
        QCoreApplication::processEvents();
    }

    void d3d11HiddenRequestTimesOut()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        widget.setTile(pattern());
        widget.resize(64, 64);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 pending = widget.requestReadback();
        widget.hide();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 7000);
        QCOMPARE(resultFor(completed, pending).status, Result::Status::Failed);
        QCOMPARE(countFor(completed, pending), 1);
        QCOMPARE(widget.pendingReadbackCount(), 0);
        const quint64 retry = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 2);
        QVERIFY(resultFor(completed, retry).succeeded());
        QCOMPARE(resultFor(completed, retry).source, Widget::ReadbackSource::CpuFallback);
        widget.show();
        const quint64 visibleRetry = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 3);
        QCOMPARE(resultFor(completed, visibleRetry).source, Widget::ReadbackSource::CpuFallback);
    }

    void softwareOverrideForcesNullRhiAndCpuFallback()
    {
        const bool hadEnv = qEnvironmentVariableIsSet("JANUS_RHI_BACKEND");
        const QByteArray oldEnv = qgetenv("JANUS_RHI_BACKEND");
        const auto restore = qScopeGuard([&] {
            if (hadEnv)
                qputenv("JANUS_RHI_BACKEND", oldEnv);
            else
                qunsetenv("JANUS_RHI_BACKEND");
        });

        qputenv("JANUS_RHI_BACKEND", "software");
        QVERIFY(janus::ui::GpuProbe::isSoftwareBackendOverride());
        QCOMPARE(janus::ui::GpuProbe::preferredRhiBackend(), janus::ui::GpuProbe::RhiBackend::Null);
        QVERIFY(!janus::ui::ImageView::rhiCanvasSupported());

        janus::ui::ImageView view;
        view.setRhiCanvasEnabled(true);
        QVERIFY(!view.rhiCanvasEnabled());
        QVERIFY(!view.rhiCanvasActive());
    }

    void oversizedSourceBoundaryAndNullReadback()
    {
        Widget widget;
        QCOMPARE(Widget::maximumSourceBytes(), qint64(64 * 1024 * 1024));
        QVERIFY(widget.supportsSourceSize(QSize(4096, 4096)));
        QVERIFY(!widget.supportsSourceSize(QSize(4096, 4097)));
        QVERIFY(!widget.supportsSourceSize(QSize(8193, 1)));

        QImage oversized(4097, 4096, QImage::Format_ARGB32);
        QVERIFY(!oversized.isNull());
        QSignalSpy failed(&widget, &Widget::renderFailed);
        widget.setTile(oversized);
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
        QCOMPARE(widget.sourceTextureBytes(), qint64(0));
        QTRY_COMPARE(failed.count(), 1);

        widget.setTile(pattern());
        const Result rb = widget.readbackTile();
        QVERIFY(rb.succeeded());
        QCOMPARE(rb.source, Widget::ReadbackSource::CpuFallback);
        QCOMPARE(rb.image.format(), QImage::Format_RGBA8888);
    }

    void nativeCrossPlatformBackendProbeOrSkip()
    {
        const QString platform = QGuiApplication::platformName();
        if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
            QSKIP("Native cross-platform RHI widget test skipped under offscreen/minimal QPA.");

        const auto preferred = janus::ui::GpuProbe::preferredRhiBackend();
        if (preferred == janus::ui::GpuProbe::RhiBackend::Null)
            QSKIP("No native hardware RHI backend active in this environment.");

        Widget::Backend target = Widget::Backend::Null;
        switch (preferred) {
        case janus::ui::GpuProbe::RhiBackend::Direct3D11: target = Widget::Backend::Direct3D11; break;
        case janus::ui::GpuProbe::RhiBackend::Direct3D12: target = Widget::Backend::Direct3D12; break;
        case janus::ui::GpuProbe::RhiBackend::Metal: target = Widget::Backend::Metal; break;
        case janus::ui::GpuProbe::RhiBackend::Vulkan: target = Widget::Backend::Vulkan; break;
        case janus::ui::GpuProbe::RhiBackend::OpenGL: target = Widget::Backend::OpenGL; break;
        case janus::ui::GpuProbe::RhiBackend::Null: break;
        }
        Widget widget;
        QVERIFY(widget.setBackend(target));
        const QImage src = pattern();
        widget.setTile(src);
        widget.resize(64, 64);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE_WITH_TIMEOUT(widget.residencyState(), Widget::ResidencyState::TextureResident, 5000);
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 id = widget.requestReadback();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
        const Result res = resultFor(completed, id);
        QVERIFY(res.succeeded());
        QCOMPARE(res.image, src);
    }

    void bgraFormatsShareCpuBufferAndRoundTripRhi()
    {
        // Zero-copy CPU tile retention for standard Qt 32-bit BGRA/RGBA layouts.
        QImage argb(16, 12, QImage::Format_ARGB32);
        argb.fill(QColor(210, 90, 45, 255));
        argb.setPixelColor(3, 5, QColor(20, 180, 240, 128));

        QImage argbPremul = argb.convertToFormat(QImage::Format_ARGB32_Premultiplied);

        QImage rgb32(16, 12, QImage::Format_RGB32);
        rgb32.fill(QColor(30, 140, 220));
        // Raw 0x00 high byte in Format_RGB32 must still be treated as opaque RGB.
        reinterpret_cast<QRgb*>(rgb32.scanLine(2))[4] = 0x00AA5533u;

        Widget widget;
        widget.setTile(argb);
        QCOMPARE(widget.cpuTile().constBits(), argb.constBits());
        QCOMPARE(widget.readbackTile().image.format(), QImage::Format_ARGB32);

        widget.setTile(argbPremul);
        QCOMPARE(widget.cpuTile().constBits(), argbPremul.constBits());
        QCOMPARE(widget.readbackTile().image.format(), QImage::Format_ARGB32_Premultiplied);

        widget.setTile(rgb32);
        QCOMPARE(widget.cpuTile().constBits(), rgb32.constBits());
        QCOMPARE(widget.readbackTile().image.format(), QImage::Format_RGB32);

        // Fallback conversion for non-32-bit palette image + null reset boundary.
        QImage indexed(8, 8, QImage::Format_Indexed8);
        indexed.setColorTable({qRgba(255, 10, 20, 255)});
        indexed.fill(0);
        widget.setTile(indexed);
        QCOMPARE(widget.cpuTile().format(), QImage::Format_RGBA8888);
        widget.setTile(QImage());
        QVERIFY(widget.cpuTile().isNull());
        QCOMPARE(widget.sourceTextureBytes(), qint64(0));

        if (!nativeReadbackEnabled())
            return;

        // Native D3D11 / Metal exercises QRhiTexture::BGRA8 zero-swizzle upload + readback,
        // including Format_ARGB32_Premultiplied (no double-premultiplication).
        for (const QImage &candidate : {argb, argbPremul, rgb32}) {
            Widget nativeWidget;
            QVERIFY(nativeWidget.setBackend(nativeReadbackBackend()));
            nativeWidget.setTile(candidate);
            nativeWidget.resize(64, 48);
            nativeWidget.show();
            QVERIFY(QTest::qWaitForWindowExposed(&nativeWidget));
            QTRY_COMPARE_WITH_TIMEOUT(nativeWidget.residencyState(),
                                      Widget::ResidencyState::TextureResident, 5000);
            QSignalSpy completed(&nativeWidget, &Widget::readbackFinished);
            const quint64 reqId = nativeWidget.requestReadback();
            QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
            const Result res = resultFor(completed, reqId);
            QVERIFY(res.succeeded());
            QCOMPARE(res.source, Widget::ReadbackSource::RhiTexture);
            QCOMPARE(res.image.format(), candidate.format());
            QCOMPARE(res.image.size(), candidate.size());
            if (candidate.format() == QImage::Format_ARGB32
                || candidate.format() == QImage::Format_ARGB32_Premultiplied) {
                QCOMPARE(res.image, candidate);
            } else {
                QCOMPARE(res.image.pixelColor(0, 0), QColor(30, 140, 220));
                QCOMPARE(res.image.pixelColor(4, 2), QColor(0xAA, 0x55, 0x33));
            }
        }

        // Also exercise QRhiTexture::RGBA8 premultiplied upload + readback round-trip.
        const QImage rgbaPremul = argb.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        {
            Widget nativeRgbaWidget;
            QVERIFY(nativeRgbaWidget.setBackend(nativeReadbackBackend()));
            nativeRgbaWidget.setTile(rgbaPremul);
            nativeRgbaWidget.resize(64, 48);
            nativeRgbaWidget.show();
            QVERIFY(QTest::qWaitForWindowExposed(&nativeRgbaWidget));
            QTRY_COMPARE_WITH_TIMEOUT(nativeRgbaWidget.residencyState(),
                                      Widget::ResidencyState::TextureResident, 5000);
            QSignalSpy completed(&nativeRgbaWidget, &Widget::readbackFinished);
            const quint64 reqId = nativeRgbaWidget.requestReadback();
            QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
            const Result res = resultFor(completed, reqId);
            QVERIFY(res.succeeded());
            QCOMPARE(res.source, Widget::ReadbackSource::RhiTexture);
            QCOMPARE(res.image.format(), QImage::Format_RGBA8888_Premultiplied);
            QCOMPARE(res.image, rgbaPremul);
        }
    }

    void umaBridgeRejectsUnalignedQImageAndFallsBackCleanly()
    {
        using janus::ui::UmaAllocationInfo;
        using janus::ui::UmaImageAllocator;

        // Invalid dimensions and null pointer boundary checks (FM-05).
        QVERIFY(UmaImageAllocator::allocate(QSize(0, 32), QImage::Format_ARGB32).isNull());
        QVERIFY(UmaImageAllocator::allocate(QSize(32, -1), QImage::Format_ARGB32).isNull());
        QVERIFY(!UmaImageAllocator::lookupAllocation(nullptr));

        // Unaligned external buffer + non-256-byte row stride must never be treated as UMA.
        constexpr int w = 33;
        constexpr int h = 24;
        constexpr int oddStride = w * 4 + 12;
        std::vector<uchar> rawStorage(static_cast<size_t>(oddStride * h + 128), 0);
        uchar *unalignedPtr = rawStorage.data() + 64;
        if ((reinterpret_cast<uintptr_t>(unalignedPtr) % 4096u) == 0u)
            unalignedPtr += 64;

        QImage unalignedView(unalignedPtr, w, h, oddStride, QImage::Format_RGBA8888);
        unalignedView.fill(QColor(35, 145, 215, 255));
        unalignedView.setPixelColor(w - 1, h - 1, QColor(240, 90, 40, 180));
        QVERIFY(!UmaImageAllocator::lookupAllocation(unalignedView.constBits()));

        // Offset pointer inside a genuine UMA buffer (e.g. sub-rect view) must also be rejected.
        QImage genuine = UmaImageAllocator::allocate(QSize(128, 128), QImage::Format_RGBA8888);
        QVERIFY(!genuine.isNull());
        QVERIFY(!UmaImageAllocator::lookupAllocation(genuine.constBits() + 64));

        Widget nullWidget;
        nullWidget.setTile(unalignedView);
        QCOMPARE(nullWidget.residencyState(), Widget::ResidencyState::UploadPending);
        QVERIFY(!nullWidget.isZeroCopyUmaTextureResident());
        const Result cpuRb = nullWidget.readbackTile();
        QVERIFY(cpuRb.succeeded());
        QCOMPARE(cpuRb.image.pixelColor(0, 0), QColor(35, 145, 215, 255));
        QCOMPARE(cpuRb.image.pixelColor(w - 1, h - 1), QColor(240, 90, 40, 180));

        if (!nativeReadbackEnabled())
            return;

        Widget nativeWidget;
        QVERIFY(nativeWidget.setBackend(nativeReadbackBackend()));
        nativeWidget.setTile(unalignedView);
        nativeWidget.resize(64, 48);
        nativeWidget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&nativeWidget));
        QTRY_COMPARE_WITH_TIMEOUT(nativeWidget.residencyState(),
                                  Widget::ResidencyState::TextureResident, 5000);
        QVERIFY(!nativeWidget.isZeroCopyUmaTextureResident());

        QSignalSpy completed(&nativeWidget, &Widget::readbackFinished);
        const quint64 reqId = nativeWidget.requestReadback();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
        const Result res = resultFor(completed, reqId);
        QVERIFY(res.succeeded());
        QCOMPARE(res.source, Widget::ReadbackSource::RhiTexture);
        QCOMPARE(res.image.size(), QSize(w, h));
        QCOMPARE(res.image.pixelColor(0, 0), QColor(35, 145, 215, 255));
        QCOMPARE(res.image.pixelColor(w - 1, h - 1), QColor(240, 90, 40, 180));
    }

    void umaZeroCopySurvivesConcurrentCpuQImageMutationViaCow()
    {
        using janus::ui::UmaAllocationInfo;
        using janus::ui::UmaImageAllocator;

        // 500x300 exercises non-power-of-two width (2000 B payload vs 2048 B aligned row stride)
        // and non-multiple-of-page total payload (614,400 B rounded up to 16 KiB pages).
        const QSize testSize(500, 300);
        const QColor fillCol(42, 168, 224, 255);
        const QColor cornerCol(250, 80, 30, 192);

        QImage umaImg = UmaImageAllocator::allocate(testSize, QImage::Format_ARGB32);
        QVERIFY(!umaImg.isNull());
        umaImg.fill(fillCol);
        umaImg.setPixelColor(testSize.width() - 1, testSize.height() - 1, cornerCol);
        const QImage expectedSnapshot = umaImg.copy();
        const uchar *originalBits = umaImg.constBits();

#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
        QVERIFY(UmaImageAllocator::isSupportedOnHost());
        UmaAllocationInfo info{};
        QVERIFY(UmaImageAllocator::lookupAllocation(originalBits, &info));
        QCOMPARE(reinterpret_cast<uintptr_t>(originalBits) % UmaImageAllocator::hostPageSize(),
                 uintptr_t(0));
        QCOMPARE(umaImg.bytesPerLine() % UmaImageAllocator::kRowAlignmentBytes, 0);
        QCOMPARE(info.allocatedBytes % UmaImageAllocator::hostPageSize(), size_t(0));
        QVERIFY(info.allocatedBytes >= size_t(umaImg.bytesPerLine()) * size_t(umaImg.height()));

        // Already-UMA image is not reallocated; plain large QImage is promoted cleanly.
        const QImage idempotent = UmaImageAllocator::promoteIfEligible(umaImg);
        QCOMPARE(idempotent.constBits(), originalBits);
        QImage plain(testSize, QImage::Format_ARGB32);
        plain.fill(fillCol);
        const QImage promoted = UmaImageAllocator::promoteIfEligible(plain);
        QVERIFY(UmaImageAllocator::lookupAllocation(promoted.constBits()));
#else
        QVERIFY(!UmaImageAllocator::isSupportedOnHost());
        QVERIFY(!UmaImageAllocator::lookupAllocation(originalBits));
#endif

        // Offscreen Null backend COW check.
        {
            QImage callerCopy = umaImg;
            Widget nullWidget;
            nullWidget.setTile(callerCopy);
            QCOMPARE(nullWidget.cpuTile().constBits(), originalBits);
            callerCopy.fill(QColor(255, 0, 255, 255));
            QVERIFY(callerCopy.constBits() != originalBits);
            QCOMPARE(nullWidget.cpuTile().pixelColor(0, 0), fillCol);
            QCOMPARE(nullWidget.cpuTile().pixelColor(testSize.width() - 1, testSize.height() - 1),
                     cornerCol);
        }

        if (!nativeReadbackEnabled())
            return;

        Widget nativeWidget;
        QVERIFY(nativeWidget.setBackend(nativeReadbackBackend()));
        nativeWidget.setTile(umaImg);
        nativeWidget.resize(128, 96);
        nativeWidget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&nativeWidget));
        QTRY_COMPARE_WITH_TIMEOUT(nativeWidget.residencyState(),
                                  Widget::ResidencyState::TextureResident, 5000);

#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
        QVERIFY(nativeWidget.isZeroCopyUmaTextureResident());
#else
        QVERIFY(!nativeWidget.isZeroCopyUmaTextureResident());
#endif

        // FM-06: Mutate the caller's QImage on the CPU while the GPU texture is resident.
        // Qt COW must detach umaImg onto a new buffer while Metal keeps reading originalBits.
        umaImg.fill(QColor(255, 0, 255, 255));
        umaImg.scanLine(0)[0] = 0x11;
        QVERIFY(umaImg.constBits() != originalBits);
        QCOMPARE(nativeWidget.cpuTile().constBits(), originalBits);

        QSignalSpy completed(&nativeWidget, &Widget::readbackFinished);
        const quint64 reqId = nativeWidget.requestReadback();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
        const Result res = resultFor(completed, reqId);
        QVERIFY(res.succeeded());
        QCOMPARE(res.source, Widget::ReadbackSource::RhiTexture);
        QCOMPARE(res.image, expectedSnapshot);

        // Release widget texture + remaining CPU holders and confirm registry cleanup.
        nativeWidget.setTile(QImage());
        QVERIFY(!nativeWidget.isZeroCopyUmaTextureResident());
    }

    void gpuHighDepthLut3dAndGradingPreserveExactSourceReadback()
    {
        // FM-01: Null/disabled backend cleanly handles high-depth & LUT setter calls without crash.
        {
            Widget nullWidget;
            nullWidget.setHighDepthEnabled(true);
            QVERIFY(nullWidget.highDepthEnabled());
            QImage deepSrc(32, 24, QImage::Format_RGBA64);
            deepSrc.fill(QColor(200, 80, 40, 255));
            nullWidget.setTile(deepSrc);
            QCOMPARE(nullWidget.cpuTile().format(), QImage::Format_RGBA16FPx4);
        }

        if (!nativeReadbackEnabled())
            return;

        // FM-02: Active 33^3 Display 3D-LUT + live parametric grading transform rendered output
        // while keeping the underlying RGBA16F GPU source texture 100% untouched on readback.
        Widget w;
        QVERIFY(w.setBackend(nativeReadbackBackend()));
        w.setHighDepthEnabled(true);
        QImage deepSrc(64, 48, QImage::Format_RGBA16FPx4);
        deepSrc.fill(QColor(240, 30, 30, 255));
        deepSrc.setColorSpace(QColorSpace(QColorSpace::SRgb));
        const QByteArray expectedBytes(reinterpret_cast<const char *>(deepSrc.constBits()),
                                       deepSrc.sizeInBytes());

        const auto p3Mon = janus::core::loadDisplayProfileFromBytes(
            QColorSpace(QColorSpace::DisplayP3).iccProfile(), QStringLiteral("P3"));
        const auto lut = janus::core::bakeDisplayColorLut3D(
            QColorSpace(QColorSpace::SRgb), janus::core::HdrTransfer::Sdr,
            {true, true, janus::core::ToneMapMode::Aces}, p3Mon);
        QVERIFY(!lut.isIdentity);

        janus::uikit::GpuLiveGradingParams grading;
        grading.enabled = true;
        grading.brightnessBias = 0.25f;
        grading.contrast = 1.15f;

        w.setDisplayLut3D(lut);
        w.setLiveGradingParams(grading);
        w.setTile(deepSrc);
        w.resize(128, 96);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_COMPARE_WITH_TIMEOUT(w.residencyState(), Widget::ResidencyState::TextureResident, 5000);
        QCOMPARE(w.sourceTextureBytes(), qint64(64) * 48 * 8);
        QCOMPARE(w.activeDisplayLutToken(), lut.cacheToken);

        const QImage renderedGraded = w.grabRenderedImage();
        QVERIFY(!renderedGraded.isNull());
        const QColor centerGraded = renderedGraded.pixelColor(renderedGraded.width() / 2,
                                                              renderedGraded.height() / 2);

        w.clearLiveGradingParams();
        w.clearDisplayLut3D();
        QTest::qWait(60);
        const QImage renderedRaw = w.grabRenderedImage();
        QVERIFY(!renderedRaw.isNull());
        const QColor centerRaw = renderedRaw.pixelColor(renderedRaw.width() / 2,
                                                        renderedRaw.height() / 2);
        QVERIFY(centerGraded != centerRaw);

        // Exact GPU source texture readback while LUT + grading are re-enabled:
        w.setDisplayLut3D(lut);
        w.setLiveGradingParams(grading);
        QSignalSpy completed(&w, &Widget::readbackFinished);
        const quint64 reqId = w.requestReadback();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
        const Result res = resultFor(completed, reqId);
        QVERIFY(res.succeeded());
        QCOMPARE(res.source, Widget::ReadbackSource::RhiTexture);
        QCOMPARE(res.image.format(), QImage::Format_RGBA16FPx4);
        QCOMPARE(QByteArray(reinterpret_cast<const char *>(res.image.constBits()),
                            res.image.sizeInBytes()),
                 expectedBytes);
    }

    void highDepthSourceAdmissionAndToneBlacksParity()
    {
        using janus::ui::UmaImageAllocator;

        // F-B4: 8-Bpp RGBA16FPx4 allocation and UMA promotion support.
        QImage uma16 = UmaImageAllocator::allocate(QSize(300, 200), QImage::Format_RGBA16FPx4);
        QVERIFY(!uma16.isNull());
        QCOMPARE(uma16.format(), QImage::Format_RGBA16FPx4);
        QVERIFY(uma16.bytesPerLine() >= 300 * 8);
#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
        QVERIFY(UmaImageAllocator::lookupAllocation(uma16.constBits()));
        QImage plain16(QSize(500, 300), QImage::Format_RGBA16FPx4);
        plain16.fill(QColor(120, 160, 200, 255));
        const QImage promoted16 = UmaImageAllocator::promoteIfEligible(plain16);
        QVERIFY(UmaImageAllocator::lookupAllocation(promoted16.constBits()));
#endif

        // F-B8: High-depth (8 Bpp RGBA16F) source admission enforces 64 MiB texture byte budget.
        Widget w;
        w.setHighDepthEnabled(true);
        const QImage rgba8AtBudget(4096, 4096, QImage::Format_RGBA8888); // 64 MiB
        const QImage deepAtBudget(4096, 2048, QImage::Format_RGBA64);    // 64 MiB at 8 Bpp
        const QImage deepOverBudget(4096, 4096, QImage::Format_RGBA64);  // 128 MiB at 8 Bpp > 64 MiB
        QVERIFY(w.supportsSourceImage(rgba8AtBudget));
        QVERIFY(w.supportsSourceImage(deepAtBudget));
        QVERIFY(!w.supportsSourceImage(deepOverBudget));

        QSignalSpy failed(&w, &Widget::renderFailed);
        w.setTile(deepOverBudget);
        QCOMPARE(w.residencyState(), Widget::ResidencyState::CpuFallback);
        QCOMPARE(w.sourceTextureBytes(), qint64(0));
        QTRY_COMPARE(failed.count(), 1);

        if (!nativeReadbackEnabled())
            return;

        // F-B5: GPU fragment shader blacks term must multiply (1 - v)^3 after shadows/highlights/whites,
        // matching CPU ColorAdjustEngine::toneScalar within <= 2/255 (vs stale inv0^3 delta of ~39..56/255).
        Widget nativeW;
        QVERIFY(nativeW.setBackend(nativeReadbackBackend()));
        QImage grayTile(32, 32, QImage::Format_RGBA8888);
        grayTile.fill(QColor(100, 100, 100, 255));

        janus::uikit::GpuLiveGradingParams grading;
        grading.enabled = true;
        grading.shadows = 1.0f; // sh = +100
        grading.blacks = 1.0f;  // bl = +100

        double cpuV = 100.0 / 255.0;
        cpuV += 1.0 * (1.0 - cpuV) * (1.0 - cpuV) * 0.5;
        cpuV += 1.0 * (1.0 - cpuV) * (1.0 - cpuV) * (1.0 - cpuV) * 0.25;
        const int expected8 = qRound(qBound(0.0, cpuV, 1.0) * 255.0); // 183 (stale inv0^3 gave 222)

        nativeW.setLiveGradingParams(grading);
        nativeW.setTile(grayTile);
        nativeW.resize(64, 64);
        nativeW.show();
        QVERIFY(QTest::qWaitForWindowExposed(&nativeW));
        QTRY_COMPARE_WITH_TIMEOUT(nativeW.residencyState(), Widget::ResidencyState::TextureResident, 5000);

        const QImage rendered = nativeW.grabRenderedImage();
        QVERIFY(!rendered.isNull());
        const QColor c = rendered.pixelColor(rendered.width() / 2, rendered.height() / 2);
        QVERIFY2(qAbs(c.red() - expected8) <= 2 && qAbs(c.green() - expected8) <= 2 && qAbs(c.blue() - expected8) <= 2,
                 qPrintable(QStringLiteral("gpu=(%1,%2,%3) expected=%4")
                                .arg(c.red()).arg(c.green()).arg(c.blue()).arg(expected8)));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(RhiResidencyWidget, RhiResidencyWidgetTest)
#include "RhiResidencyWidgetTest.moc"
