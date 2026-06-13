// P13 ColorAdjustEngine：恒等判定、亮度/对比度/Gamma 按管线公式精确断言、
// 饱和度 0 灰化、色温通道增益方向、alpha 保持、失败安全。

#include "ColorAdjustEngine.h"

#include <QtMath>
#include <QtTest>

using color_adjust::Params;

namespace {

QImage solid(int r, int g, int b, int a = 255) {
    QImage img(4, 4, QImage::Format_ARGB32);
    img.fill(QColor(r, g, b, a));
    return img;
}

// 与引擎文档一致的标量管线参考实现（单通道，增益置 1）。
int reference(int v8, const Params& p, double gain = 1.0) {
    double v = v8 / 255.0 * gain;
    v += p.shadows / 100.0 * (1.0 - v) * (1.0 - v) * 0.5;
    v += p.highlights / 100.0 * v * v * 0.5;
    v += p.brightness / 100.0 * 0.5;
    v = (v - 0.5) * p.contrast + 0.5;
    v = qBound(0.0, v, 1.0);
    v = qPow(v, 1.0 / p.gamma);
    return qRound(qBound(0.0, v, 1.0) * 255.0);
}

}  // namespace

class ColorAdjustEngineTest : public QObject {
    Q_OBJECT
private slots:
    void identityReturnsSamePixels();
    void brightnessContrastGammaMatchFormula();
    void saturationZeroProducesGray();
    void temperatureShiftsChannels();
    void alphaPreserved();
    void nullInputFailsSafely();
};

void ColorAdjustEngineTest::identityReturnsSamePixels() {
    Params p;
    QVERIFY(p.isIdentity());
    const QImage src = solid(120, 80, 200);
    const QImage out = color_adjust::apply(src, p);
    QCOMPARE(out, src);

    p.brightness = 10;
    QVERIFY(!p.isIdentity());
}

void ColorAdjustEngineTest::brightnessContrastGammaMatchFormula() {
    Params p;
    p.brightness = 40;
    p.contrast   = 1.5;
    p.gamma      = 2.2;
    const QImage out = color_adjust::apply(solid(100, 100, 100), p);
    const int expect = reference(100, p);
    QCOMPARE(out.pixelColor(2, 2).red(),   expect);
    QCOMPARE(out.pixelColor(2, 2).green(), expect);
    QCOMPARE(out.pixelColor(2, 2).blue(),  expect);

    // 方向校验：负亮度压暗。
    Params dark;
    dark.brightness = -60;
    QVERIFY(color_adjust::apply(solid(128, 128, 128), dark).pixelColor(0, 0).red() < 128);

    // 阴影抬升只显著作用于暗部。
    Params sh;
    sh.shadows = 80;
    const int darkLift = color_adjust::apply(solid(30, 30, 30), sh).pixelColor(0, 0).red() - 30;
    const int brightLift =
        color_adjust::apply(solid(220, 220, 220), sh).pixelColor(0, 0).red() - 220;
    QVERIFY2(darkLift > brightLift + 10, "阴影参数应主要抬升暗部");
}

void ColorAdjustEngineTest::saturationZeroProducesGray() {
    Params p;
    p.saturation = 0.0;
    const QImage out = color_adjust::apply(solid(200, 60, 20), p);
    const QColor c = out.pixelColor(1, 1);
    QCOMPARE(c.red(), c.green());
    QCOMPARE(c.green(), c.blue());
    // Rec.601 luma ≈ 0.299*200 + 0.587*60 + 0.114*20 ≈ 97
    QVERIFY(qAbs(c.red() - 97) <= 2);

    // 增饱和：主导通道更高。
    Params boost;
    boost.saturation = 2.0;
    const QColor b = color_adjust::apply(solid(200, 60, 20), boost).pixelColor(1, 1);
    QVERIFY(b.red() > 200 - 5);
    QVERIFY(b.green() < 60);
}

void ColorAdjustEngineTest::temperatureShiftsChannels() {
    Params warm;
    warm.temperature = 60;
    const QColor w = color_adjust::apply(solid(128, 128, 128), warm).pixelColor(0, 0);
    QVERIFY(w.red() > 128);
    QVERIFY(w.blue() < 128);

    Params green;
    green.tint = 60;
    const QColor g = color_adjust::apply(solid(128, 128, 128), green).pixelColor(0, 0);
    QVERIFY(g.green() > 128);
    QCOMPARE(g.red(), 128);
}

void ColorAdjustEngineTest::alphaPreserved() {
    Params p;
    p.brightness = 30;
    p.saturation = 0.5;
    const QImage out = color_adjust::apply(solid(100, 150, 200, 77), p);
    QCOMPARE(out.pixelColor(0, 0).alpha(), 77);
}

void ColorAdjustEngineTest::nullInputFailsSafely() {
    Params p;
    p.brightness = 10;
    QVERIFY(color_adjust::apply(QImage(), p).isNull());
}

QTEST_MAIN(ColorAdjustEngineTest)
#include "ColorAdjustEngineTest.moc"
