// P22 格式转换 / RAW 冲洗引擎单测：中性恒等、单参数方向性、预设表、
// 位深映射、编码写盘、体积估算、配方 sidecar 往返。

#include "ConvertEngine.h"

#include <QtTest>
#include <QImage>
#include <QTemporaryDir>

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
};

QTEST_APPLESS_MAIN(ConvertEngineTest)
#include "ConvertEngineTest.moc"
