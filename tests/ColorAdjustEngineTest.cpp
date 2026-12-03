// P13 ColorAdjustEngine：恒等判定、亮度/对比度/Gamma 按管线公式精确断言、
// 饱和度 0 灰化、色温通道增益方向、alpha 保持、失败安全。

#include "ColorAdjustEngine.h"

#include <QtMath>
#include <QtTest>

#include <cmath>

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

// ---- 16e:16-bit 分支(65536 级直索引 LUT + HSL/饱和浮点,设计 D3)----

void deepIdentityReturnsSource() {
    QImage img(4, 4, QImage::Format_RGBA64);
    img.fill(QColor(80, 120, 200));
    const QImage out = color_adjust::apply(img, Params{});
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    QCOMPARE(out.constBits(), img.constBits());   // isIdentity 原样返回(隐式共享)
}

void deepOutputKeepsRgba64AndAlpha() {
    QImage img(4, 4, QImage::Format_RGBA64);
    QRgba64 px = qRgba64(30000, 20000, 10000, 51400);
    for (int y = 0; y < 4; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 4; ++x) row[x] = px;
    }
    Params p; p.brightness = 30;
    const QImage out = color_adjust::apply(img, p);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(1))[2];
    QCOMPARE(o.alpha(), quint16(51400));           // alpha 16-bit 保真
    QVERIFY(o.red() > px.red());                   // 亮度方向正确
}

void deepBrightnessMatchesFloatReference() {
    QImage img(2, 1, QImage::Format_RGBA64);
    auto* row = reinterpret_cast<QRgba64*>(img.scanLine(0));
    row[0] = qRgba64(32768, 16384, 49152, 65535);
    row[1] = qRgba64(257, 65000, 8192, 65535);
    Params p; p.brightness = 25; p.contrast = 1.3; p.gamma = 1.4;
    const QImage out = color_adjust::apply(img, p);
    const auto* o = reinterpret_cast<const QRgba64*>(out.constScanLine(0));
    auto ref16 = [&p](quint16 v) {
        double x = v / 65535.0;
        x += p.brightness / 100.0 * 0.5;
        x = (x - 0.5) * p.contrast + 0.5;
        x = qBound(0.0, x, 1.0);
        x = qPow(x, 1.0 / p.gamma);
        return quint16(qRound(qBound(0.0, x, 1.0) * 65535.0));
    };
    QVERIFY(qAbs(int(o[0].red())   - int(ref16(32768))) <= 2);
    QVERIFY(qAbs(int(o[0].green()) - int(ref16(16384))) <= 2);
    QVERIFY(qAbs(int(o[1].green()) - int(ref16(65000))) <= 2);
    QVERIFY(qAbs(int(o[1].red())   - int(ref16(257)))   <= 2);
}

void deepPathAgreesWithShallowWithinOne() {
    // 验收 4(无曲线):代表性滑杆参数下,8-bit 源走 8 路径 vs 同源 ×257 升
    // 16 走 16 路径再降 8(qRound(c/257)),逐像素 ±1——D3 求值点重合性质,
    // 两路径仅输出量化不同。
    QImage shallow(256, 1, QImage::Format_ARGB32);
    QImage deep(256, 1, QImage::Format_RGBA64);
    auto* srow = reinterpret_cast<QRgb*>(shallow.scanLine(0));
    auto* drow = reinterpret_cast<QRgba64*>(deep.scanLine(0));
    for (int x = 0; x < 256; ++x) {
        srow[x] = qRgba(x, 255 - x, (x * 3) % 256, 255);
        drow[x] = qRgba64(quint16(x * 257), quint16((255 - x) * 257),
                          quint16(((x * 3) % 256) * 257), 65535);
    }
    Params p;
    p.brightness = 20; p.contrast = 1.2; p.gamma = 1.1;
    p.temperature = 15; p.saturation = 1.3; p.shadows = 10;
    const QImage outS = color_adjust::apply(shallow, p);
    const QImage outD = color_adjust::apply(deep, p);
    const auto* os = reinterpret_cast<const QRgb*>(outS.constScanLine(0));
    const auto* od = reinterpret_cast<const QRgba64*>(outD.constScanLine(0));
    for (int x = 0; x < 256; ++x) {
        QVERIFY2(qAbs(qRed(os[x])   - qRound(od[x].red()   / 257.0)) <= 1,
                 qPrintable(QStringLiteral("x=%1 r8=%2 r16=%3")
                                .arg(x).arg(qRed(os[x])).arg(od[x].red())));
        QVERIFY(qAbs(qGreen(os[x]) - qRound(od[x].green() / 257.0)) <= 1);
        QVERIFY(qAbs(qBlue(os[x])  - qRound(od[x].blue()  / 257.0)) <= 1);
    }
}

void deepPathWithCurveAgreesWithinTwo() {
    // 验收 4(含曲线):8-bit 路径曲线是「表组合」——curve 输入先量化到
    // 256 级再查表;16-bit 是函数组合(输入 65535 级)。中间量化差 0.5/255
    // × 曲线斜率,降 8 后可差 2(16-bit 更准,量化差恰是本工程要消的)。
    // 容差 ±2,并断言系统性偏差不存在(均值差 <0.5)。
    QImage shallow(256, 1, QImage::Format_ARGB32);
    QImage deep(256, 1, QImage::Format_RGBA64);
    auto* srow = reinterpret_cast<QRgb*>(shallow.scanLine(0));
    auto* drow = reinterpret_cast<QRgba64*>(deep.scanLine(0));
    for (int x = 0; x < 256; ++x) {
        srow[x] = qRgba(x, x, x, 255);
        drow[x] = qRgba64(quint16(x * 257), quint16(x * 257), quint16(x * 257), 65535);
    }
    Params p;
    p.curveRgb = {QPointF(0, 0), QPointF(0.5, 0.6), QPointF(1, 1)};
    p.brightness = 10;
    const QImage outS = color_adjust::apply(shallow, p);
    const QImage outD = color_adjust::apply(deep, p);
    const auto* os = reinterpret_cast<const QRgb*>(outS.constScanLine(0));
    const auto* od = reinterpret_cast<const QRgba64*>(outD.constScanLine(0));
    double sumDiff = 0.0;
    for (int x = 0; x < 256; ++x) {
        const int diff = qRed(os[x]) - qRound(od[x].red() / 257.0);
        QVERIFY2(qAbs(diff) <= 2, qPrintable(QStringLiteral("x=%1 diff=%2")
                                                 .arg(x).arg(diff)));
        sumDiff += diff;
    }
    QVERIFY(qAbs(sumDiff / 256.0) < 0.5);   // 无系统性偏移,仅量化抖动
}

void extremeSCurveOnDeepGradientHasNoBanding() {
    // 消色带核心验收:4096 级 16-bit 渐变过极端 S 曲线,输出相邻跳变必须
    // 远小于 8-bit 台阶(257);且出现非 257 倍数值(证明真 16-bit 处理)。
    QImage deep(4096, 1, QImage::Format_RGBA64);
    auto* row = reinterpret_cast<QRgba64*>(deep.scanLine(0));
    for (int x = 0; x < 4096; ++x) {
        const quint16 v = quint16(x * 16);
        row[x] = qRgba64(v, v, v, 65535);
    }
    Params p;
    p.curveRgb = {QPointF(0, 0), QPointF(0.2, 0.05), QPointF(0.8, 0.95), QPointF(1, 1)};
    const QImage out = color_adjust::apply(deep, p);
    const auto* o = reinterpret_cast<const QRgba64*>(out.constScanLine(0));
    int maxStep = 0;
    bool sawNonMultiple = false;
    for (int x = 1; x < 4096; ++x) {
        maxStep = qMax(maxStep, qAbs(int(o[x].red()) - int(o[x - 1].red())));
        if (o[x].red() % 257 != 0) sawNonMultiple = true;
    }
    QVERIFY2(maxStep < 257, qPrintable(QString::number(maxStep)));  // 无 8-bit 台阶
    QVERIFY(sawNonMultiple);
}

void deepHslShiftMovesRedDomain() {
    QImage img(2, 2, QImage::Format_RGBA64);
    for (int y = 0; y < 2; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 2; ++x) row[x] = qRgba64(60000, 8000, 8000, 65535);
    }
    Params p;
    p.hsl[0].hue = 60;   // 红域向橙黄移
    const QImage out = color_adjust::apply(img, p);
    const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(0))[0];
    QVERIFY(o.green() > 20000);   // 色相偏移后绿分量显著上升
}

void deepSpatialEffectsRunOnRgba64() {
    // 空间域(清晰度/锐化/降噪)16-bit 版:跑通 + 方向正确。
    QImage img(32, 32, QImage::Format_RGBA64);
    for (int y = 0; y < 32; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 32; ++x) {
            const quint16 v = ((x / 4 + y / 4) % 2) ? 45000 : 20000;  // 粗棋盘
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    Params sharp; sharp.sharpen = 80;
    const QImage outSharp = color_adjust::apply(img, sharp);
    QCOMPARE(outSharp.format(), QImage::Format_RGBA64);
    Params dn; dn.denoise = 80;
    const QImage outDn = color_adjust::apply(img, dn);
    QCOMPARE(outDn.format(), QImage::Format_RGBA64);
    // 降噪拉平边缘:块交界两侧的差应小于原图
    const auto* dr = reinterpret_cast<const QRgba64*>(outDn.constScanLine(16));
    const auto* orig = reinterpret_cast<const QRgba64*>(img.constScanLine(16));
    const int stepOrig = qAbs(int(orig[4].red()) - int(orig[3].red()));
    const int stepDn = qAbs(int(dr[4].red()) - int(dr[3].red()));
    QVERIFY(stepDn < stepOrig);
    Params cl; cl.clarity = 60;
    QCOMPARE(color_adjust::apply(img, cl).format(), QImage::Format_RGBA64);
}

void steeperCurveStaysWithinTwoAndUnbiased() {
    // 16e 复核补充(Codex 高风险):更陡但非极端的常用 S 曲线(局部斜率
    // 约 2.7)仍须 ±2 且均值无偏——覆盖「代表性曲线」上限档。
    QImage shallow(256, 1, QImage::Format_ARGB32);
    QImage deep(256, 1, QImage::Format_RGBA64);
    auto* srow = reinterpret_cast<QRgb*>(shallow.scanLine(0));
    auto* drow = reinterpret_cast<QRgba64*>(deep.scanLine(0));
    for (int x = 0; x < 256; ++x) {
        srow[x] = qRgba(x, x, x, 255);
        drow[x] = qRgba64(quint16(x * 257), quint16(x * 257), quint16(x * 257), 65535);
    }
    Params p;
    p.curveRgb = {QPointF(0, 0), QPointF(0.3, 0.1), QPointF(0.7, 0.9), QPointF(1, 1)};
    const QImage outS = color_adjust::apply(shallow, p);
    const QImage outD = color_adjust::apply(deep, p);
    const auto* os = reinterpret_cast<const QRgb*>(outS.constScanLine(0));
    const auto* od = reinterpret_cast<const QRgba64*>(outD.constScanLine(0));
    double sumDiff = 0.0;
    for (int x = 0; x < 256; ++x) {
        const int diff = qRed(os[x]) - qRound(od[x].red() / 257.0);
        QVERIFY2(qAbs(diff) <= 2, qPrintable(QStringLiteral("x=%1 diff=%2")
                                                 .arg(x).arg(diff)));
        sumDiff += diff;
    }
    QVERIFY(qAbs(sumDiff / 256.0) < 0.5);
}

void deepVibranceBoostsLowSaturationMore() {
    // 16e 复核补充:vibrance 深分支——低饱和像素增幅大于高饱和像素。
    QImage img(2, 1, QImage::Format_RGBA64);
    auto* row = reinterpret_cast<QRgba64*>(img.scanLine(0));
    row[0] = qRgba64(36000, 32000, 30000, 65535);   // 低饱和
    row[1] = qRgba64(60000, 20000, 10000, 65535);   // 高饱和
    Params p; p.vibrance = 60;
    const QImage out = color_adjust::apply(img, p);
    const auto* o = reinterpret_cast<const QRgba64*>(out.constScanLine(0));
    const auto spread = [](QRgba64 v) {
        return int(qMax(v.red(), qMax(v.green(), v.blue())))
             - int(qMin(v.red(), qMin(v.green(), v.blue())));
    };
    const auto spreadIn = [&row, &spread](int i) { return spread(row[i]); };
    const double gainLow  = double(spread(o[0])) / qMax(1, spreadIn(0));
    const double gainHigh = double(spread(o[1])) / qMax(1, spreadIn(1));
    QVERIFY(gainLow > gainHigh);   // 低饱和受加权更强
}

void deepNegativeClaritySoftens() {
    // 16e 复核补充:clarity 负值柔化——边缘对比降低。
    QImage img(48, 48, QImage::Format_RGBA64);
    for (int y = 0; y < 48; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 48; ++x) {
            const quint16 v = (x < 24) ? 15000 : 50000;   // 竖直硬边
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    Params p; p.clarity = -70;
    const QImage out = color_adjust::apply(img, p);
    const auto* o = reinterpret_cast<const QRgba64*>(out.constScanLine(24));
    const auto* i0 = reinterpret_cast<const QRgba64*>(img.constScanLine(24));
    const int edgeOrig = qAbs(int(i0[24].red()) - int(i0[23].red()));
    const int edgeOut  = qAbs(int(o[24].red()) - int(o[23].red()));
    QVERIFY(edgeOut < edgeOrig);
}

void deepSpatialEffectsPreserveAlpha() {
    // 16e 复核补充:空间域三效均从原像素回写 alpha(模糊临时图 RGB-only)。
    QImage img(24, 24, QImage::Format_RGBA64);
    for (int y = 0; y < 24; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 24; ++x)
            row[x] = qRgba64(quint16(x * 2500), 30000, 20000, 51400);
    }
    for (auto setter : {+[](Params& p) { p.clarity = 50; },
                        +[](Params& p) { p.sharpen = 60; },
                        +[](Params& p) { p.denoise = 60; }}) {
        Params p; setter(p);
        const QImage out = color_adjust::apply(img, p);
        QCOMPARE(reinterpret_cast<const QRgba64*>(out.constScanLine(12))[12].alpha(),
                 quint16(51400));
    }
}

void rgbx64SourceIsPromotedAndProcessed() {
    // 16e 复核补充:RGBX64(无 alpha 的 16-bit PNG 常见格式)直入,
    // 且参数确实生效(非恒等)。
    QImage img(4, 4, QImage::Format_RGBX64);
    img.fill(QColor(100, 60, 30));
    const quint16 inRed = reinterpret_cast<const QRgba64*>(img.constScanLine(0))[0].red();
    Params p; p.brightness = 20;
    const QImage out = color_adjust::apply(img, p);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(0))[0];
    QCOMPARE(o.alpha(), quint16(65535));
    QVERIFY(o.red() > inRed);   // 亮度 +20 确实作用于像素
}

void deepGray16SourceIsPromotedToWorkingFormat() {
    QImage gray(4, 4, QImage::Format_Grayscale16);
    gray.fill(Qt::black);
    for (int y = 0; y < 4; ++y)
        reinterpret_cast<quint16*>(gray.scanLine(y))[1] = 33333;
    Params p; p.brightness = 10;
    const QImage out = color_adjust::apply(gray, p);
    QCOMPARE(out.format(), QImage::Format_RGBA64);   // 工作格式统一
    QVERIFY(reinterpret_cast<const QRgba64*>(out.constScanLine(0))[1].red() > 33333);
}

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

void hslWeightLutMatchesExp() {
    // 片P5:HSL 域权重查表的精度契约——0..180° 以 0.05° 细扫,查表值与
    // std::exp 直算差 ≤2e-3。上界推导:0.1° 表半步 0.05°,|dw/dd|=d/900·w
    // 峰值在 d=30(≈0.0202/°),0.05°×0.0202≈1.0e-3,断言留 2× 余量;
    // 粗表(如 5° 步长,半步误差 ~0.05)必红——该断言是查表化唯一的语义
    // 变更面,像素级行为由既有 HSL 方向性用例 + 8/16 一致性用例共同锁定。
    double worst = 0.0, worstD = 0.0;
    for (int i = 0; i <= 3600; ++i) {   // 整数步进:0.05 的 double 累加扫不到精确 180.0(Codex 复核)
        const double d = double(i) * 0.05;
        const double exact = std::exp(-(d * d) / (2.0 * 30.0 * 30.0));
        const double lut = color_adjust::detail::hslDomainWeight(d);
        if (std::fabs(lut - exact) > worst) {
            worst = std::fabs(lut - exact);
            worstD = d;
        }
    }
    QVERIFY2(worst < 2e-3, qPrintable(QStringLiteral("查表最大偏差 %1(位于 %2°)")
                                          .arg(worst).arg(worstD)));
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

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(ColorAdjustEngine, ColorAdjustEngineTest)
#include "ColorAdjustEngineTest.moc"
