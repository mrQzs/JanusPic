#include "ImageView.h"
#include "PyramidRenderer.h"
#include "MagnifierPanel.h"
#include "AerialOverlay.h"
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QThread>
#include <QtTest>
#include <cmath>

using janus::ui::ImageView;
using janus::ui::PyramidRenderer;
namespace {
class Provider final : public janus::core::IImagePyramid {
public:
    QList<QSize> sizes{{48000, 32000}, {4000, 2667}, {800, 533}};
    QImage source;
    std::atomic_bool hold{false};
    mutable std::atomic_int calls{0}, active{0}, cancelled{0};
    QList<QSize> levelSizes() const override { return sizes; }
    QImage readRegion(int level, const QRect& rect, const std::atomic_bool* cancel) const override {
        ++calls; ++active;
        while (hold.load() && !(cancel && cancel->load())) QThread::msleep(1);
        --active;
        if (cancel && cancel->load()) { ++cancelled; return {}; }
        if (level == 0 && !source.isNull()) return source.copy(rect);
        QImage result(rect.size(), QImage::Format_RGBA64);
        result.fill(QColor::fromRgba64(51401, 1000, 65534, 65535));
        return result;
    }
};
QImage preview() { QImage img(60, 40, QImage::Format_RGB32); img.fill(Qt::green); return img; }
void mouse(QWidget* target, QEvent::Type type, QPoint point, Qt::MouseButton button,
           Qt::MouseButtons buttons) {
    QMouseEvent event(type, QPointF(point), QPointF(point), QPointF(target->mapToGlobal(point)),
                      button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &event);
}
QTransform orientation(const QSize size, int angle, bool flipH, bool flipV) {
    QTransform matrix;
    matrix.rotate(angle);
    if (flipH) matrix.scale(-1, 1);
    if (flipV) matrix.scale(1, -1);
    return QImage::trueMatrix(matrix, size.width(), size.height());
}
QPoint mappedPixel(QTransform matrix, QPoint point) {
    const auto p = matrix.map(QPointF(point) + QPointF(0.5, 0.5));
    return {int(std::floor(p.x())), int(std::floor(p.y()))};
}
}

class ImageViewPyramidTest : public QObject {
    Q_OBJECT
private slots:
    void fullGeometryFitLockAndNoHugePixmap() {
        ImageView view; view.resize(640, 480); view.show();
        auto provider = std::make_shared<Provider>();
        view.setPyramidImage(preview(), provider);
        QVERIFY(view.hasPyramid());
        QCOMPARE(view.imageSize(), QSize(48000, 32000));
        QCOMPARE(view.sceneRect().size(), QSizeF(48000, 32000));
        QVERIFY(view.currentSourceImage().isNull());
        QVERIFY(view.orientedImage().isNull());
        QVERIFY(view.displayedImageForTest().isNull());
        QVERIFY(view.zoom() < 0.02);
        const qreal fitted = view.zoom(); view.zoomIn();
        QVERIFY(view.zoom() <= fitted * 1.251);
        view.setLockZoom(true); view.setLockPan(true);
        view.setZoom(0.5); view.setCenter({30000, 20000});
        view.setPyramidImage(preview(), provider);
        QCOMPARE(view.zoom(), 0.5);
        QVERIFY(qAbs(view.center().x() - 30000) < 5);
        view.setOrientation(90, true, false);
        QCOMPARE(view.imageSize(), QSize(32000, 48000));
        QCOMPARE(view.sceneRect().size(), QSizeF(32000, 48000));
        view.captureReplaceState();
        view.setPyramidImage(preview(), provider); view.restoreReplaceState();
        QCOMPARE(view.rotation(), 90); QVERIFY(view.flippedH());
        QCOMPARE(view.zoom(), 0.5);
        auto* overlay = view.findChild<janus::ui::AerialOverlay*>();
        QVERIFY(overlay && overlay->hasPreview());
        view.clearImage();
        QVERIFY(!view.hasPyramid()); QCOMPARE(view.imageSize(), QSize(0, 0));
    }
    void nativeDeepPickerAndCropUseFullCoordinatesInEveryOrientation() {
        auto provider = std::make_shared<Provider>(); provider->sizes = {{257, 193}, {65, 49}};
        provider->source = QImage(257, 193, QImage::Format_RGBA64);
        provider->source.fill(QColor::fromRgba64(51401, 1234, 4321, 65535));
        ImageView view; view.resize(650, 500); view.show();
        view.setPyramidImage(preview(), provider); view.actualSize();
        view.setColorPickerMode(true);
        for (int angle : {0, 90, 180, 270}) for (bool flipH : {false, true}) for (bool flipV : {false, true}) {
            view.setOrientation(angle, flipH, flipV);
            const QTransform transform = orientation(provider->sizes.first(), angle, flipH, flipV);
            QSignalSpy picks(&view, &ImageView::colorPicked);
            const QPoint sourcePoint(37, 29);
            const QPoint point = view.mapFromScene(mappedPixel(transform, sourcePoint));
            mouse(view.viewport(), QEvent::MouseButtonRelease, point, Qt::LeftButton, Qt::NoButton);
            QTRY_COMPARE(picks.size(), 1);
            QCOMPARE(picks.first()[1].toPoint(), sourcePoint);
            QCOMPARE(qvariant_cast<QColor>(picks.first()[0]).rgba64().red(), quint16(51401));
            QSignalSpy crops(&view, &ImageView::cropSelected);
            view.beginCropSelection(0);
            const QPoint first = view.mapFromScene(mappedPixel(transform, {30, 20}));
            const QPoint last = view.mapFromScene(mappedPixel(transform, {50, 40}));
            mouse(view.viewport(), QEvent::MouseButtonPress, first, Qt::LeftButton, Qt::LeftButton);
            mouse(view.viewport(), QEvent::MouseMove, last, Qt::NoButton, Qt::LeftButton);
            mouse(view.viewport(), QEvent::MouseButtonRelease, last, Qt::LeftButton, Qt::NoButton);
            QCOMPARE(crops.size(), 1);
            QCOMPARE(crops.first()[0].toRect(), QRect(QPoint(30, 20), QPoint(50, 40)));
        }
    }
    void pendingClickSurvivesHoverButNotReplacement() {
        auto provider = std::make_shared<Provider>(); provider->hold = true;
        provider->sizes = {{2000, 1600}, {500, 400}};
        ImageView view; view.resize(600, 450); view.show();
        view.setPyramidImage(preview(), provider); view.actualSize(); view.setCenter({400, 300});
        view.setColorPickerMode(true);
        QSignalSpy picks(&view, &ImageView::colorPicked);
        const QPoint click(320, 280);
        mouse(view.viewport(), QEvent::MouseButtonRelease, view.mapFromScene(click), Qt::LeftButton, Qt::NoButton);
        mouse(view.viewport(), QEvent::MouseMove, view.mapFromScene(QPoint(550, 310)), Qt::NoButton, Qt::NoButton);
        provider->hold = false;
        QTRY_COMPARE(picks.size(), 1);
        QCOMPARE(picks.first()[1].toPoint(), click);
        provider->hold = true;
        view.setPyramidImage(preview(), provider); view.actualSize();
        mouse(view.viewport(), QEvent::MouseButtonRelease, view.mapFromScene(QPoint(800, 700)), Qt::LeftButton, Qt::NoButton);
        view.setImage(preview());
        QCoreApplication::processEvents();
        QVERIFY(!view.hasPyramid());
        QCOMPARE(view.currentSourceImage().size(), preview().size());
        QCOMPARE(picks.size(), 1);
    }
    void loupeUsesOriginalPatchAndPinSurvivesPatchChanges() {
        auto provider = std::make_shared<Provider>(); provider->sizes = {{2000, 1400}, {500, 350}};
        ImageView view; view.resize(850, 600); view.show();
        view.setPyramidImage(preview(), provider); view.actualSize(); view.setCenter({1000, 700});
        view.setMagnifierEnabled(true);
        auto* panel = view.findChild<janus::ui::MagnifierPanel*>(); QVERIFY(panel);
        QTRY_VERIFY(panel->hasReadoutForTest());
        QCOMPARE(panel->readoutPointForTest(), panel->focusPoint());
        QVERIFY(panel->readoutHexForTest() != QStringLiteral("#00FF00"));
        panel->setPinned(true); const QPoint pinned = panel->focusPoint();
        view.setCenter({1100, 700});
        QVERIFY(panel->isPinned()); QCOMPARE(panel->focusPoint(), pinned);
        view.setOrientation(90, true, false);
        QTRY_VERIFY(panel->hasReadoutForTest());
        view.clearImage(); QVERIFY(!panel->hasSource());
    }
    void decodedLargeImageUsesTilesButRetainsOriginalAndCompare() {
        QImage source(4096, 4096, QImage::Format_Grayscale8); source.fill(80);
        ImageView view; view.resize(400, 300);
        view.setImage(source);
        QVERIFY(view.hasPyramid());
        QCOMPARE(view.currentSourceImage().constBits(), source.constBits());
        QVERIFY(view.displayedImageForTest().isNull());
        view.setCompareBefore(source); view.setCompareEnabled(true);
        QVERIFY(view.compareActive());
        QVERIFY(view.compareBeforeDisplayForTest().isNull());
        view.setCompareEnabled(false); view.setCompareEnabled(true);
        QVERIFY(view.compareActive());
        view.clearImage(); QVERIFY(!view.compareActive());
    }
    void animationAndClearRetirePendingNativeReads() {
        auto provider = std::make_shared<Provider>(); provider->hold = true;
        ImageView view; view.resize(400, 300); view.show();
        view.setPyramidImage(preview(), provider);
        view.viewport()->repaint();
        QTRY_VERIFY(provider->active.load() > 0);
        // Invalid animation input follows the regular clear path and must not
        // allow a late tile to resurrect the previous still image.
        view.setFrameSequence({});
        QTRY_COMPARE(provider->active.load(), 0);
        QVERIFY(!view.hasPyramid());
        QVERIFY(view.imageSize().isEmpty());
        QVERIFY(provider->cancelled.load() > 0);
    }
    void reentrantAnimationStopCannotRestoreSupersededLargeSource() {
        QImage large(4096, 4096, QImage::Format_Grayscale8); large.fill(42);
        for (bool replaceWithSmall : {false, true}) {
            ImageView view;
            janus::core::ApngResult sequence;
            sequence.frames.append({preview(), 1000});
            sequence.frames.append({preview(), 1000});
            view.setFrameSequence(sequence);
            QVERIFY(view.animPlayback());
            connect(&view, &ImageView::animationChanged, &view, [&view, replaceWithSmall] {
                if (replaceWithSmall) view.setImage(preview());
                else view.clearImage();
            });
            view.setImage(large);
            QVERIFY(!view.hasPyramid());
            if (replaceWithSmall) {
                QCOMPARE(view.imageSize(), preview().size());
                QCOMPARE(view.currentSourceImage(), preview());
            } else {
                QVERIFY(view.imageSize().isEmpty());
                QVERIFY(view.currentSourceImage().isNull());
            }
        }
    }
};
#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewPyramid, ImageViewPyramidTest)
#include "ImageViewPyramidTest.moc"
