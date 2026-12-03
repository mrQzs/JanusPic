#include "AerialOverlay.h"

#include <QtTest>
#include <QApplication>
#include <QImage>
#include <QSignalSpy>

using namespace janus::ui;

class AerialOverlayTest : public QObject {
    Q_OBJECT
private slots:
    void overlayToImageMapsLinearly();
    void emptyOverlayReturnsZero();
    void clickEmitsCenterRequested();
    void setImageDataResizesWidget();
};

void AerialOverlayTest::overlayToImageMapsLinearly() {
    AerialOverlay ov;
    QImage preview(180, 120, QImage::Format_RGB32);
    preview.fill(Qt::black);
    ov.setImageData(preview, QSize(1800, 1200));

    // B3-02:缩略图从 (kPad, kPad) 起画;内距上的点夹到图边。
    const QPoint o(AerialOverlay::kPad, AerialOverlay::kPad);
    QCOMPARE(ov.overlayToImage(o + QPoint(0, 0)),     QPointF(0.0, 0.0));
    QCOMPARE(ov.overlayToImage(o + QPoint(180, 120)), QPointF(1800.0, 1200.0));
    QCOMPARE(ov.overlayToImage(o + QPoint(90, 60)),   QPointF(900.0, 600.0));
    QCOMPARE(ov.overlayToImage(o + QPoint(45, 30)),   QPointF(450.0, 300.0));
    QCOMPARE(ov.overlayToImage(QPoint(0, 0)),         QPointF(0.0, 0.0));
}

void AerialOverlayTest::emptyOverlayReturnsZero() {
    AerialOverlay ov;
    QCOMPARE(ov.overlayToImage(QPoint(50, 50)), QPointF(0.0, 0.0));
    QVERIFY(!ov.hasPreview());

    // 显式置空也不应崩
    ov.setImageData(QImage(), QSize());
    QCOMPARE(ov.overlayToImage(QPoint(10, 10)), QPointF(0.0, 0.0));
    QVERIFY(!ov.hasPreview());
}

void AerialOverlayTest::clickEmitsCenterRequested() {
    AerialOverlay ov;
    QImage preview(180, 120, QImage::Format_RGB32);
    preview.fill(Qt::black);
    ov.setImageData(preview, QSize(1800, 1200));

    QSignalSpy spy(&ov, &AerialOverlay::centerRequested);
    QTest::mousePress(&ov, Qt::LeftButton, Qt::NoModifier,
                      QPoint(90 + AerialOverlay::kPad, 60 + AerialOverlay::kPad));
    QCOMPARE(spy.count(), 1);
    const auto pt = spy.takeFirst().at(0).value<QPointF>();
    QCOMPARE(pt, QPointF(900.0, 600.0));

    // 右键不应触发
    QTest::mousePress(&ov, Qt::RightButton, Qt::NoModifier, QPoint(45, 30));
    QCOMPARE(spy.count(), 0);
}

void AerialOverlayTest::setImageDataResizesWidget() {
    AerialOverlay ov;
    QImage preview(160, 90, QImage::Format_RGB32);
    preview.fill(Qt::white);
    ov.setImageData(preview, QSize(1600, 900));
    QCOMPARE(ov.width(), 160 + 2 * AerialOverlay::kPad);   // 内距 + 底行缩放读数
    QVERIFY(ov.height() > 90 + 2 * AerialOverlay::kPad);
    QVERIFY(ov.hasPreview());

    ov.setImageData(QImage(), QSize());
    QCOMPARE(ov.size(), QSize(0, 0));
    QVERIFY(!ov.hasPreview());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(AerialOverlay, AerialOverlayTest)
#include "AerialOverlayTest.moc"
