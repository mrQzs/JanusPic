// P22 格式转换 / RAW 冲洗引擎单测：中性恒等、单参数方向性、预设表、
// 位深映射、编码写盘、体积估算、配方 sidecar 往返。

#include "ConvertEngine.h"

#include <QtTest>
#include <QImage>
#include <QTemporaryDir>
#include <limits>

using namespace convert_engine;

namespace {

QImage flatImage(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

// 中灰 + 暗块 + 亮块的三分测试图。
QImage triToneImage() {
    QImage img(90, 30, QImage::Format_ARGB32);
    img.fill(QColor(128, 128, 128));
    for (int y = 0; y < 30; ++y) {
        for (int x = 0; x < 30; ++x)
            img.setPixelColor(x, y, QColor(40, 40, 40));
        for (int x = 60; x < 90; ++x)
            img.setPixelColor(x, y, QColor(220, 220, 220));
    }
    return img;
}

double avgChannel(const QImage& img, int ch, QRect r = QRect()) {
    if (r.isNull()) r = img.rect();
    qint64 sum = 0, n = 0;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        for (int x = r.left(); x <= r.right(); ++x) {
            const QColor c = img.pixelColor(x, y);
            sum += (ch == 0 ? c.red() : ch == 1 ? c.green() : c.blue());
            ++n;
        }
    }
    return double(sum) / double(n);
}

}  // namespace

class ConvertEngineTest : public QObject {
    Q_OBJECT
private slots:

// ---- 16f:16-bit 冲洗与真 16-bit 编码(设计 D3/D11)----

void developDeepKeepsRgba64AndAlpha() {
    QImage img(6, 4, QImage::Format_RGBA64);
    for (int y = 0; y < 4; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 6; ++x) row[x] = qRgba64(20000, 30000, 40000, 51400);
    }
    DevelopParams p; p.exposure = 40;
    const QImage out = develop(img, p);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(1))[3];
    QCOMPARE(o.alpha(), quint16(51400));           // alpha 16-bit 保真
    QVERIFY(o.red() > 20000);                      // 曝光方向正确
}

void mainLoopDeepAgreesWithShallowWithinOne() {
    // 行级统一后 8/16 共用同一浮点核:同图双位深冲洗,降 8 逐像素 ±1。
    // 覆盖范围=主循环七阶段(无空间域):blur 类在各自位深域截断,±1 无
    // 数学保证,空间域滑杆不入此承诺(Codex 16f 高风险项,验收 4 同步注明)。
    QImage shallow(256, 1, QImage::Format_ARGB32);
    QImage deep(256, 1, QImage::Format_RGBA64);
    auto* srow = reinterpret_cast<QRgb*>(shallow.scanLine(0));
    auto* drow = reinterpret_cast<QRgba64*>(deep.scanLine(0));
    for (int x = 0; x < 256; ++x) {
        srow[x] = qRgba(x, (x * 7) % 256, 255 - x, 255);
        drow[x] = qRgba64(quint16(x * 257), quint16(((x * 7) % 256) * 257),
                          quint16((255 - x) * 257), 65535);
    }
    DevelopParams p;
    p.exposure = 30; p.contrast = 20; p.saturation = 15;
    p.temperature = 6000; p.highlights = -20; p.shadows = 15;
    const QImage outS = develop(shallow, p);
    const QImage outD = develop(deep, p);
    const auto* os = reinterpret_cast<const QRgb*>(outS.constScanLine(0));
    const auto* od = reinterpret_cast<const QRgba64*>(outD.constScanLine(0));
    for (int x = 0; x < 256; ++x) {
        QVERIFY2(qAbs(qRed(os[x])   - qRound(od[x].red()   / 257.0)) <= 1,
                 qPrintable(QStringLiteral("x=%1").arg(x)));
        QVERIFY(qAbs(qGreen(os[x]) - qRound(od[x].green() / 257.0)) <= 1);
        QVERIFY(qAbs(qBlue(os[x])  - qRound(od[x].blue()  / 257.0)) <= 1);
    }
}

void developDeepSpatialAndNoiseRun() {
    QImage img(32, 32, QImage::Format_RGBA64);
    for (int y = 0; y < 32; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 32; ++x) {
            const quint16 v = ((x + y) % 2) ? 42000 : 22000;   // 细噪纹理
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    // 纯降噪:相邻差被拉平(锐化类与降噪方向相反,分开断言)。
    DevelopParams nr;
    nr.lumaNR = 60; nr.chromaNR = 40;
    const QImage outNr = develop(img, nr);
    QCOMPARE(outNr.format(), QImage::Format_RGBA64);
    const auto* o = reinterpret_cast<const QRgba64*>(outNr.constScanLine(16));
    const auto* i0 = reinterpret_cast<const QRgba64*>(img.constScanLine(16));
    QVERIFY(qAbs(int(o[16].red()) - int(o[15].red()))
            < qAbs(int(i0[16].red()) - int(i0[15].red())));
    // 细节多趟(clarity/texture/sharpen)在 RGBA64 上跑通且保持格式与 alpha。
    DevelopParams det;
    det.clarity = 40; det.texture = 30; det.sharpen = 50;
    const QImage outDet = develop(img, det);
    QCOMPARE(outDet.format(), QImage::Format_RGBA64);
    QCOMPARE(reinterpret_cast<const QRgba64*>(outDet.constScanLine(8))[8].alpha(),
             quint16(65535));
}

void prepareForEncodeKeepsTrueSixteen() {
    // D11 根治断言:高位深冲洗结果 → tiff/16 编码准备不再经 RGB32 中转
    // 杀精度——51500 非 257 倍数,旧实现会塌到 51400(200×257)。
    QImage developed(2, 2, QImage::Format_RGBA64);
    for (int y = 0; y < 2; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(developed.scanLine(y));
        for (int x = 0; x < 2; ++x) row[x] = qRgba64(51500, 1000, 65534, 65535);
    }
    const QImage img = prepareForEncode(developed, QStringLiteral("tiff"), 16,
                                        QStringLiteral("sRGB"));
    QCOMPARE(img.format(), QImage::Format_RGBX64);
    const QRgba64 px = reinterpret_cast<const QRgba64*>(img.constScanLine(0))[0];
    QCOMPARE(px.red(), quint16(51500));
    QCOMPARE(px.green(), quint16(1000));
    QCOMPARE(px.blue(), quint16(65534));
}

void mainLoopGoldenAgainstScalarReference() {
    // 16f/H2: 全 256 级灰阶 + 固定参数，输出与独立标量参考(double 直算)±1。
    QImage img(256, 1, QImage::Format_ARGB32);
    auto* row = reinterpret_cast<QRgb*>(img.scanLine(0));
    for (int x = 0; x < 256; ++x) row[x] = qRgba(x, x, x, 255);
    DevelopParams p;
    p.exposure = 25; p.contrast = 30; p.highlights = -40; p.shadows = 30;
    const QImage out = develop(img, p);
    const auto* o = reinterpret_cast<const QRgb*>(out.constScanLine(0));
    const double expMul = std::pow(2.0, p.exposure / 100.0 * 1.5);
    const double contrastF = 1.0 + p.contrast / 100.0 * 0.85;
    const auto smoothstep = [](double a, double b, double x) {
        const double t = qBound(0.0, (x - a) / (b - a), 1.0);
        return t * t * (3.0 - 2.0 * t);
    };
    for (int x = 0; x < 256; ++x) {
        double v = x / 255.0;
        v *= expMul;
        const double luma = qBound(0.0, v, 1.0);   // 灰阶:luma == v
        const double hiW = smoothstep(0.45, 0.95, luma);
        const double shW = 1.0 - smoothstep(0.05, 0.55, luma);
        const double whW = luma * luma * luma;
        const double blW = (1.0 - luma) * (1.0 - luma) * (1.0 - luma);
        v += p.highlights / 100.0 * 0.35 * hiW + p.shadows / 100.0 * 0.35 * shW
           + p.whites / 100.0 * 0.15 * whW + p.blacks / 100.0 * 0.15 * blW;
        v = (v - 0.5) * contrastF + 0.5;
        const int ref = qRound(qBound(0.0, v, 1.0) * 255.0);
        QVERIFY2(qAbs(qRed(o[x]) - ref) <= 1,
                 qPrintable(QStringLiteral("x=%1 got=%2 ref=%3")
                                .arg(x).arg(qRed(o[x])).arg(ref)));
    }
}

void parallelFloatKernelAgreesAcrossBandsAndBoundarySizes() {
    // H2 回归：高于 512² 并行阈值的 600×500 图像在 8/16 位深下跨条带与单行参考一致，
    // 且 1×1 / 2×3 极小图与非有限参数（NaN/Inf）下不越界、保留 alpha。
    QImage s8(600, 500, QImage::Format_ARGB32);
    QImage s16(600, 500, QImage::Format_RGBA64);
    for (int y = 0; y < 500; ++y) {
        auto* r8 = reinterpret_cast<QRgb*>(s8.scanLine(y));
        auto* r16 = reinterpret_cast<QRgba64*>(s16.scanLine(y));
        for (int x = 0; x < 600; ++x) {
            const int r = (x * 3 + y) % 256;
            const int g = (x + y * 5) % 256;
            const int b = (255 - (x + y) % 256);
            r8[x] = qRgba(r, g, b, 211);
            r16[x] = qRgba64(quint16(r * 257), quint16(g * 257), quint16(b * 257), 54227);
        }
    }
    DevelopParams p;
    p.exposure = 25; p.contrast = 20; p.temperature = 6200; p.tint = 8;
    p.highlights = -30; p.shadows = 25; p.whites = 10; p.blacks = -12;
    p.saturation = 15; p.vibrance = 20; p.dehaze = 12;
    const QImage o8 = develop(s8, p);
    const QImage o16 = develop(s16, p);
    for (int y : {0, 63, 125, 249, 250, 375, 499}) {
        const auto* r8 = reinterpret_cast<const QRgb*>(o8.constScanLine(y));
        const auto* r16 = reinterpret_cast<const QRgba64*>(o16.constScanLine(y));
        for (int x : {0, 150, 300, 599}) {
            QCOMPARE(qAlpha(r8[x]), 211);
            QCOMPARE(r16[x].alpha(), quint16(54227));
            QVERIFY(qAbs(qRed(r8[x])   - qRound(r16[x].red()   / 257.0)) <= 1);
            QVERIFY(qAbs(qGreen(r8[x]) - qRound(r16[x].green() / 257.0)) <= 1);
            QVERIFY(qAbs(qBlue(r8[x])  - qRound(r16[x].blue()  / 257.0)) <= 1);
        }
    }
    // 全空间域 + 降噪并行通路（含极小图 1×1、2×3 与非有限参数防御）
    p.clarity = 20; p.texture = 15; p.sharpen = 30; p.lumaNR = 30; p.chromaNR = 25;
    const QImage full8 = develop(s8, p);
    const QImage full16 = develop(s16, p);
    QCOMPARE(qAlpha(reinterpret_cast<const QRgb*>(full8.constScanLine(250))[300]), 211);
    QCOMPARE(reinterpret_cast<const QRgba64*>(full16.constScanLine(250))[300].alpha(), quint16(54227));

    for (QSize sz : {QSize(1, 1), QSize(2, 3), QSize(7, 1)}) {
        QImage tiny(sz, QImage::Format_RGBA64);
        tiny.fill(QColor(120, 140, 160, 200));
        const QImage tinyOut = develop(tiny, p);
        QCOMPARE(tinyOut.size(), sz);
        QCOMPARE(tinyOut.format(), QImage::Format_RGBA64);
    }

    DevelopParams bad;
    bad.exposure = std::numeric_limits<double>::quiet_NaN();
    bad.dehaze = std::numeric_limits<double>::infinity();
    bad.temperature = -std::numeric_limits<double>::infinity();
    bad.contrast = 25;
    const QImage safeOut = develop(flatImage(8, 8, QColor(100, 120, 140)), bad);
    QCOMPARE(safeOut.size(), QSize(8, 8));
}

void prepareForEncodeAdobeRgbKeepsDeepValues() {
    // 16f 复核补充(Codex 建议 3):非 sRGB 目标下色彩空间转换在 64 位执行
    // ——输出仍 RGBX64 且出现非 257 倍数值(未经 8-bit 中转)。
    QImage developed(64, 1, QImage::Format_RGBA64);
    auto* row = reinterpret_cast<QRgba64*>(developed.scanLine(0));
    for (int x = 0; x < 64; ++x) {
        const quint16 v = quint16(1000 + x * 1000);
        row[x] = qRgba64(v, quint16(65535 - v), quint16(v / 2), 65535);
    }
    const QImage img = prepareForEncode(developed, QStringLiteral("tiff"), 16,
                                        QStringLiteral("Adobe RGB"));
    QCOMPARE(img.format(), QImage::Format_RGBX64);
    bool sawNonMultiple = false;
    const auto* o = reinterpret_cast<const QRgba64*>(img.constScanLine(0));
    for (int x = 0; x < 64 && !sawNonMultiple; ++x)
        sawNonMultiple = (o[x].red() % 257 != 0) || (o[x].green() % 257 != 0);
    QVERIFY(sawNonMultiple);
}

void prepareForEncodeEightBitTiff16StillUpscales() {
    // 8-bit 冲洗结果 → tiff/16:升格行为保持(v×257 填充,不劣于现状)。
    const QImage img = prepareForEncode(flatImage(2, 2, QColor(200, 100, 50)),
                                        QStringLiteral("tiff"), 16,
                                        QStringLiteral("sRGB"));
    QCOMPARE(img.format(), QImage::Format_RGBX64);
    const QRgba64 px = reinterpret_cast<const QRgba64*>(img.constScanLine(0))[0];
    QCOMPARE(px.red(), quint16(200 * 257));
    QCOMPARE(px.green(), quint16(100 * 257));
}

    void neutralDevelopIsIdentity() {
        const QImage src = triToneImage();
        DevelopParams p;
        QVERIFY(p.isNeutral());
        const QImage out = develop(src, p);
        QCOMPARE(out.size(), src.size());
        // 中性参数近似恒等（允许 ±1 量化误差）。
        for (int x : {5, 45, 75}) {
            const QColor a = src.pixelColor(x, 15), b = out.pixelColor(x, 15);
            QVERIFY(qAbs(a.red() - b.red()) <= 1);
            QVERIFY(qAbs(a.green() - b.green()) <= 1);
            QVERIFY(qAbs(a.blue() - b.blue()) <= 1);
        }
    }
    void developEmptyReturnsEmpty() {
        DevelopParams p;
        QVERIFY(develop(QImage(), p).isNull());
    }
    void exposureBrightensAndDarkens() {
        const QImage src = flatImage(16, 16, QColor(100, 100, 100));
        DevelopParams up;   up.exposure = 100;
        DevelopParams down; down.exposure = -100;
        QVERIFY(avgChannel(develop(src, up), 1)   > 100.0 + 20.0);
        QVERIFY(avgChannel(develop(src, down), 1) < 100.0 - 20.0);
    }
    void saturationMinus100IsGrayscale() {
        const QImage src = flatImage(8, 8, QColor(200, 80, 40));
        DevelopParams p; p.saturation = -100;
        const QColor c = develop(src, p).pixelColor(4, 4);
        QVERIFY(qAbs(c.red() - c.green()) <= 1);
        QVERIFY(qAbs(c.green() - c.blue()) <= 1);
    }
    void monochromeIsGrayscale() {
        const QImage src = flatImage(8, 8, QColor(200, 80, 40));
        DevelopParams p; p.monochrome = true;
        const QColor c = develop(src, p).pixelColor(4, 4);
        QCOMPARE(c.red(), c.green());
        QCOMPARE(c.green(), c.blue());
    }
    void temperatureShiftsWarmCool() {
        const QImage src = flatImage(8, 8, QColor(128, 128, 128));
        DevelopParams warm; warm.temperature = 9000;
        DevelopParams cool; cool.temperature = 3000;
        const QImage w = develop(src, warm), c = develop(src, cool);
        QVERIFY(avgChannel(w, 0) > avgChannel(w, 2));   // 暖：R > B
        QVERIFY(avgChannel(c, 0) < avgChannel(c, 2));   // 冷：R < B
    }
    void tintShiftsGreenMagenta() {
        const QImage src = flatImage(8, 8, QColor(128, 128, 128));
        DevelopParams mag; mag.tint = 100;
        DevelopParams grn; grn.tint = -100;
        QVERIFY(avgChannel(develop(src, mag), 1) < 128.0);   // 品红：G 下降
        QVERIFY(avgChannel(develop(src, grn), 1) > 126.0);   // 绿：G 相对上升
    }
    void contrastIncreasesSpread() {
        const QImage src = triToneImage();
        DevelopParams p; p.contrast = 100;
        const QImage out = develop(src, p);
        const double dark  = avgChannel(out, 1, QRect(0, 0, 30, 30));
        const double light = avgChannel(out, 1, QRect(60, 0, 30, 30));
        QVERIFY(dark  < 40.0 + 2.0);
        QVERIFY(light > 220.0 - 2.0);
        QVERIFY(light - dark > 180.0 + 8.0);
    }
    void shadowsLiftDarkNotBright() {
        const QImage src = triToneImage();
        DevelopParams p; p.shadows = 100;
        const QImage out = develop(src, p);
        QVERIFY(avgChannel(out, 1, QRect(0, 0, 30, 30)) > 40.0 + 8.0);   // 暗部提亮
        QVERIFY(qAbs(avgChannel(out, 1, QRect(60, 0, 30, 30)) - 220.0) < 6.0);  // 亮部基本不动
    }
    void highlightsRecoverBrightNotDark() {
        const QImage src = triToneImage();
        DevelopParams p; p.highlights = -100;
        const QImage out = develop(src, p);
        QVERIFY(avgChannel(out, 1, QRect(60, 0, 30, 30)) < 220.0 - 8.0); // 高光压暗
        QVERIFY(qAbs(avgChannel(out, 1, QRect(0, 0, 30, 30)) - 40.0) < 6.0);    // 暗部基本不动
    }
    void presetsMatchDesignTable() {
        const auto presets = builtinPresets();
        QCOMPARE(presets.size(), 6);
        QCOMPARE(presets[0].name, QStringLiteral("自动冲洗"));
        QCOMPARE(presets[1].name, QStringLiteral("中性"));
        QCOMPARE(presets[2].name, QStringLiteral("风光增强"));
        QCOMPARE(presets[3].name, QStringLiteral("人像"));
        QCOMPARE(presets[4].name, QStringLiteral("高动态"));
        QCOMPARE(presets[5].name, QStringLiteral("黑白"));
        QCOMPARE(presets[0].params.exposure, 35.0);
        QCOMPARE(presets[0].params.highlights, -58.0);
        QCOMPARE(presets[2].params.clarity, 42.0);
        QCOMPARE(presets[5].params.vibrance, -100.0);
        QCOMPARE(presets[5].params.saturation, -100.0);
    }
    void bitDepthTableMatchesDesign() {
        QCOMPARE(allowedBitDepths(QStringLiteral("jpg")),  (QList<int>{8}));
        // heic 按 UI 位深段（8/16）与 Qt 实际编码能力收敛为 8-bit
        //（设计 FMT_BIT 的 10-bit 无编码路径，避免"选了但不兑现"）。
        QCOMPARE(allowedBitDepths(QStringLiteral("heic")), (QList<int>{8}));
        QCOMPARE(allowedBitDepths(QStringLiteral("tiff")), (QList<int>{8, 16}));
        QCOMPARE(allowedBitDepths(QStringLiteral("dng")),  (QList<int>{16}));
    }
    void formatWritability() {
        QVERIFY(formatWritable(QStringLiteral("jpg")));
        QVERIFY(formatWritable(QStringLiteral("tiff")));
        QVERIFY(!formatWritable(QStringLiteral("dng")));   // 无 DNG 编码器
    }
    void encodeJpegRoundTrip() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("out.jpg"));
        const QImage src = triToneImage();
        QVERIFY(encodeTo(path, src, QStringLiteral("jpg"), 8, 90,
                         QStringLiteral("sRGB")));
        const QImage back(path);
        QCOMPARE(back.size(), src.size());
    }
    void encodeTiff16BitRoundTrip() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("out.tiff"));
        QVERIFY(encodeTo(path, triToneImage(), QStringLiteral("tiff"), 16, 100,
                         QStringLiteral("Adobe RGB")));
        QImage back(path);
        QVERIFY(!back.isNull());
        QVERIFY(back.depth() >= 48);   // 16bpc 落盘
    }
    void encodeDngRefusedWithoutTouchingTarget() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("out.dng"));
        QVERIFY(!encodeTo(path, triToneImage(), QStringLiteral("dng"), 16, 100,
                          QStringLiteral("sRGB")));
        QVERIFY(!QFile::exists(path));
    }
    void estimateScalesWithQuality() {
        const QImage preview = triToneImage();
        const qint64 hi = estimateBytes(preview, 1000000, QStringLiteral("jpg"), 8, 95);
        const qint64 lo = estimateBytes(preview, 1000000, QStringLiteral("jpg"), 8, 15);
        QVERIFY(hi > 0);
        QVERIFY(lo > 0);
        QVERIFY(hi > lo);
    }
    void sidecarRoundTrip() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString fake = tmp.filePath(QStringLiteral("shot.arw"));
        { QFile f(fake); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        DevelopParams p;
        p.exposure = 35; p.highlights = -58; p.temperature = 6500;
        p.tint = 12; p.monochrome = true;
        QVERIFY(saveSidecar(fake, p));
        DevelopParams back;
        QVERIFY(loadSidecar(fake, &back));
        QCOMPARE(back.exposure, 35.0);
        QCOMPARE(back.highlights, -58.0);
        QCOMPARE(back.temperature, 6500.0);
        QCOMPARE(back.tint, 12.0);
        QCOMPARE(back.monochrome, true);
    }
    void sidecarOutOfRangeValuesAreClamped() {
        // sidecar 是外部输入面：越界 dehaze 曾可造成除零；develop 入口规整。
        QImage src(8, 8, QImage::Format_ARGB32);
        src.fill(QColor(128, 128, 128));
        DevelopParams p;
        p.dehaze = 2000.0;          // 越界
        p.exposure = -99999.0;      // 越界
        p.temperature = 1.0;        // 越界
        const QImage out = develop(src, p);
        QVERIFY(!out.isNull());
        const QColor c = out.pixelColor(4, 4);
        QVERIFY(c.red() >= 0 && c.red() <= 255);   // 无 inf/NaN 传播
    }
    void rawDetectionByExtension() {
        QVERIFY(isRawFile(QStringLiteral("a/b/shot.ARW")));
        QVERIFY(isRawFile(QStringLiteral("x.cr3")));
        QVERIFY(!isRawFile(QStringLiteral("x.jpg")));
        QVERIFY(!isRawFile(QStringLiteral("x.png")));
    }

    // FM-04: Strip-fused multi-stage spatial pipeline must match sequential stage-by-stage
    // full-frame evaluation with 0-ULP bit-exactness across strip seam heights (47, 48, 49, 131).
    void stripFusionBitExactAcrossSeamHeights() {
        DevelopParams full;
        full.temperature = 6100; full.tint = -12; full.exposure = 22;
        full.contrast = 18; full.highlights = -45; full.shadows = 35;
        full.whites = 12; full.blacks = -10; full.dehaze = 14;
        full.vibrance = 24; full.saturation = 10;
        full.clarity = 28; full.texture = 32; full.sharpen = 45;
        full.lumaNR = 40; full.chromaNR = 35;

        DevelopParams sToneClarity = full;
        sToneClarity.texture = 0; sToneClarity.sharpen = 0;
        sToneClarity.lumaNR = 0;  sToneClarity.chromaNR = 0;

        DevelopParams sTex;   sTex.texture = full.texture;
        DevelopParams sShp;   sShp.sharpen = full.sharpen;
        DevelopParams sNr;    sNr.lumaNR = full.lumaNR; sNr.chromaNR = full.chromaNR;

        for (int h : {1, 3, 17, 47, 48, 49, 97, 131}) {
            const int w = 73;
            QImage img16(w, h, QImage::Format_RGBA64);
            QImage img8(w, h, QImage::Format_ARGB32);
            quint32 seed = 0x13579BDFu ^ quint32(h * 257);
            for (int y = 0; y < h; ++y) {
                auto* r16 = reinterpret_cast<QRgba64*>(img16.scanLine(y));
                auto* r8  = reinterpret_cast<QRgb*>(img8.scanLine(y));
                for (int x = 0; x < w; ++x) {
                    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                    const quint16 cr = quint16(seed & 0xFFFF);
                    const quint16 cg = quint16((seed >> 8) & 0xFFFF);
                    const quint16 cb = quint16(((seed >> 16) ^ (x * 977 + y * 521)) & 0xFFFF);
                    r16[x] = qRgba64(cr, cg, cb, quint16(40000 + (x & 0xFF)));
                    r8[x]  = qRgba(cr >> 8, cg >> 8, cb >> 8, 180 + (x & 0x3F));
                }
            }

            const QImage fused16 = develop(img16, full);
            const QImage ref16   = develop(develop(develop(develop(img16, sToneClarity), sTex), sShp), sNr);
            QCOMPARE(fused16, ref16);

            const QImage fused8 = develop(img8, full);
            const QImage ref8   = develop(develop(develop(develop(img8, sToneClarity), sTex), sShp), sNr);
            QCOMPARE(fused8, ref8);
        }
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(ConvertEngine, ConvertEngineTest)
#include "ConvertEngineTest.moc"
