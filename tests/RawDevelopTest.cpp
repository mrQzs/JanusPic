// B7-T5 RAW 显影的核心:参数往返、图像层(曝光 / 白平衡 / 高光 / 降噪 / 锐化)的像素效果,
// 以及用合成的线性 DNG 走一遍真实的 LibRaw 解码(本机有 LibRaw 时)。
#include "TestDng.h"

#include "janus/core/RawDevelop.h"

#include <QtTest>
#include <QRandomGenerator>
#include <QTemporaryDir>

using janus::core::RawDevelopParams;

namespace {
QImage flat(int w, int h, quint16 v) {
    QImage img(w, h, QImage::Format_RGBA64);
    img.fill(QColor::fromRgba64(v, v, v));
    return img;
}
double variance(const QImage& img) {
    double sum = 0, sq = 0;
    const int n = img.width() * img.height();
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const double v = img.pixelColor(x, y).greenF();
            sum += v;
            sq += v * v;
        }
    return sq / n - (sum / n) * (sum / n);
}
}  // namespace

class RawDevelopTest final : public QObject {
    Q_OBJECT
private slots:
    void paramsRoundTripAndDecodeLevel() {
        RawDevelopParams p;
        QVERIFY(p.isDefault());
        p.whiteBalance = RawDevelopParams::WhiteBalance::Custom;
        p.temperature = 4200;
        p.highlight = 45;
        p.exposure = 0.3;
        p.denoise = 20;
        p.sharpen = 30;
        QCOMPARE(RawDevelopParams::fromMap(p.toMap()), p);
        QCOMPARE(p.libRawHighlightMode(), 5);
        RawDevelopParams q = p;
        q.exposure = 1.0;
        q.temperature = 6500;   // 自定义色温在图像层算:不用重新解码
        QVERIFY(q.sameDecode(p));
        q.whiteBalance = RawDevelopParams::WhiteBalance::Auto;
        QVERIFY(!q.sameDecode(p));
        QCOMPARE(RawDevelopParams::fromMap({{QStringLiteral("exposure"), 9.0}}).exposure, 3.0);   // 钳到范围内
    }

    void imageLayerEffects() {
        const QImage mid = flat(16, 16, 0x6000);
        QCOMPARE(janus::core::developDecoded(mid, {}), mid);   // 默认参数:原样

        RawDevelopParams up;
        up.exposure = 1.0;   // +1 EV:线性光翻倍
        const QImage brighter = janus::core::developDecoded(mid, up);
        QCOMPARE(brighter.format(), QImage::Format_RGBA64);
        const auto linear = [](double s) { return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4); };
        const double before = linear(mid.pixelColor(0, 0).redF()), after = linear(brighter.pixelColor(0, 0).redF());
        QVERIFY(qAbs(after / before - 2.0) < 0.02);

        RawDevelopParams hot;
        hot.exposure = 2.0;
        const QImage clipped = janus::core::developDecoded(flat(4, 4, 0xC000), hot);
        hot.highlight = 100;   // 高光压缩:加了曝光也不顶到 1
        const QImage recovered = janus::core::developDecoded(flat(4, 4, 0xC000), hot);
        QCOMPARE(clipped.pixelColor(0, 0).rgba64().red(), quint16(65535));
        QVERIFY(recovered.pixelColor(0, 0).rgba64().red() < 65000);

        RawDevelopParams warm;
        warm.whiteBalance = RawDevelopParams::WhiteBalance::Custom;
        warm.temperature = 3500;   // 低色温照明 → 校正后偏蓝
        const QColor cooled = janus::core::developDecoded(mid, warm).pixelColor(0, 0);
        QVERIFY(cooled.blue() > cooled.red());
    }

    void denoiseAndSharpen() {
        QImage noisy(64, 64, QImage::Format_RGBA64);
        QRandomGenerator rng(7);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                const quint16 v = quint16(0x8000 + int(rng.bounded(4000)) - 2000);
                noisy.setPixelColor(x, y, QColor::fromRgba64(v, v, v));
            }
        RawDevelopParams nr;
        nr.denoise = 80;
        QVERIFY(variance(janus::core::developDecoded(noisy, nr)) < variance(noisy) * 0.6);

        QImage edge = flat(32, 8, 0x4000);
        for (int y = 0; y < 8; ++y)
            for (int x = 16; x < 32; ++x) edge.setPixelColor(x, y, QColor::fromRgba64(0xA000, 0xA000, 0xA000));
        RawDevelopParams sharp;
        sharp.sharpen = 100;
        const QImage crisp = janus::core::developDecoded(edge, sharp);
        QVERIFY(crisp.pixelColor(16, 4).green() > edge.pixelColor(16, 4).green());   // 亮边更亮
        QVERIFY(crisp.pixelColor(15, 4).green() < edge.pixelColor(15, 4).green());   // 暗边更暗
    }

    void decodesSyntheticDng() {
#ifndef JANUS_TEST_HAS_LIBRAW
        QSKIP("这次构建没有 LibRaw");
#else
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage source = flat(64, 48, 0x2000);
        for (int y = 0; y < 48; ++y)
            for (int x = 32; x < 64; ++x) source.setPixelColor(x, y, QColor::fromRgba64(0x9000, 0x9000, 0x9000));
        const QString path = tmp.filePath(QStringLiteral("synthetic.dng"));
        QVERIFY(janus::test::writeLinearDng(path, source));
        QVERIFY(janus::core::isRawPath(path));
        std::atomic_int progress{0};
        const QImage decoded = janus::core::decodeRaw(path, {}, false, nullptr, &progress);
        QVERIFY2(!decoded.isNull(), "LibRaw 没解开合成 DNG");
        QCOMPARE(decoded.size(), QSize(64, 48));
        QCOMPARE(decoded.format(), QImage::Format_RGBA64);
        QCOMPARE(progress.load(), 1000);
        QVERIFY(decoded.pixelColor(48, 24).green() > decoded.pixelColor(16, 24).green());   // 亮的那半还是亮
        std::atomic_bool cancel{true};
        QVERIFY(janus::core::decodeRaw(path, {}, false, &cancel).isNull());   // 取消:不出图
#endif
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(RawDevelop, RawDevelopTest)
#include "RawDevelopTest.moc"
