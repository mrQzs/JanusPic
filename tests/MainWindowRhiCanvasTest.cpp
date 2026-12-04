#include "janus/ui/MainWindow.h"
#include "janus/ui/GpuProbe.h"
#include <QHash>
#include <atomic>
#include "janus/uikit/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/DisplayColor.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IImagePyramid.h"
#include "janus/plugin/ServiceLocator.h"
#include "ImageView.h"
#include "RhiResidencyWidget.h"
#include "PyramidRenderer.h"
#include "AnimFixtures.h"
#include "NativeWindowCapture.h"

#include <QtTest>
#include <QApplication>
#include <QAction>
#include <QClipboard>
#include <QColorSpace>
#include <QLabel>
#include <QMovie>
#include <QScreen>
#include <QTemporaryDir>
#include <QThread>
#include <memory>

using namespace janus;
namespace {
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};
const QColor colors[] = {Qt::red, Qt::green, Qt::blue, Qt::cyan, Qt::magenta, Qt::yellow};
QImage pattern(const QString& cells = QStringLiteral("ABCDEF"), int width = 3) {
    QImage image(width, int(cells.size()) / width, QImage::Format_RGB32);
    for (int i = 0; i < cells.size(); ++i)
        image.setPixelColor(i % width, i / width, colors[cells[i].unicode() - 'A']);
    return image;
}
bool closeColor(QColor actual, QColor expected, int tolerance = 2) {
    return qAbs(actual.red() - expected.red()) <= tolerance
        && qAbs(actual.green() - expected.green()) <= tolerance
        && qAbs(actual.blue() - expected.blue()) <= tolerance;
}
bool nativeEnabled() {
    return qEnvironmentVariableIntValue("JANUS_TEST_NATIVE_RHI") == 1
        && QGuiApplication::platformName() == QLatin1String("windows");
}
class RegionProvider final : public core::IImagePyramid {
public:
    QSize size{1024, 768};
    QColor fill;
    std::atomic_bool hold{false};
    mutable std::atomic_int calls{0}, fullReads{0}, maximumSide{0};
    QList<QSize> levelSizes() const override { return {size}; }
    QColor pixel(QPoint p) const {
        if (fill.isValid()) return fill;
        return QColor::fromRgba64(quint16((40 + (p.x() % 512) / 4) * 257 + 13),
                                 quint16((30 + (p.y() % 512) / 4) * 257 + 19), 20560, 65535);
    }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        ++calls;
        const int side = qMax(region.width(), region.height());
        int previous = maximumSide.load();
        while (side > previous && !maximumSide.compare_exchange_weak(previous, side)) {}
        if (region.size() == size || side > 512) { ++fullReads; return {}; }
        while (hold.load() && !(cancel && cancel->load())) QThread::msleep(1);
        if (cancel && cancel->load()) return {};
        if (level != 0 || !QRect(QPoint(), size).contains(region)) return {};
        QImage tile(region.size(), QImage::Format_RGBA64);
        tile.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        for (int y = 0; y < tile.height(); ++y)
            for (int x = 0; x < tile.width(); ++x)
                tile.setPixelColor(x, y, pixel(region.topLeft() + QPoint(x, y)));
        return tile;
    }
};
QImage overview(QColor color = Qt::magenta) {
    QImage result(64, 48, QImage::Format_RGB32);
    result.fill(color);
    return result;
}
struct Env {
    QTemporaryDir temp;
    Config cfg;
    core::CoreContext ctx{&base::Logger::instance(), &cfg};
    core::DisplayProfileInfo displayProfile = core::detectMonitorProfile(QString());
    std::unique_ptr<ui::MainWindow> window;
    ui::ImageView* view = nullptr;
    ui::RhiResidencyWidget* rhi = nullptr;
    Env() {
        cfg.set(QStringLiteral("perf/gpuCanvas"), true);
        ctx.registerBuiltinImageSources();
        window = std::make_unique<ui::MainWindow>(&ctx);
        window->setDisplayProfileForTest(displayProfile);
        if (nativeEnabled()) window->setWindowFlag(Qt::WindowStaysOnTopHint);
        view = window->findChild<ui::ImageView*>(QStringLiteral("imageCanvas"));
        rhi = window->findChild<ui::RhiResidencyWidget*>(QStringLiteral("imageRhiCanvas"));
    }
    bool open(const QImage& source) {
        const QString path = temp.filePath(QStringLiteral("image.png"));
        if (!source.save(path)) return false;
        const QRect available = window->screen()->availableGeometry();
        window->resize(QSize(900, 650).boundedTo(available.size() - QSize(40, 40)));
        window->move(available.center() - QPoint(window->width() / 2, window->height() / 2));
        window->show(); window->raise(); window->activateWindow();
        if (!QTest::qWaitForWindowExposed(window.get())) return false;
        window->openImage(path);
        return QTest::qWaitFor([&] {
            return window->shownPathForTest() == path && !ctx.navigator()->isScanning();
        }, 5000);
    }
    QImage captureWindow() const {
        return janus::test::captureNativeWindowClient(*window);
    }
    QColor sampleWindow(const QImage& capture, QPoint viewportPoint) const {
        const QPoint windowPoint = view->viewport()->mapTo(window.get(), viewportPoint);
        const QPoint pixel(qRound(windowPoint.x() * capture.devicePixelRatio()),
                           qRound(windowPoint.y() * capture.devicePixelRatio()));
        return capture.valid(pixel) ? capture.pixelColor(pixel) : QColor();
    }
    bool imagePixelsMatch(const QImage& golden) const {
        const QImage output = rhi->grabRenderedImage();
        if (output.isNull()) return false;
        int samples = 0;
        for (int y = 0; y < golden.height(); ++y)
            for (int x = 0; x < golden.width(); ++x) {
                const QPoint point = view->mapFromScene(QPointF(
                    (x + 0.5) * view->imageSize().width() / golden.width(),
                    (y + 0.5) * view->imageSize().height() / golden.height()));
                if (!view->viewport()->rect().adjusted(3, 3, -3, -3).contains(point)) continue;
                const QPoint pixel(qRound(point.x() * qreal(output.width()) / qMax(1, rhi->width())),
                                   qRound(point.y() * qreal(output.height()) / qMax(1, rhi->height())));
                if (!output.valid(pixel) || !closeColor(output.pixelColor(pixel), golden.pixelColor(x, y)))
                    return false;
                ++samples;
            }
        return samples > 0;
    }
    bool sourcePixelsMatch(const RegionProvider& provider, const QList<QPoint>& samples) const {
        QTransform transform;
        transform.rotate(view->rotation());
        if (view->flippedH()) transform.scale(-1, 1);
        if (view->flippedV()) transform.scale(1, -1);
        transform = QImage::trueMatrix(transform, provider.size.width(), provider.size.height());
        const QImage frame = rhi->grabRenderedImage();
        if (frame.isNull()) return false;
        QImage sampleTile(1, 1, QImage::Format_RGBA64);
        sampleTile.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        for (QPoint source : samples) {
            const QPoint logical = view->mapFromScene(transform.map(QPointF(source) + QPointF(0.5, 0.5)));
            if (!view->viewport()->rect().adjusted(2, 2, -2, -2).contains(logical)) return false;
            const QPoint pixel(qRound(logical.x() * qreal(frame.width()) / rhi->width()),
                               qRound(logical.y() * qreal(frame.height()) / rhi->height()));
            sampleTile.setPixelColor(0, 0, provider.pixel(source));
            const QColor expected = core::convertImageForDisplay(sampleTile, displayProfile, {}).pixelColor(0, 0);
            if (!frame.valid(pixel) || !closeColor(frame.pixelColor(pixel), expected, 2)) return false;
        }
        return true;
    }
};
}

class MainWindowRhiCanvasTest final : public QObject {
    Q_OBJECT
private slots:
    void unsupportedPlatformKeepsRaster() {
        if (ui::ImageView::rhiCanvasSupported()) QSKIP("Native presentation is covered separately.");
        Env e;
        QVERIFY(e.open(pattern().scaled(96, 64, Qt::IgnoreAspectRatio, Qt::FastTransformation)));
        QVERIFY(e.view); QVERIFY(!e.rhi);
        QVERIFY(!e.view->rhiCanvasEnabled());
        QVERIFY(e.view->rasterPixmapAllocatedForTest());
    }
    void nativeStaticPixelsAndInteractions() {
        if (!nativeEnabled()) QSKIP("Requires native Windows D3D11 (hardware or WARP).");
        Env e;
        const QImage original = pattern().scaled(96, 64, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        QVERIFY(e.rhi);
        QSignalSpy uploaded(e.rhi, &ui::RhiResidencyWidget::tileUploaded);
        QVERIFY(e.open(original)); QVERIFY(e.rhi);
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        QTRY_COMPARE(uploaded.size(), 1);
        QCOMPARE(e.rhi->activeBackendName(), QStringLiteral("D3D11"));
        qInfo() << "Main canvas adapter:" << e.rhi->adapterName()
                << "hardware:" << e.rhi->hardwareAccelerated();
        QVERIFY(!e.view->rasterPixmapAllocatedForTest());
        QCOMPARE(e.view->currentSourceImage().convertToFormat(QImage::Format_RGB32), original);
        e.view->setZoom(4);
        QTRY_VERIFY(e.imagePixelsMatch(pattern()));
        e.view->setOrientation(90, true, false);
        QTRY_VERIFY(e.imagePixelsMatch(pattern(QStringLiteral("FCEBDA"), 2)));
        e.view->setZoom(12);
        e.view->setCenter(QPointF(40, 48));
        QTRY_VERIFY(e.imagePixelsMatch(pattern(QStringLiteral("FCEBDA"), 2)));
        e.window->resize(780, 580);
        QTRY_VERIFY(e.imagePixelsMatch(pattern(QStringLiteral("FCEBDA"), 2)));
        QCOMPARE(uploaded.size(), 1); // transforms reuse the resident source texture

        // Existing picker still owns actual viewport mouse events over the RHI child.
        e.view->resetOrientation(); e.view->setZoom(4);
        QSignalSpy picked(e.view, &ui::ImageView::colorPicked);
        e.view->setColorPickerMode(true);
        QTest::mouseClick(e.view->viewport(), Qt::LeftButton, Qt::NoModifier,
                          e.view->mapFromScene(QPointF(16, 16)));
        QCOMPARE(picked.size(), 1);
        QCOMPARE(qvariant_cast<QColor>(picked.first().first()), QColor(Qt::red));
        e.view->setColorPickerMode(false);

        // Actual viewport overlays remain above the GPU surface in the native composition.
        e.view->setMagnifierEnabled(true);
        auto* magnifier = e.view->findChild<QWidget*>(QStringLiteral("magnifierPanel"));
        QVERIFY(magnifier); QVERIFY(magnifier->isVisible());
        QTest::qWait(100);
        const QImage uncovered = e.captureWindow();
        QLabel proof(e.view->viewport());
        proof.setStyleSheet(QStringLiteral("background:#11cc55;"));
        proof.setGeometry(QRect(e.view->viewport()->rect().center() - QPoint(20, 20), QSize(40, 40)));
        proof.show(); proof.raise();
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), proof.geometry().center()), QColor(17, 204, 85)));
        const QPoint oldArea = proof.geometry().topLeft() + QPoint(5, 5);
        proof.move(proof.pos() + QPoint(55, 0));
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), oldArea), e.sampleWindow(uncovered, oldArea)));
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), proof.geometry().center()), QColor(17, 204, 85)));
        const QPoint oldEdge = proof.geometry().bottomRight() - QPoint(5, 5);
        proof.resize(20, 20);
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), oldEdge), e.sampleWindow(uncovered, oldEdge)));
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), proof.geometry().center()), QColor(17, 204, 85)));
        QLabel upper(e.view->viewport());
        upper.setStyleSheet(QStringLiteral("background:#aa11dd;"));
        upper.setGeometry(proof.geometry()); upper.show(); upper.raise();
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), proof.geometry().center()), QColor(170, 17, 221)));
        proof.raise();
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), proof.geometry().center()), QColor(17, 204, 85)));
        upper.hide();
        QVERIFY(e.view->rhiCanvasActive());
        QVERIFY(!e.view->rasterPixmapAllocatedForTest());
        proof.hide();
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), proof.geometry().center()),
                               e.sampleWindow(uncovered, proof.geometry().center())));
        QCOMPARE(uploaded.size(), 1);
        const QString captureDir = qEnvironmentVariable("JANUS_RHI_CAPTURE_DIR");
        if (!captureDir.isEmpty()) {
            QTest::qWait(100);
            QVERIFY(QDir().mkpath(captureDir));
            QVERIFY(e.captureWindow().save(QDir(captureDir).filePath(QStringLiteral("main-window-rhi.png"))));
        }
    }
    void nativeTransparentCheckerMatchesRaster() {
        if (!nativeEnabled()) QSKIP("Requires native Windows D3D11 (hardware or WARP).");
        Env e;
        QImage source(256, 180, QImage::Format_ARGB32);
        source.fill(Qt::transparent);
        for (int y = 0; y < source.height(); ++y)
            for (int x = 112; x < 128; ++x) source.setPixelColor(x, y, QColor(240, 20, 40, 128));
        QVERIFY(e.open(source)); QVERIFY(e.rhi);
        e.view->setCheckerboardEnabled(true);
        e.view->setZoom(4.25);
        e.view->setCenter(QPointF(120, 94));
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        e.view->setOverlayEnabled(false);
        QTest::qWait(100);
        const QImage gpu = e.captureWindow();
        QVERIFY(!gpu.isNull());
        QList<QPoint> samples;
        for (int y = -18; y <= 18; y += 6)
            for (int x = -60; x <= 60; x += 6) {
                const QPoint sample = e.view->viewport()->rect().center() + QPoint(x, y);
                const qreal sourceX = e.view->mapToScene(sample).x();
                // Compare uniform alpha areas: the RHI sampler interpolates the
                // texture edge while QGraphicsPixmapItem uses nearest pixels.
                if (qAbs(sourceX - 112) < 1 || qAbs(sourceX - 128) < 1) continue;
                samples.append(sample);
            }
        e.view->setRhiCanvasEnabled(false);
        QVERIFY(e.view->rasterPixmapAllocatedForTest());
        QTest::qWait(100);
        const QImage raster = e.captureWindow();
        QSet<QRgb> distinct;
        for (QPoint sample : samples) {
            const QColor expected = e.sampleWindow(raster, sample);
            distinct.insert(expected.rgb());
            QVERIFY2(closeColor(e.sampleWindow(gpu, sample), expected, 3),
                     qPrintable(QStringLiteral("GPU alpha/checker mismatch at %1,%2: GPU %3 raster %4")
                         .arg(sample.x()).arg(sample.y()).arg(e.sampleWindow(gpu, sample).name()).arg(expected.name())));
        }
        QVERIFY(distinct.size() >= 4); // both checker colors and both half-alpha composites
    }
    void nativeUnsupportedSourcesAndFailureReturnToRaster() {
        if (!nativeEnabled()) QSKIP("Requires native Windows D3D11 (hardware or WARP).");
        Env e;
        const QImage source = pattern().scaled(96, 64, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        QVERIFY(e.open(source)); QVERIFY(e.rhi);
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        QImage before(source.size(), QImage::Format_RGB32);
        before.fill(Qt::cyan);
        e.view->setCompareBefore(before);
        e.view->setCompareEnabled(true);
        QVERIFY(e.view->compareActive()); QVERIFY(!e.view->rhiCanvasActive());
        QVERIFY(e.view->rasterPixmapAllocatedForTest()); QVERIFY(e.rhi->isHidden());
        QTest::qWait(100);
        const QImage compared = e.captureWindow();
        QVERIFY(closeColor(e.sampleWindow(compared, e.view->mapFromScene(QPointF(16, 16))), Qt::cyan));
        QVERIFY(closeColor(e.sampleWindow(compared, e.view->mapFromScene(QPointF(80, 16))), Qt::blue));
        e.view->setCompareEnabled(false);
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        e.view->setImage(source, false);
        QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.view->rasterPixmapAllocatedForTest());
        QImage tagged = source;
        tagged.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        e.view->setImage(tagged);
        QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.view->rasterPixmapAllocatedForTest());
        e.view->setImage(source.convertToFormat(QImage::Format_RGBA64));
        QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.view->rasterPixmapAllocatedForTest());
        QImage tooWide(8193, 1, QImage::Format_RGB32);
        tooWide.fill(Qt::magenta);
        e.view->setImage(tooWide);
        QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.view->rasterPixmapAllocatedForTest());
        e.view->setPyramidImage(source, core::makeMemoryPyramid(source));
        QVERIFY(e.view->hasPyramid());
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        e.view->setMovie(new QMovie(animfx::writeAnimGif(QDir(e.temp.path()))));
        QVERIFY(e.view->animPlayback()); QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.rhi->isHidden());
        QCOMPARE(e.rhi->sourceTextureBytes(), 0);
        e.view->setImage(source);
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        // Exercise the same failure notification the native backend emits.
        QVERIFY(QMetaObject::invokeMethod(e.rhi, "renderFailed", Qt::DirectConnection,
            Q_ARG(quint64, e.rhi->generation()), Q_ARG(QString, QStringLiteral("test device loss"))));
        QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.rhi->isHidden());
        QVERIFY(e.view->rasterPixmapAllocatedForTest());
        QCOMPARE(e.view->displayedImageForTest().convertToFormat(QImage::Format_RGB32), source);
        QVERIFY(!e.view->property("rhiFallbackReason").toString().isEmpty());
        e.view->clearImage(); QVERIFY(e.rhi->cpuTile().isNull());
    }
    void nativePyramidTilesTransformsAndFallback() {
        if (!nativeEnabled()) QSKIP("Requires native Windows D3D11 (hardware or WARP).");
        Env e;
        QVERIFY(e.open(pattern())); QVERIFY(e.rhi);
        auto provider = std::make_shared<RegionProvider>();
        provider->hold = true;
        e.view->setPyramidImage(overview(), provider);
        e.view->setZoom(1); e.view->setCenter({380, 330});
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        QVERIFY(!e.view->property("rhiVisibleDetailComplete").toBool());
        QVERIFY(e.rhi->pyramidDiagnostics().drawableTiles < e.rhi->pyramidDiagnostics().visibleTiles);
        QVERIFY(e.view->currentSourceImage().isNull());
        QVERIFY(!e.view->rasterPixmapAllocatedForTest());
        provider->hold = false;
        QTRY_VERIFY_WITH_TIMEOUT(e.view->property("rhiVisibleDetailComplete").toBool(), 8000);
        QVERIFY(e.rhi->pyramidDiagnostics().residentTiles > 1);
        QList<QPoint> seams;
        for (int x = 252; x <= 260; ++x) seams.append({x, 333});
        for (int y = 252; y <= 260; ++y) seams.append({333, y});
        QTRY_VERIFY(e.sourcePixelsMatch(*provider, seams));
        e.view->setOrientation(90, true, false);
        e.view->setZoom(1.5); e.view->setCenter({470, 730});
        QTRY_VERIFY(e.sourcePixelsMatch(*provider, seams));
        e.view->setCenter({490, 750});
        QTRY_VERIFY(e.sourcePixelsMatch(*provider, seams));
        e.view->resetOrientation(); e.view->setZoom(1); e.view->setCenter({380, 330});
        auto* renderer = e.view->findChild<ui::PyramidRenderer*>(QStringLiteral("imagePyramidRenderer"));
        QVERIFY(renderer);
        renderer->requestRegion(QRect(333, 333, 1, 1), 2);
        QTRY_VERIFY(!renderer->cachedRegion(QRect(333, 333, 1, 1)).isNull());
        const QImage raw = renderer->cachedRegion(QRect(333, 333, 1, 1));
        QCOMPARE(raw.format(), QImage::Format_RGBA64);
        QCOMPARE(raw.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        QCOMPARE(raw.pixelColor(0, 0).rgba64(), provider->pixel({333, 333}).rgba64());
        QImage before(provider->size, QImage::Format_RGB32); before.fill(Qt::cyan);
        e.view->setCompareBefore(before); e.view->setCompareEnabled(true);
        QVERIFY(e.view->compareActive()); QVERIFY(e.rhi->isHidden());
        QCOMPARE(e.rhi->sourceTextureBytes(), 0);
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), e.view->mapFromScene(QPointF(200, 300))), Qt::cyan));
        e.view->setCompareEnabled(false);
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        QTRY_VERIFY(e.sourcePixelsMatch(*provider, seams));
        // Replace the source with different pixels and a different preview;
        // none of the old texture coordinates may survive the generation.
        auto replacement = std::make_shared<RegionProvider>(); replacement->fill = Qt::yellow;
        e.view->setPyramidImage(overview(Qt::blue), replacement);
        e.view->setZoom(1); e.view->setCenter({380, 330});
        QTRY_VERIFY(e.sourcePixelsMatch(*replacement, seams));
        QVERIFY(QMetaObject::invokeMethod(e.rhi, "renderFailed", Qt::DirectConnection,
            Q_ARG(quint64, e.rhi->generation()), Q_ARG(QString, QStringLiteral("test tiled backend loss"))));
        QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.rhi->isHidden());
        QVERIFY(e.view->hasPyramid()); QVERIFY(e.view->currentSourceImage().isNull());
        QVERIFY(!e.view->rasterPixmapAllocatedForTest());
        QCOMPARE(e.rhi->sourceTextureBytes(), 0);
        QTRY_VERIFY(closeColor(e.sampleWindow(e.captureWindow(), e.view->mapFromScene(QPointF(333, 333))), Qt::yellow));
        QCOMPARE(provider->fullReads.load(), 0); QCOMPARE(replacement->fullReads.load(), 0);
        QVERIFY(provider->maximumSide.load() <= 258); QVERIFY(replacement->maximumSide.load() <= 258);
        e.view->clearImage(); QCOMPARE(e.rhi->sourceTextureBytes(), 0);
    }
    void nativeHugeProviderAndLowResolutionPromotion() {
        if (!nativeEnabled()) QSKIP("Requires native Windows D3D11 (hardware or WARP).");
        Env e;
        QVERIFY(e.open(pattern())); QVERIFY(e.rhi);
        auto provider = std::make_shared<RegionProvider>(); provider->size = {48000, 32000};
        e.view->setPyramidImage(overview(), provider);
        e.view->fitToWindow(); // MainWindow intentionally preserves prior zoom by default
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        QVERIFY2(!e.view->property("rhiVisibleDetailComplete").toBool(),
            qPrintable(QStringLiteral("sparse fit unexpectedly detailed: zoom %1 size %2x%3 visible %4 drawable %5")
                .arg(e.view->zoom()).arg(e.view->imageSize().width()).arg(e.view->imageSize().height())
                .arg(e.rhi->pyramidDiagnostics().visibleTiles).arg(e.rhi->pyramidDiagnostics().drawableTiles)));
        e.view->setZoom(2); e.view->setCenter({24020, 16030});
        QTRY_VERIFY_WITH_TIMEOUT(e.view->property("rhiVisibleDetailComplete").toBool(), 8000);
        QTRY_VERIFY(e.sourcePixelsMatch(*provider, {{24000, 16000}, {24030, 16040}, {24050, 16010}}));
        QCOMPARE(provider->fullReads.load(), 0); QVERIFY(provider->calls.load() > 0);
        QVERIFY(provider->maximumSide.load() <= 258);
        QVERIFY(e.view->currentSourceImage().isNull()); QVERIFY(!e.view->rasterPixmapAllocatedForTest());
        QVERIFY(e.rhi->pyramidDiagnostics().residentBytes <= e.rhi->pyramidDiagnostics().budgetBytes);
        // A large downscaled decode also routes through MemoryPyramid; that
        // optimization must not silently promote the proxy to a full source.
        QImage proxy(4096, 4096, QImage::Format_Grayscale8); proxy.fill(73);
        e.view->setImage(proxy, false);
        QVERIFY(e.view->hasPyramid()); QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.rhi->isHidden());
        QCOMPARE(e.rhi->sourceTextureBytes(), 0);
        e.view->setImage(proxy, true);
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        QVERIFY(e.rhi->pyramidSource());
        QCOMPARE(e.view->currentSourceImage().constBits(), proxy.constBits());
        e.view->clearImage(); QCOMPARE(e.rhi->sourceTextureBytes(), 0);
    }
    void nativeTiledCopyUsesAuthoritativeEdit() {
        if (!nativeEnabled()) QSKIP("Requires native Windows D3D11 (hardware or WARP).");
        Env e;
        QVERIFY(e.open(overview(Qt::black))); QVERIFY(e.rhi);
        auto* edit = e.ctx.services()->get<uikit::IImageEditUiService>(); QVERIFY(edit);
        const QImage edited = pattern(); QVERIFY(edit->applyImage(edited));
        const QImage displayOnly = overview(Qt::yellow);
        e.view->setPyramidImage(displayOnly, core::makeMemoryPyramid(displayOnly));
        e.view->setOrientation(90, true, false);
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        QVERIFY(e.view->currentSourceImage().isNull());
        auto* copy = e.window->findChild<QAction*>(QStringLiteral("actEditCopyImage"));
        QVERIFY(copy); QVERIFY(copy->isEnabled()); copy->trigger();
        QCOMPARE(QGuiApplication::clipboard()->image().convertToFormat(QImage::Format_RGB32),
                 pattern(QStringLiteral("FCEBDA"), 2));
        QCOMPARE(edit->currentImage(), edited);
        QGuiApplication::clipboard()->clear();
    }
    void nativeCrossPlatformPreferredRhiCanvas() {
        if (!ui::ImageView::rhiCanvasSupported())
            QSKIP("Requires an active native RHI backend (e.g., Cocoa Metal, Windows D3D11, or Linux Vulkan/GL).");
        const auto preferred = ui::GpuProbe::preferredRhiBackend();
        QVERIFY(preferred != ui::GpuProbe::RhiBackend::Null);
        auto expectedBackend = ui::RhiResidencyWidget::Backend::Null;
        QString expectedName;
        switch (preferred) {
        case ui::GpuProbe::RhiBackend::Direct3D11:
            expectedBackend = ui::RhiResidencyWidget::Backend::Direct3D11;
            expectedName = QStringLiteral("D3D11");
            break;
        case ui::GpuProbe::RhiBackend::Direct3D12:
            expectedBackend = ui::RhiResidencyWidget::Backend::Direct3D12;
            expectedName = QStringLiteral("D3D12");
            break;
        case ui::GpuProbe::RhiBackend::Metal:
            expectedBackend = ui::RhiResidencyWidget::Backend::Metal;
            expectedName = QStringLiteral("Metal");
            break;
        case ui::GpuProbe::RhiBackend::Vulkan:
            expectedBackend = ui::RhiResidencyWidget::Backend::Vulkan;
            expectedName = QStringLiteral("Vulkan");
            break;
        case ui::GpuProbe::RhiBackend::OpenGL:
            expectedBackend = ui::RhiResidencyWidget::Backend::OpenGL;
            expectedName = QStringLiteral("OpenGL");
            break;
        case ui::GpuProbe::RhiBackend::Null:
            break;
        }
        QVERIFY(expectedBackend != ui::RhiResidencyWidget::Backend::Null);

        Env e;
        QVERIFY(e.view);
        QVERIFY(e.view->viewport());
        QVERIFY(!e.view->viewport()->inherits("QOpenGLWidget"));
        QVERIFY(e.view->rhiCanvasEnabled());
        QVERIFY(e.rhi);
        QCOMPARE(e.rhi->backend(), expectedBackend);

        const QImage original = pattern().scaled(96, 64, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        QSignalSpy uploaded(e.rhi, &ui::RhiResidencyWidget::tileUploaded);
        QVERIFY(e.open(original));
        QTRY_VERIFY_WITH_TIMEOUT(e.view->rhiCanvasActive(), 8000);
        QTRY_COMPARE(uploaded.size(), 1);
        QVERIFY(!e.view->rasterPixmapAllocatedForTest());
        QVERIFY(!e.view->viewport()->inherits("QOpenGLWidget"));
        if (!expectedName.isEmpty())
            QCOMPARE(e.rhi->activeBackendName(), expectedName);
        QCOMPARE(e.view->currentSourceImage().convertToFormat(QImage::Format_RGB32), original);
        e.view->setZoom(4);
        QTRY_VERIFY(e.imagePixelsMatch(pattern()));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowRhiCanvas, MainWindowRhiCanvasTest)
#include "MainWindowRhiCanvasTest.moc"
