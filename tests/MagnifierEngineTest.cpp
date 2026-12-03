// P21 MagnifierEngine：输出尺寸、中心对应源点、倍率放大特征、圆形角透明 /
// 方形角不透明、边缘越界透明、退化输入安全。

#include "MagnifierEngine.h"

#include <QtTest>

using namespace magnifier;

namespace {

// 中心一点为红、其余白的图。
QImage dotImage(int w, int h, QPoint dot, QColor dotColor = QColor(220, 30, 30)) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(Qt::white);
    img.setPixelColor(dot, dotColor);
    return img;
}

// 竖直分界：x<split 为红，x>=split 为蓝。
QImage vSplit(int w, int h, int split) {
    QImage img(w, h, QImage::Format_ARGB32);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, x < split ? QColor(220, 30, 30) : QColor(30, 30, 220));
    return img;
}

}  // namespace

class MagnifierEngineTest : public QObject {
    Q_OBJECT
private slots:
    void outputSizeMatches();
    void centerSamplesSourceCenter();
    void zoomMagnifiesFeature();
    void higherZoomSamplesSmallerRegion();
    void circleMasksCorners();
    void squareKeepsCorners();
    void edgeOutOfBoundsTransparent();
    void degenerateInputsSafe();
};

void MagnifierEngineTest::outputSizeMatches() {
    const QImage out = renderPatch(dotImage(40, 40, QPoint(20, 20)),
                                   QPoint(20, 20), 4.0, 60, Shape::Square);
    QCOMPARE(out.size(), QSize(60, 60));
}

void MagnifierEngineTest::centerSamplesSourceCenter() {
    const QImage out = renderPatch(dotImage(40, 40, QPoint(20, 20)),
                                   QPoint(20, 20), 4.0, 40, Shape::Square);
    QCOMPARE(out.pixelColor(20, 20), QColor(220, 30, 30));   // 输出中心 = 源中心红点
    QCOMPARE(out.pixelColor(2, 2), QColor(255, 255, 255));   // 角落为白底
}

void MagnifierEngineTest::zoomMagnifiesFeature() {
    // 源中心 1px 红点，zoom=4 → 输出中心约 4px 宽红块。
    const QImage out = renderPatch(dotImage(40, 40, QPoint(20, 20)),
                                   QPoint(20, 20), 4.0, 40, Shape::Square);
    int redCount = 0;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 40; ++x)
            if (out.pixelColor(x, y) == QColor(220, 30, 30)) ++redCount;
    QVERIFY2(redCount >= 9, "zoom=4 下单像素特征应放大为约 4x4 块");
    QVERIFY2(redCount <= 25, "放大块不应过大");
}

void MagnifierEngineTest::higherZoomSamplesSmallerRegion() {
    // 分界在 x=20，中心 (20,20)。zoom 越高采样区域越小，越聚焦边界。
    const QImage src = vSplit(40, 40, 20);
    const QImage lowZoom = renderPatch(src, QPoint(20, 20), 2.0, 40, Shape::Square);
    const QImage highZoom = renderPatch(src, QPoint(20, 20), 8.0, 40, Shape::Square);
    // 两者中心左侧应红、右侧应蓝（边界都在输出中心附近）。
    QCOMPARE(lowZoom.pixelColor(8, 20), QColor(220, 30, 30));
    QCOMPARE(lowZoom.pixelColor(31, 20), QColor(30, 30, 220));
    QCOMPARE(highZoom.pixelColor(8, 20), QColor(220, 30, 30));
    QCOMPARE(highZoom.pixelColor(31, 20), QColor(30, 30, 220));
}

void MagnifierEngineTest::circleMasksCorners() {
    const QImage out = renderPatch(dotImage(40, 40, QPoint(20, 20)),
                                   QPoint(20, 20), 4.0, 40, Shape::Circle);
    QCOMPARE(out.pixelColor(0, 0).alpha(), 0);       // 角在内切圆外 → 透明
    QCOMPARE(out.pixelColor(39, 39).alpha(), 0);
    QVERIFY(out.pixelColor(20, 20).alpha() > 0);     // 中心不透明
}

void MagnifierEngineTest::squareKeepsCorners() {
    const QImage out = renderPatch(dotImage(40, 40, QPoint(20, 20)),
                                   QPoint(20, 20), 4.0, 40, Shape::Square);
    QCOMPARE(out.pixelColor(0, 0).alpha(), 255);     // 方形角不透明（源内）
}

void MagnifierEngineTest::edgeOutOfBoundsTransparent() {
    // 中心在左上角，放大区域大半越界 → 越界输出像素透明，不崩溃。
    const QImage out = renderPatch(dotImage(40, 40, QPoint(0, 0)),
                                   QPoint(0, 0), 4.0, 40, Shape::Square);
    QCOMPARE(out.size(), QSize(40, 40));
    QCOMPARE(out.pixelColor(0, 0).alpha(), 0);       // 左上输出对应源外 → 透明
    QVERIFY(out.pixelColor(39, 39).alpha() > 0);     // 右下输出对应源内 → 不透明
}

void MagnifierEngineTest::degenerateInputsSafe() {
    const QImage src = dotImage(40, 40, QPoint(20, 20));
    QVERIFY(renderPatch(QImage(), QPoint(0, 0), 4.0, 40, Shape::Square).isNull());
    QVERIFY(renderPatch(src, QPoint(20, 20), 0.5, 40, Shape::Square).isNull());  // zoom<1
    QVERIFY(renderPatch(src, QPoint(20, 20), 4.0, 0, Shape::Square).isNull());   // outSize<1
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(MagnifierEngine, MagnifierEngineTest)
#include "MagnifierEngineTest.moc"
