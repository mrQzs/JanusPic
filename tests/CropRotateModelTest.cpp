// 裁剪/旋转工作台纯逻辑：裁剪框读数、比例约束、手柄拖拽几何、旋转翻转状态、
// 角度钳制与合成（angle==0 路径不依赖 OpenCV）。

#include "CropRotateModel.h"

#include <QImage>
#include <QtTest>

using geometry::CropRotateModel;
using Grip = geometry::CropRotateModel::Grip;

namespace {
// 64x48：上半红下半蓝，便于合成后按区域断言。
QImage makeProbe() {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(QColor(220, 30, 30));
    for (int y = 24; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            img.setPixelColor(x, y, QColor(30, 30, 220));
    return img;
}
}  // namespace

class CropRotateModelTest : public QObject {
    Q_OBJECT
private slots:
    void orientedSizeSwapsOnQuarterTurns();
    void defaultBoxReadouts();
    void fixedRatioCentersBox();
    void lockedRatioHeldDuringCornerDrag();
    void moveGripStaysInBounds();
    void cornerDragResizesFree();
    void minSizeEnforced();
    void rotateFlipState();
    void angleClampAndText();
    void composeRotatesAndCropsWithoutOpenCv();
    void composeCropsExpectedPixels();
    void resetRestoresDefaults();

    // P11 底栏撤销:快照/恢复全字段往返。
    void snapshotRestoreRoundtrip() {
        geometry::CropRotateModel m(QSize(400, 300));
        const auto before = m.snapshot();
        m.rotateClockwise();
        m.flipHorizontal();
        m.setAngle(7.5);
        m.setFixedRatio(1.0);
        m.dragBy(geometry::CropRotateModel::Grip::Move, QPointF(0.05, 0.05));
        const auto after = m.snapshot();
        QVERIFY(!(before == after));
        m.restore(before);
        QVERIFY(m.snapshot() == before);
        QCOMPARE(m.rot90(), 0);
        QCOMPARE(m.angle(), 0.0);
        QVERIFY(!m.flipH());
        m.restore(after);
        QVERIFY(m.snapshot() == after);
        QCOMPARE(m.rot90(), 90);
        QVERIFY(m.ratioLocked());
        QCOMPARE(m.ratio(), 1.0);
        QVERIFY(!m.flipV());
        // 越界快照:restore 后 clampBox 收回图内。
        auto wild = after;
        wild.box = QRectF(-0.4, -0.4, 2.0, 2.0);
        m.restore(wild);
        QVERIFY(QRectF(0, 0, 1, 1).contains(m.snapshot().box));
    }
};

void CropRotateModelTest::orientedSizeSwapsOnQuarterTurns() {
    CropRotateModel m(QSize(4000, 2667));
    QCOMPARE(m.orientedSize(), QSize(4000, 2667));
    m.rotateClockwise();
    QCOMPARE(m.orientedSize(), QSize(2667, 4000));   // 90/270 换边
    m.rotateClockwise();
    QCOMPARE(m.orientedSize(), QSize(4000, 2667));   // 180 复原边
}

void CropRotateModelTest::defaultBoxReadouts() {
    CropRotateModel m(QSize(1000, 1000));
    QCOMPARE(m.cropRect(), QRect(80, 100, 840, 800));
    QCOMPARE(m.cropPixelSize(), QSize(840, 800));
    QCOMPARE(m.areaPercent(), 67);                   // round(0.84*0.80*100)
}

void CropRotateModelTest::fixedRatioCentersBox() {
    CropRotateModel m(QSize(1000, 1000));
    m.setFixedRatio(1.0);
    QVERIFY(m.ratioLocked());
    QCOMPARE(m.ratioText(), QStringLiteral("1 : 1"));

    m.setFixedRatio(16.0 / 9.0);
    QCOMPARE(m.ratioText(), QStringLiteral("16 : 9"));
}

void CropRotateModelTest::lockedRatioHeldDuringCornerDrag() {
    CropRotateModel m(QSize(1000, 1000));
    m.setFixedRatio(1.5);                            // 3:2
    m.dragBy(Grip::BottomRight, QPointF(-0.1, 0.0)); // 缩窄，高度应随比例联动
    const QSize s = m.cropPixelSize();
    const double r = double(s.width()) / double(s.height());
    QVERIFY2(std::abs(r - 1.5) < 0.1, qPrintable(QString::number(r)));
}

void CropRotateModelTest::moveGripStaysInBounds() {
    CropRotateModel m(QSize(1000, 1000));
    m.dragBy(Grip::Move, QPointF(5.0, 5.0));         // 远超右下
    const QRect rc = m.cropRect();
    QVERIFY(rc.left() >= 0 && rc.top() >= 0);
    QVERIFY(rc.right() <= 999 && rc.bottom() <= 999);
}

void CropRotateModelTest::cornerDragResizesFree() {
    CropRotateModel m(QSize(1000, 1000));
    const int w0 = m.cropPixelSize().width();
    m.dragBy(Grip::Right, QPointF(0.1, 0.0));        // 右边外扩
    QVERIFY(m.cropPixelSize().width() > w0);
}

void CropRotateModelTest::minSizeEnforced() {
    CropRotateModel m(QSize(1000, 1000));
    m.dragBy(Grip::Right, QPointF(-1.0, 0.0));       // 强行压扁
    QVERIFY(m.box().width() >= 0.06 - 1e-9);         // 不低于最小边
}

void CropRotateModelTest::rotateFlipState() {
    CropRotateModel m(QSize(100, 100));
    m.rotateClockwise(); m.rotateClockwise();
    m.rotateClockwise(); m.rotateClockwise();
    QCOMPARE(m.rot90(), 0);                          // 四次回到 0
    m.rotateCounterClockwise();
    QCOMPARE(m.rot90(), 270);
    QVERIFY(!m.flipH());
    m.flipHorizontal();
    QVERIFY(m.flipH());
    m.flipVertical(); m.flipVertical();
    QVERIFY(!m.flipV());
}

void CropRotateModelTest::angleClampAndText() {
    CropRotateModel m(QSize(100, 100));
    m.setAngle(100.0);
    QCOMPARE(m.angle(), 45.0);
    m.setAngle(-90.0);
    QCOMPARE(m.angle(), -45.0);
    m.setAngle(1.5);
    QCOMPARE(m.angleText(), QStringLiteral("+1.5°"));
    m.setAngle(0.0);
    QCOMPARE(m.angleText(), QStringLiteral("0.0°"));
}

void CropRotateModelTest::composeRotatesAndCropsWithoutOpenCv() {
    CropRotateModel m(QSize(64, 48));
    m.rotateClockwise();                             // oriented 48x64
    const QImage out = m.compose(makeProbe());
    QVERIFY(!out.isNull());
    QCOMPARE(out.size(), m.cropRect().size());       // 合成尺寸=裁剪矩形（旋转后空间）
}

void CropRotateModelTest::composeCropsExpectedPixels() {
    CropRotateModel m(QSize(64, 48));                // rot0、默认框
    const QImage out = m.compose(makeProbe());
    QVERIFY(!out.isNull());
    // 默认框起于源 (5,5)，落在上半红区 → 合成左上像素应为红。
    QCOMPARE(out.pixelColor(0, 0), QColor(220, 30, 30));
}

void CropRotateModelTest::resetRestoresDefaults() {
    CropRotateModel m(QSize(1000, 1000));
    m.setFixedRatio(1.0);
    m.rotateClockwise();
    m.flipHorizontal();
    m.setAngle(10.0);
    m.reset();
    QCOMPARE(m.rot90(), 0);
    QVERIFY(!m.ratioLocked());
    QVERIFY(!m.flipH());
    QCOMPARE(m.angle(), 0.0);
    QCOMPARE(m.box(), CropRotateModel::defaultBox());
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(CropRotateModel, CropRotateModelTest)
#include "CropRotateModelTest.moc"
