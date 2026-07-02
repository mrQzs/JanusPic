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

// ---- P13 扩容:曲线 / HSL / 白黑 / 自然饱和 / 预设表 / 吸管 ----

void sampleCurveIdentityAndMonotone() {
    uchar lut[256];
    color_adjust::sampleCurve({}, lut);            // 空 = 恒等
    QCOMPARE(int(lut[0]), 0);
    QCOMPARE(int(lut[128]), 128);
    QCOMPARE(int(lut[255]), 255);
    // 提升中调的 S 曲线:中灰上移,端点锚定,单调不回折。
    color_adjust::CurvePoints pts{QPointF(0, 0), QPointF(0.5, 0.7), QPointF(1, 1)};
    color_adjust::sampleCurve(pts, lut);
    QCOMPARE(int(lut[0]), 0);
    QCOMPARE(int(lut[255]), 255);
    QVERIFY(lut[128] > 160);
    for (int i = 1; i < 256; ++i) QVERIFY(lut[i] >= lut[i - 1]);
}

void curveLiftsMidtones() {
    QImage src(8, 8, QImage::Format_ARGB32);
    src.fill(QColor(128, 128, 128));
    color_adjust::Params p;
    p.curveRgb = {QPointF(0, 0), QPointF(0.5, 0.72), QPointF(1, 1)};
    const QImage out = color_adjust::apply(src, p);
    QVERIFY(out.pixelColor(4, 4).red() > 160);
}

void whitesAndBlacksShiftEndpoints() {
    QImage bright(8, 8, QImage::Format_ARGB32);
    bright.fill(QColor(220, 220, 220));
    color_adjust::Params wp;
    wp.whites = 100;
    QVERIFY(color_adjust::apply(bright, wp).pixelColor(4, 4).red() > 230);
    QImage dark(8, 8, QImage::Format_ARGB32);
    dark.fill(QColor(40, 40, 40));
    color_adjust::Params bp;
    bp.blacks = -100;
    QVERIFY(color_adjust::apply(dark, bp).pixelColor(4, 4).red() < 30);
}

void hslShiftsOnlyTargetHueDomain() {
    QImage src(2, 1, QImage::Format_ARGB32);
    src.setPixelColor(0, 0, QColor(200, 40, 40));    // 红域
    src.setPixelColor(1, 0, QColor(40, 200, 40));    // 绿域
    color_adjust::Params p;
    p.hsl[0].saturation = -100;                       // 仅红域去饱和
    const QImage out = color_adjust::apply(src, p);
    const QColor red = out.pixelColor(0, 0);
    const QColor green = out.pixelColor(1, 0);
    QVERIFY(qAbs(red.red() - red.green()) < 60);      // 红像素显著趋灰
    QVERIFY(green.green() - green.red() > 120);       // 绿像素基本不动
}

void vibranceBoostsLowSaturationMore() {
    QImage src(2, 1, QImage::Format_ARGB32);
    src.setPixelColor(0, 0, QColor(140, 120, 120));   // 低饱和
    src.setPixelColor(1, 0, QColor(230, 30, 30));     // 高饱和
    color_adjust::Params p;
    p.vibrance = 100;
    const QImage out = color_adjust::apply(src, p);
    const auto sat = [](const QColor& c) {
        const int mx = qMax(c.red(), qMax(c.green(), c.blue()));
        const int mn = qMin(c.red(), qMin(c.green(), c.blue()));
        return mx - mn;
    };
    // vibrance 语义:低饱和像素的比例增幅更大(绝对增量受 clamp 影响)。
    const double lowRatio = double(sat(out.pixelColor(0, 0))) / 20.0;
    const double highRatio = double(sat(out.pixelColor(1, 0))) / 200.0;
    QVERIFY(lowRatio > 1.4);                    // 低饱和显著增
    QVERIFY(lowRatio > highRatio);              // 比例增幅大于高饱和
}

void builtinPresetTableMatchesDesign() {
    const auto presets = color_adjust::builtinPresets();
    QCOMPARE(presets.size(), 8);
    QCOMPARE(presets[0].name, QStringLiteral("自动"));
    QCOMPARE(presets[1].name, QStringLiteral("原始"));
    QVERIFY(presets[1].params.isIdentity());
    QCOMPARE(presets[5].name, QStringLiteral("黑白"));
    QCOMPARE(presets[5].params.vibrance, -100);
    QCOMPARE(presets[5].params.saturation, 0.0);   // sat -100 → 倍率 0
    QCOMPARE(presets[7].name, QStringLiteral("褪色"));
    QCOMPARE(presets[7].params.blacks, 22);
}

void wbPresetTableMatchesDesign() {
    const auto wb = color_adjust::wbPresets();
    QCOMPARE(wb.size(), 6);
    QCOMPARE(wb[3].name, QStringLiteral("钨丝灯"));
    QCOMPARE(wb[3].temp, -42);
    QCOMPARE(wb[3].tint, 6);
}

void neutralizePickCompensatesCast() {
    // 偏蓝样本(冷) → 需正色温补暖;偏绿样本 → 负色调补品红。
    int t = 0, ti = 0;
    color_adjust::neutralizeFromSample(QColor(110, 120, 150), &t, &ti);
    QVERIFY(t > 0);
    color_adjust::neutralizeFromSample(QColor(120, 160, 120), &t, &ti);
    QVERIFY(ti < 0);
    // 中性灰样本:两者近零。
    color_adjust::neutralizeFromSample(QColor(128, 128, 128), &t, &ti);
    QCOMPARE(t, 0);
    QCOMPARE(ti, 0);
}

void sharpenAndDenoiseAreDirectional() {
    // 棋盘:锐化提升相邻差,降噪降低相邻差。
    QImage src(32, 32, QImage::Format_ARGB32);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
            src.setPixelColor(x, y, ((x / 2 + y / 2) % 2) ? QColor(90, 90, 90)
                                                          : QColor(170, 170, 170));
    const auto contrastAt = [](const QImage& img) {
        return qAbs(img.pixelColor(16, 16).red() - img.pixelColor(18, 16).red());
    };
    color_adjust::Params sp;
    sp.sharpen = 100;
    color_adjust::Params dp;
    dp.denoise = 100;
    const int base = contrastAt(src);
    QVERIFY(contrastAt(color_adjust::apply(src, sp)) >= base);
    QVERIFY(contrastAt(color_adjust::apply(src, dp)) < base);
}

void grayPixelsImmuneToHslDomains() {
    // 灰像素无色相:红域 lightness 拉满不得影响灰(Codex review)。
    QImage src(4, 4, QImage::Format_ARGB32);
    src.fill(QColor(128, 128, 128));
    color_adjust::Params p;
    p.hsl[0].lightness = 100;
    const QColor c = color_adjust::apply(src, p).pixelColor(2, 2);
    QVERIFY(qAbs(c.red() - 128) <= 2);
}

void duplicateCurveXIsStable() {
    // 重复 x 控制点:去重后单调稳定,无巨幅插值。
    uchar lut[256];
    color_adjust::CurvePoints pts{QPointF(0, 0), QPointF(0.5, 0.2),
                                  QPointF(0.5, 0.9), QPointF(1, 1)};
    color_adjust::sampleCurve(pts, lut);
    for (int i = 1; i < 256; ++i) QVERIFY(lut[i] >= lut[i - 1]);
    QCOMPARE(int(lut[0]), 0);
    QCOMPARE(int(lut[255]), 255);
}

void saturationVibranceComboIsBounded() {
    // sat=3 × vibrance=100:总倍率被夹,输出无反相且保持有序截断。
    QImage src(2, 1, QImage::Format_ARGB32);
    src.setPixelColor(0, 0, QColor(180, 100, 100));
    color_adjust::Params p;
    p.saturation = 3.0;
    p.vibrance = 100;
    const QColor c = color_adjust::apply(src, p).pixelColor(0, 0);
    QVERIFY(c.red() >= c.green());   // 主色方向不反转
    QVERIFY(c.green() >= 0 && c.blue() >= 0);
}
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
