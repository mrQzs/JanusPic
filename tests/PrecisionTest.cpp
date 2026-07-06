#include "janus/core/Precision.h"

#include <QImage>
#include <QtTest/QtTest>

using namespace janus::core;

// 16a 内核精度工具:位深判定、工作格式选择、行级归一化读写。
// 契约:行读写仅支持两种工作格式(ARGB32/RGBA64),浮点核算 [0,1],
// 写入端钳制;16-bit 值经 float 往返必须位级无损(f32 尾数 24 位 > 16 位)。
class PrecisionTest : public QObject {
    Q_OBJECT

    static QImage solid(QImage::Format fmt, int w = 4, int h = 3) {
        QImage img(w, h, fmt);
        img.fill(Qt::black);
        return img;
    }

private slots:
    void deepColorDetectsHighBitDepthFormats() {
        QVERIFY(isDeepColor(solid(QImage::Format_RGBA64)));
        QVERIFY(isDeepColor(solid(QImage::Format_RGBX64)));
        QVERIFY(isDeepColor(solid(QImage::Format_RGBA64_Premultiplied)));
        QVERIFY(isDeepColor(solid(QImage::Format_Grayscale16)));
        QVERIFY(isDeepColor(solid(QImage::Format_RGBA32FPx4)));  // 浮点图留缝:同属高位深
        QVERIFY(isDeepColor(solid(QImage::Format_RGBA16FPx4)));
    }

    void deepColorRejectsEightBitFormats() {
        QVERIFY(!isDeepColor(solid(QImage::Format_ARGB32)));
        QVERIFY(!isDeepColor(solid(QImage::Format_RGB32)));
        QVERIFY(!isDeepColor(solid(QImage::Format_RGB888)));
        QVERIFY(!isDeepColor(solid(QImage::Format_Grayscale8)));
        QVERIFY(!isDeepColor(QImage()));
    }

    void workingFormatKeepsShallowAtArgb32() {
        QCOMPARE(workingFormatFor(solid(QImage::Format_RGB888)), QImage::Format_ARGB32);
        QCOMPARE(workingFormatFor(solid(QImage::Format_ARGB32)), QImage::Format_ARGB32);
        QCOMPARE(workingFormatFor(QImage()), QImage::Format_ARGB32);
    }

    void workingFormatPromotesDeepToRgba64() {
        QCOMPARE(workingFormatFor(solid(QImage::Format_RGBX64)), QImage::Format_RGBA64);
        QCOMPARE(workingFormatFor(solid(QImage::Format_Grayscale16)), QImage::Format_RGBA64);
    }

    void toWorkingFormatSharesDataWhenAlreadyWorking() {
        const QImage argb = solid(QImage::Format_ARGB32);
        const QImage rgba64 = solid(QImage::Format_RGBA64);
        QCOMPARE(toWorkingFormat(argb).constBits(), argb.constBits());     // 隐式共享,零拷贝
        QCOMPARE(toWorkingFormat(rgba64).constBits(), rgba64.constBits());
        QVERIFY(toWorkingFormat(QImage()).isNull());
    }

    void toWorkingFormatConvertsGrayscale16Losslessly() {
        QImage gray(2, 1, QImage::Format_Grayscale16);
        reinterpret_cast<quint16*>(gray.scanLine(0))[0] = 0x8000;
        reinterpret_cast<quint16*>(gray.scanLine(0))[1] = 0x0101;
        const QImage out = toWorkingFormat(gray);
        QCOMPARE(out.format(), QImage::Format_RGBA64);
        const QRgba64* row = reinterpret_cast<const QRgba64*>(out.constScanLine(0));
        QCOMPARE(row[0].red(), quint16(0x8000));
        QCOMPARE(row[0].green(), quint16(0x8000));
        QCOMPARE(row[0].blue(), quint16(0x8000));
        QCOMPARE(row[0].alpha(), quint16(0xFFFF));
        QCOMPARE(row[1].red(), quint16(0x0101));
    }

    void readNormalizedRowFromArgb32() {
        QImage img(2, 2, QImage::Format_ARGB32);
        img.setPixel(0, 1, qRgba(255, 128, 0, 200));
        img.setPixel(1, 1, qRgba(0, 255, 64, 255));
        float rgba[2 * 4] = {};
        readNormalizedRow(img, 1, rgba);
        QCOMPARE(rgba[0], 1.0f);
        QCOMPARE(rgba[1], 128.0f / 255.0f);
        QCOMPARE(rgba[2], 0.0f);
        QCOMPARE(rgba[3], 200.0f / 255.0f);
        QCOMPARE(rgba[4], 0.0f);
        QCOMPARE(rgba[5], 1.0f);
        QCOMPARE(rgba[6], 64.0f / 255.0f);
        QCOMPARE(rgba[7], 1.0f);
    }

    void readNormalizedRowFromRgba64() {
        QImage img(2, 1, QImage::Format_RGBA64);
        QRgba64* row = reinterpret_cast<QRgba64*>(img.scanLine(0));
        row[0] = qRgba64(65535, 32768, 0, 51400);
        row[1] = qRgba64(257, 65534, 1, 65535);
        float rgba[2 * 4] = {};
        readNormalizedRow(img, 0, rgba);
        QCOMPARE(rgba[0], 1.0f);
        QCOMPARE(rgba[1], 32768.0f / 65535.0f);
        QCOMPARE(rgba[2], 0.0f);
        QCOMPARE(rgba[3], 51400.0f / 65535.0f);
        QCOMPARE(rgba[4], 257.0f / 65535.0f);
        QCOMPARE(rgba[5], 65534.0f / 65535.0f);
        QCOMPARE(rgba[6], 1.0f / 65535.0f);
        QCOMPARE(rgba[7], 1.0f);
    }

    void writeNormalizedRowToArgb32() {
        QImage img(2, 1, QImage::Format_ARGB32);
        img.fill(Qt::black);
        const float rgba[2 * 4] = {1.0f, 128.0f / 255.0f, 0.0f, 200.0f / 255.0f,
                                   0.25f, 0.5f, 0.75f, 1.0f};
        writeNormalizedRow(img, 0, rgba);
        QCOMPARE(img.pixel(0, 0), qRgba(255, 128, 0, 200));
        const QRgb second = img.pixel(1, 0);
        QCOMPARE(qRed(second), 64);    // qRound(0.25*255)
        QCOMPARE(qGreen(second), 128); // qRound(0.5*255)
        QCOMPARE(qBlue(second), 191);  // qRound(0.75*255)
        QCOMPARE(qAlpha(second), 255);
    }

    void writeNormalizedRowToRgba64() {
        QImage img(1, 1, QImage::Format_RGBA64);
        const float rgba[4] = {0.5f, 1.0f, 0.0f, 32768.0f / 65535.0f};
        writeNormalizedRow(img, 0, rgba);
        const QRgba64 px = reinterpret_cast<const QRgba64*>(img.constScanLine(0))[0];
        QCOMPARE(px.red(), quint16(32768));  // qRound(0.5*65535)=32768(0.5 恰在中点,四舍五入向上)
        QCOMPARE(px.green(), quint16(65535));
        QCOMPARE(px.blue(), quint16(0));
        QCOMPARE(px.alpha(), quint16(32768));
    }

    void sixteenBitRoundTripIsLossless() {
        // 覆盖值域关键点 + 全行扫描:read → write 后位级一致。
        QImage img(6, 1, QImage::Format_RGBA64);
        QRgba64* row = reinterpret_cast<QRgba64*>(img.scanLine(0));
        const quint16 samples[6] = {0, 1, 257, 32768, 65534, 65535};
        for (int x = 0; x < 6; ++x)
            row[x] = qRgba64(samples[x], samples[5 - x], samples[x] / 2, 65535 - samples[x]);
        QImage out(6, 1, QImage::Format_RGBA64);
        float rgba[6 * 4] = {};
        readNormalizedRow(img, 0, rgba);
        writeNormalizedRow(out, 0, rgba);
        QCOMPARE(memcmp(out.constScanLine(0), img.constScanLine(0), size_t(6) * 8), 0);
    }

    void eightBitRoundTripIsLossless() {
        QImage img(256, 1, QImage::Format_ARGB32);
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(0));
        for (int x = 0; x < 256; ++x)
            row[x] = qRgba(x, 255 - x, x / 2, x);
        QImage out(256, 1, QImage::Format_ARGB32);
        QVector<float> rgba(256 * 4);
        readNormalizedRow(img, 0, rgba.data());
        writeNormalizedRow(out, 0, rgba.data());
        QCOMPARE(memcmp(out.constScanLine(0), img.constScanLine(0), size_t(256) * 4), 0);
    }

    void writeClampsOutOfRangeValues() {
        QImage img(1, 1, QImage::Format_RGBA64);
        const float rgba[4] = {-0.5f, 1.5f, 0.0f, 2.0f};
        writeNormalizedRow(img, 0, rgba);
        const QRgba64 px = reinterpret_cast<const QRgba64*>(img.constScanLine(0))[0];
        QCOMPARE(px.red(), quint16(0));
        QCOMPARE(px.green(), quint16(65535));
        QCOMPARE(px.alpha(), quint16(65535));
    }
};

QTEST_APPLESS_MAIN(PrecisionTest)
#include "PrecisionTest.moc"
