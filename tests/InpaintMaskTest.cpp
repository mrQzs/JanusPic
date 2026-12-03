#include "InpaintCanvas.h"
#include "InpaintMask.h"

#include <QApplication>
#include <QFocusEvent>
#include <QSignalSpy>
#include <QWheelEvent>
#include <QtTest>

using namespace inpaint;

class InpaintMaskTest final : public QObject {
    Q_OBJECT
private slots:
    void clickAndReleaseEndpoint();
    void eraseUndoRedoAndClear();
    void historyIsBoundedAndNewStrokeDropsRedo();
    void outsideStartAndEdges();
    void canvasCoordinatesRemainStableAcrossZoomAndPan();
    void canvasWheelAnchorAndReadOnlyViews();
    void canvasInterruptedInteraction_data();
    void canvasInterruptedInteraction();
    void canvasUsesSourcePixelsWithDevicePixelRatio();
};

void InpaintMaskTest::clickAndReleaseEndpoint() {
    InpaintMask mask(QSize(100, 80));
    QCOMPARE(mask.image().format(), QImage::Format_Grayscale8);
    QVERIFY(!mask.hasSelection());
    QVERIFY(mask.beginStroke(QPointF(20, 20), 12, false));
    QVERIFY(mask.endStroke(QPointF(20, 20)));
    QCOMPARE(mask.image().constScanLine(20)[20], uchar(255));
    QCOMPARE(mask.image().constScanLine(20)[10], uchar(0));
    QVERIFY(mask.hasSelection());
    QVERIFY(mask.beginStroke(QPointF(40, 40), 8, false));
    // No move event is delivered before release; the whole segment must exist.
    QVERIFY(mask.endStroke(QPointF(75, 40)));
    QCOMPARE(mask.image().constScanLine(40)[60], uchar(255));
    QCOMPARE(mask.image().constScanLine(40)[75], uchar(255));
    QCOMPARE(mask.image().constScanLine(30)[60], uchar(0));
}

void InpaintMaskTest::eraseUndoRedoAndClear() {
    InpaintMask mask(QSize(80, 60));
    QVERIFY(mask.beginStroke(QPointF(20, 30), 20, false));
    QVERIFY(mask.endStroke(QPointF(60, 30)));
    const QImage drawn = mask.image().copy();
    QVERIFY(mask.beginStroke(QPointF(40, 30), 12, true));
    QVERIFY(mask.endStroke(QPointF(40, 30)));
    QCOMPARE(mask.image().constScanLine(30)[40], uchar(0));
    QCOMPARE(mask.image().constScanLine(30)[25], uchar(255));
    const QImage erased = mask.image().copy();
    QVERIFY(mask.undo());
    QCOMPARE(mask.image(), drawn);
    QVERIFY(mask.redo());
    QCOMPARE(mask.image(), erased);
    QVERIFY(mask.clear());
    QVERIFY(!mask.hasSelection());
    QVERIFY(!mask.clear());
    QVERIFY(mask.undo());
    QCOMPARE(mask.image(), erased);
    QVERIFY(mask.hasSelection());
    QVERIFY(mask.redo());
    QVERIFY(!mask.hasSelection());
}

void InpaintMaskTest::historyIsBoundedAndNewStrokeDropsRedo() {
    constexpr qsizetype budget = 2048;
    InpaintMask mask(QSize(256, 256), budget);
    for (int i = 0; i < 40; ++i) {
        const QPointF point(12 + (i % 8) * 30, 12 + (i / 8) * 30);
        QVERIFY(mask.beginStroke(point, 9, false));
        QVERIFY(mask.endStroke(point));
        QVERIFY(mask.historyBytes() <= budget);
    }
    int count = 0;
    while (mask.undo()) ++count;
    QVERIFY(count > 0);
    QVERIFY(count < 40);
    QVERIFY(mask.hasSelection()); // Pruning history must not erase older work.
    QVERIFY(mask.redo());
    QVERIFY(mask.canRedo());
    QVERIFY(mask.beginStroke(QPointF(245, 245), 7, false));
    QVERIFY(mask.endStroke(QPointF(245, 245)));
    QVERIFY(!mask.canRedo());
    QVERIFY(mask.historyBytes() <= budget);
}

void InpaintMaskTest::outsideStartAndEdges() {
    InpaintMask mask(QSize(64, 64));
    QVERIFY(!mask.beginStroke(QPointF(-2, 20), 10, false));
    QVERIFY(!mask.hasSelection());
    QVERIFY(mask.beginStroke(QPointF(4, 30), 10, false));
    mask.extendStroke(QPointF(-20, 30));
    QVERIFY(mask.endStroke(QPointF(-20, 30)));
    QCOMPARE(mask.image().constScanLine(30)[0], uchar(255));
    QCOMPARE(mask.image().constScanLine(5)[0], uchar(0));
    QCOMPARE(mask.image().constScanLine(30)[63], uchar(0));
    QVERIFY(mask.undo());
    QVERIFY(!mask.hasSelection());
}

void InpaintMaskTest::canvasCoordinatesRemainStableAcrossZoomAndPan() {
    QImage source(100, 80, QImage::Format_RGB32);
    source.fill(Qt::gray);
    InpaintCanvas canvas(source);
    canvas.resize(432, 352);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    canvas.fitImage();
    canvas.setBrushDiameter(10);
    QSignalSpy changed(&canvas, &InpaintCanvas::maskChanged);
    const QPointF from(20, 20), to(40, 20);
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, canvas.imageToWidget(from).toPoint());
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, canvas.imageToWidget(to).toPoint());
    QCOMPARE(changed.size(), 1);
    const QImage expected = canvas.mask().image().copy();
    canvas.undo();
    QVERIFY(!canvas.mask().hasSelection());
    canvas.setZoom(2, canvas.imageToWidget(QPointF(50, 40)));
    const QPoint panStart(200, 170), panEnd = panStart + QPoint(30, 20);
    QTest::mousePress(&canvas, Qt::MiddleButton, Qt::NoModifier, panStart);
    QTest::mouseRelease(&canvas, Qt::MiddleButton, Qt::NoModifier, panEnd);
    QVERIFY((canvas.widgetToImage(canvas.imageToWidget(from)) - from).manhattanLength() < 0.001);
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, canvas.imageToWidget(from).toPoint());
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, canvas.imageToWidget(to).toPoint());
    QCOMPARE(canvas.mask().image(), expected);
    canvas.undo();
    canvas.actualSize();
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, canvas.imageToWidget(from).toPoint());
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, canvas.imageToWidget(to).toPoint());
    QCOMPARE(canvas.mask().image(), expected);
    QCOMPARE(source.pixelColor(20, 20), QColor(Qt::gray));
}

void InpaintMaskTest::canvasWheelAnchorAndReadOnlyViews() {
    QImage source(100, 80, QImage::Format_RGB32);
    source.fill(Qt::gray);
    InpaintCanvas canvas(source);
    canvas.resize(432, 352);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    canvas.fitImage();
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, QPoint(3, 3));
    QVERIFY(!canvas.mask().hasSelection());
    const QPointF anchor(160, 120);
    const QPointF fixed = canvas.widgetToImage(anchor);
    const qreal before = canvas.zoom();
    QWheelEvent wheel(anchor, canvas.mapToGlobal(anchor.toPoint()), QPoint(), QPoint(0, 120),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&canvas, &wheel);
    QVERIFY(canvas.zoom() > before);
    QVERIFY((canvas.widgetToImage(anchor) - fixed).manhattanLength() < 0.001);
    for (const auto view : {InpaintCanvas::View::Original, InpaintCanvas::View::Result}) {
        canvas.setView(view);
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, canvas.imageToWidget(QPointF(40, 30)).toPoint());
        QVERIFY(!canvas.mask().hasSelection());
    }
    canvas.setView(InpaintCanvas::View::Mask);
    canvas.setEditingEnabled(false);
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, canvas.imageToWidget(QPointF(40, 30)).toPoint());
    QVERIFY(!canvas.mask().hasSelection());
}

void InpaintMaskTest::canvasInterruptedInteraction_data() {
    QTest::addColumn<int>("eventType");
    QTest::newRow("focus-out") << int(QEvent::FocusOut);
    QTest::newRow("window-deactivate") << int(QEvent::WindowDeactivate);
    QTest::newRow("hide") << int(QEvent::Hide);
    QTest::newRow("ungrab-mouse") << int(QEvent::UngrabMouse);
}

void InpaintMaskTest::canvasInterruptedInteraction() {
    QFETCH(int, eventType);
    QImage source(100, 80, QImage::Format_RGB32);
    source.fill(Qt::gray);
    InpaintCanvas canvas(source);
    canvas.resize(432, 352);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    canvas.fitImage();
    canvas.setBrushDiameter(10);
    QSignalSpy changed(&canvas, &InpaintCanvas::maskChanged);
    auto interrupt = [&] {
        if (eventType == QEvent::FocusOut) {
            QFocusEvent event(QEvent::FocusOut, Qt::OtherFocusReason);
            QApplication::sendEvent(&canvas, &event);
        } else {
            QEvent event(static_cast<QEvent::Type>(eventType));
            QApplication::sendEvent(&canvas, &event);
        }
    };
    const QPoint start = canvas.imageToWidget(QPointF(20, 20)).toPoint();
    const QPoint end = canvas.imageToWidget(QPointF(40, 20)).toPoint();
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(&canvas, end);
    QTest::keyPress(&canvas, Qt::Key_Space);
    interrupt(); // Mouse/key release may occur outside the application.
    QVERIFY(!canvas.mask().drawing());
    QCOMPARE(changed.size(), 1);
    QVERIFY(canvas.mask().canUndo());
    QCOMPARE(canvas.mask().image().constScanLine(20)[40], uchar(255));
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, end);
    QCOMPARE(changed.size(), 1);
    const QPoint next = canvas.imageToWidget(QPointF(70, 50)).toPoint();
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, next);
    QCOMPARE(canvas.mask().image().constScanLine(50)[70], uchar(255));
    QTest::mousePress(&canvas, Qt::MiddleButton, Qt::NoModifier, next);
    interrupt();
    QTest::mouseRelease(&canvas, Qt::MiddleButton, Qt::NoModifier, next);
    const QPoint last = canvas.imageToWidget(QPointF(20, 65)).toPoint();
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, last);
    QCOMPARE(canvas.mask().image().constScanLine(65)[20], uchar(255));
    QTest::keyRelease(&canvas, Qt::Key_Space);
}

void InpaintMaskTest::canvasUsesSourcePixelsWithDevicePixelRatio() {
    QImage source(100, 80, QImage::Format_RGB32);
    source.fill(Qt::red);
    source.setDevicePixelRatio(2.0);
    const auto* originalBits = source.constBits();
    InpaintCanvas canvas(source);
    canvas.resize(432, 352);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    canvas.fitImage();
    canvas.setView(InpaintCanvas::View::Original);
    auto visiblePixel = [&] {
        const QImage captured = canvas.grab().toImage();
        const QPointF position = canvas.imageToWidget(QPointF(90, 70)) * captured.devicePixelRatio();
        return captured.pixelColor(position.toPoint());
    };
    QCOMPARE(visiblePixel(), QColor(Qt::red));
    QImage result(source.size(), source.format());
    result.fill(Qt::green);
    result.setDevicePixelRatio(2.0);
    canvas.setResult(result);
    canvas.setView(InpaintCanvas::View::Result);
    QCOMPARE(visiblePixel(), QColor(Qt::green));
    QCOMPARE(source.devicePixelRatio(), 2.0);
    QCOMPARE(source.constBits(), originalBits);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(InpaintMask, InpaintMaskTest)
#include "InpaintMaskTest.moc"
