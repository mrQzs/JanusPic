#include "janus/ui/MainWindow.h"
#include "janus/ui/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IImagePyramid.h"
#include "janus/plugin/ServiceLocator.h"
#include "ImageView.h"
#include "RhiResidencyWidget.h"
#include "AnimFixtures.h"

#include <QtTest>
#include <QApplication>
#include <QColorSpace>
#include <QLabel>
#include <QMovie>
#include <QScreen>
#include <QTemporaryDir>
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
struct Env {
    QTemporaryDir temp;
    Config cfg;
    core::CoreContext ctx{&base::Logger::instance(), &cfg};
    std::unique_ptr<ui::MainWindow> window;
    ui::ImageView* view = nullptr;
    ui::RhiResidencyWidget* rhi = nullptr;
    Env() {
        cfg.set(QStringLiteral("perf/gpuCanvas"), true);
        ctx.registerBuiltinImageSources();
        window = std::make_unique<ui::MainWindow>(&ctx);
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
        // GetDC(hwnd) can retain stale raster pixels over the DXGI surface.
        // Capture actual desktop composition, with coordinates relative to the
        // selected screen (not global, which doubles the secondary-screen offset).
        const QPoint topLeft = window->mapToGlobal(QPoint()) - window->screen()->geometry().topLeft();
        return window->screen()->grabWindow(0, topLeft.x(), topLeft.y(), window->width(), window->height()).toImage();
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
        QVERIFY(e.view->hasPyramid()); QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.rhi->isHidden());
        e.view->setMovie(new QMovie(animfx::writeAnimGif(QDir(e.temp.path()))));
        QVERIFY(e.view->animPlayback()); QVERIFY(!e.view->rhiCanvasActive()); QVERIFY(e.rhi->isHidden());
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
};

QTEST_MAIN(MainWindowRhiCanvasTest)
#include "MainWindowRhiCanvasTest.moc"
