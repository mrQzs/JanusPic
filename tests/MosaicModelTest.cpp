// 马赛克工作台纯逻辑：选区增删移、像素矩形映射、强度钳制、风格设置、
// 多选区合成（黑块风格可像素级断言，纯 Qt 不依赖 OpenCV）。

#include "MosaicModel.h"

#include <QImage>
#include <QtTest>

using mosaic::MosaicModel;
using mosaic::Style;

namespace {
// 64x48 纯红，便于断言被打码区域改变、区域外保持红。
QImage makeRed() {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(QColor(220, 30, 30));
    return img;
}
}  // namespace

class MosaicModelTest : public QObject {
    Q_OBJECT
private slots:
    void brushRegionAddMoveCompose();   // C3
    void addRegionAssignsIdsClampsAndRejectsTiny();
    void moveRegionStaysInBounds();
    void removeAndClear();
    void pixelRectMapsToImage();
    void strengthClampedAtLeastOne();
    void styleRoundTrips();
    void composeBlackensRegionKeepsOutside();
    void composeNoRegionsReturnsCopy();
    void composeMapsAgainstSourceWhenSizeUnset();

    // P15:形状存取与 compose 经 spec(椭圆角落保留)。
    void shapeAndFeatherRoundtrip() {
        mosaic::MosaicModel m(QSize(100, 100));
        m.setDrawShape(mosaic::Shape::Ellipse);
        QCOMPARE(m.drawShape(), mosaic::Shape::Ellipse);
        const int id = m.addRegion(QRectF(0, 0, 1, 1), mosaic::Shape::Ellipse);
        QVERIFY(id > 0);
        QCOMPARE(m.regions().first().shape, mosaic::Shape::Ellipse);
        m.setStyle(mosaic::Style::SolidColor);
        m.setSolidColor(QColor(10, 20, 30));
        m.setFeather(50);                       // 越界钳到 40
        QCOMPARE(m.feather(), 40);
        m.setFeather(0);
        QImage src(100, 100, QImage::Format_ARGB32);
        src.fill(QColor(240, 240, 240));
        const QImage out = m.compose(src);
        QCOMPARE(out.pixelColor(50, 50), QColor(10, 20, 30));    // 椭圆心
        QCOMPARE(out.pixelColor(2, 2), QColor(240, 240, 240));   // 角落
    }
};

void MosaicModelTest::addRegionAssignsIdsClampsAndRejectsTiny() {
    MosaicModel m(QSize(100, 100));
    const int a = m.addRegion(QRectF(0.1, 0.1, 0.3, 0.3));
    const int b = m.addRegion(QRectF(0.5, 0.5, 0.4, 0.4));
    QVERIFY(a > 0 && b > 0 && a != b);
    QCOMPARE(m.count(), 2);
    QCOMPARE(m.addRegion(QRectF(0.0, 0.0, 0.001, 0.5)), -1);   // 过小拒收
    QCOMPARE(m.count(), 2);
    // 越界框收进后被钳制在 [0,1]。
    const int c = m.addRegion(QRectF(0.9, 0.9, 0.5, 0.5));
    const auto* rc = m.regionAt(c);
    QVERIFY(rc);
    QVERIFY(rc->box.x() + rc->box.width()  <= 1.0 + 1e-9);
    QVERIFY(rc->box.y() + rc->box.height() <= 1.0 + 1e-9);
}

void MosaicModelTest::moveRegionStaysInBounds() {
    MosaicModel m(QSize(100, 100));
    const int id = m.addRegion(QRectF(0.4, 0.4, 0.2, 0.2));
    QVERIFY(m.moveRegion(id, QPointF(5.0, 5.0)));     // 远超右下
    const auto* r = m.regionAt(id);
    QVERIFY(r);
    QVERIFY(r->box.right()  <= 1.0 + 1e-9);
    QVERIFY(r->box.bottom() <= 1.0 + 1e-9);
    QVERIFY(!m.moveRegion(999, QPointF(0.1, 0.1)));   // 未知 id
}

void MosaicModelTest::removeAndClear() {
    MosaicModel m(QSize(100, 100));
    const int a = m.addRegion(QRectF(0.1, 0.1, 0.2, 0.2));
    m.addRegion(QRectF(0.5, 0.5, 0.2, 0.2));
    QVERIFY(m.removeRegion(a));
    QCOMPARE(m.count(), 1);
    QVERIFY(!m.removeRegion(a));                       // 已删
    m.clear();
    QCOMPARE(m.count(), 0);
}

void MosaicModelTest::pixelRectMapsToImage() {
    MosaicModel m(QSize(200, 100));
    const int id = m.addRegion(QRectF(0.25, 0.5, 0.5, 0.5));
    const auto* r = m.regionAt(id);
    QVERIFY(r);
    QCOMPARE(m.pixelRect(*r), QRect(50, 50, 100, 50));
}

void MosaicModelTest::strengthClampedAtLeastOne() {
    MosaicModel m(QSize(50, 50));
    m.setStrength(0);
    QCOMPARE(m.strength(), 1);
    m.setStrength(-5);
    QCOMPARE(m.strength(), 1);
    m.setStrength(20);
    QCOMPARE(m.strength(), 20);
}

void MosaicModelTest::styleRoundTrips() {
    MosaicModel m(QSize(50, 50));
    QCOMPARE(m.style(), Style::PixelBlock);
    m.setStyle(Style::GaussianBlur);
    QCOMPARE(m.style(), Style::GaussianBlur);
    m.setStyle(Style::BlackBlock);
    QCOMPARE(m.style(), Style::BlackBlock);
}

void MosaicModelTest::composeBlackensRegionKeepsOutside() {
    MosaicModel m(QSize(64, 48));
    m.setStyle(Style::BlackBlock);
    m.addRegion(QRectF(0.25, 0.25, 0.5, 0.5));   // 中央区域
    const QImage out = m.compose(makeRed());
    QVERIFY(!out.isNull());
    QCOMPARE(out.pixelColor(32, 24), QColor(0, 0, 0));        // 区域内变黑
    QCOMPARE(out.pixelColor(1, 1),   QColor(220, 30, 30));    // 区域外仍红
}

void MosaicModelTest::composeNoRegionsReturnsCopy() {
    MosaicModel m(QSize(64, 48));
    const QImage src = makeRed();
    const QImage out = m.compose(src);
    QCOMPARE(out.size(), src.size());
    QCOMPARE(out.pixelColor(10, 10), QColor(220, 30, 30));
}

// Codex review P2 回归：模型未设 imageSize（或与实际源不一致）时，compose 仍按
// 传入源图尺寸映射选区，正确打码而非静默落空。
void MosaicModelTest::composeMapsAgainstSourceWhenSizeUnset() {
    MosaicModel m;                                   // 默认构造：imageSize 未设
    m.setStyle(Style::BlackBlock);
    m.addRegion(QRectF(0.25, 0.25, 0.5, 0.5));
    const QImage out = m.compose(makeRed());         // 源 64x48
    QVERIFY(!out.isNull());
    QCOMPARE(out.pixelColor(32, 24), QColor(0, 0, 0));        // 中央仍被打码
    QCOMPARE(out.pixelColor(1, 1),   QColor(220, 30, 30));
}

// ---- C3 画笔区域:增删/移动同步/compose 像素映射 ----
void MosaicModelTest::brushRegionAddMoveCompose() {
    mosaic::MosaicModel m(QSize(100, 100));
    QVERIFY(m.addBrushRegion({}, 0.05) == -1);              // 空笔画拒收
    QVERIFY(m.addBrushRegion({QPointF(0.3, 0.5)}, 0.0) == -1);   // 零半径拒收
    const int id = m.addBrushRegion(
        {QPointF(0.2, 0.5), QPointF(0.6, 0.5)}, 0.05);
    QVERIFY(id > 0);
    const auto* r = m.regionAt(id);
    QVERIFY(r);
    QCOMPARE(r->shape, mosaic::Shape::Brush);
    QCOMPARE(r->strokeNorm.size(), 2);

    // 移动:笔画点与包围盒同步平移。
    const QPointF before = r->strokeNorm.first();
    QVERIFY(m.moveRegion(id, QPointF(0.1, 0.0)));
    QCOMPARE(m.regionAt(id)->strokeNorm.first().x(), before.x() + 0.1);

    // compose:笔迹处被打码(纯色可断言)。
    m.setStyle(mosaic::Style::SolidColor);
    m.setSolidColor(Qt::blue);
    QImage src(100, 100, QImage::Format_ARGB32);
    src.fill(QColor(240, 240, 240));
    const QImage out = m.compose(src);
    QCOMPARE(out.pixelColor(50, 50), QColor(Qt::blue));     // 笔迹中段
    QCOMPARE(out.pixelColor(50, 10), QColor(240, 240, 240)); // 远处原样
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(MosaicModel, MosaicModelTest)
#include "MosaicModelTest.moc"
