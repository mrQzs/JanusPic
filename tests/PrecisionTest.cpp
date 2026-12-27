#include "janus/core/ExrDisplay.h"
#include "janus/core/Precision.h"

#include <QFloat16>
#include <QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <cstring>
#include <limits>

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

    void writeTreatsNanAsZero() {
        QImage img(1, 1, QImage::Format_RGBA64);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float rgba[4] = {nan, 0.5f, nan, 1.0f};
        writeNormalizedRow(img, 0, rgba);
        const QRgba64 px = reinterpret_cast<const QRgba64*>(img.constScanLine(0))[0];
        QCOMPARE(px.red(), quint16(0));
        QCOMPARE(px.blue(), quint16(0));
        QCOMPARE(px.alpha(), quint16(65535));
    }

    void rowAccessRespectsExternalStridePadding() {
        // 自定义 bytesPerLine(行尾 8 字节 padding)的两行图:行级读写不得跨行误触。
        constexpr int w = 3, h = 2, bpp = 8, pad = 8;
        constexpr int stride = w * bpp + pad;
        alignas(4) uchar buf[stride * h];
        memset(buf, 0xAB, sizeof(buf));  // 哨兵
        QImage img(buf, w, h, stride, QImage::Format_RGBA64);
        QRgba64* row1 = reinterpret_cast<QRgba64*>(img.scanLine(1));
        for (int x = 0; x < w; ++x) row1[x] = qRgba64(1000 * (x + 1), 0, 65535, 65535);

        float rgba[w * 4] = {};
        readNormalizedRow(img, 1, rgba);
        QCOMPARE(rgba[0], 1000.0f / 65535.0f);
        QCOMPARE(rgba[8], 3000.0f / 65535.0f);

        writeNormalizedRow(img, 0, rgba);  // 写第 0 行,第 1 行与 padding 不得变
        QCOMPARE(reinterpret_cast<const QRgba64*>(img.constScanLine(1))[2].red(), quint16(3000));
        for (int i = w * bpp; i < stride; ++i)
            QCOMPARE(buf[stride * 0 + i], uchar(0xAB));  // 第 0 行行尾哨兵完好
    }

    // --- code value 行接口:统一 0..65535 域,供 65536 级 LUT 直索引(D3) ---

    void readCodeValueRowFromRgba64IsNative() {
        QImage img(2, 1, QImage::Format_RGBA64);
        QRgba64* row = reinterpret_cast<QRgba64*>(img.scanLine(0));
        row[0] = qRgba64(0, 257, 32768, 65535);
        row[1] = qRgba64(65534, 1, 513, 51400);
        int codes[2 * 4] = {};
        readCodeValueRow(img, 0, codes);
        QCOMPARE(codes[0], 0);
        QCOMPARE(codes[1], 257);
        QCOMPARE(codes[2], 32768);
        QCOMPARE(codes[3], 65535);
        QCOMPARE(codes[4], 65534);
        QCOMPARE(codes[7], 51400);
    }

    void readCodeValueRowFromArgb32ScalesBy257() {
        // 8-bit code v 放大为 v*257:与 D3 的求值点重合性质一致(x=v*257/65535=v/255)。
        QImage img(2, 1, QImage::Format_ARGB32);
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(0));
        row[0] = qRgba(0, 1, 128, 255);
        row[1] = qRgba(255, 64, 0, 200);
        int codes[2 * 4] = {};
        readCodeValueRow(img, 0, codes);
        QCOMPARE(codes[0], 0);
        QCOMPARE(codes[1], 257);
        QCOMPARE(codes[2], 128 * 257);
        QCOMPARE(codes[3], 65535);
        QCOMPARE(codes[4], 65535);
        QCOMPARE(codes[7], 200 * 257);
    }

    void writeCodeValueRowRoundTripsBothDepths() {
        // RGBA64:原生直写;ARGB32:qRound(c/257) 缩回,v*257 精确还原。
        QImage deep(1, 1, QImage::Format_RGBA64);
        const int deepCodes[4] = {65534, 0, 257, 32768};
        writeCodeValueRow(deep, 0, deepCodes);
        const QRgba64 px = reinterpret_cast<const QRgba64*>(deep.constScanLine(0))[0];
        QCOMPARE(px.red(), quint16(65534));
        QCOMPARE(px.blue(), quint16(257));

        QImage shallow(256, 1, QImage::Format_ARGB32);
        QVector<int> codes(256 * 4);
        for (int v = 0; v < 256; ++v) {
            codes[v * 4 + 0] = v * 257;
            codes[v * 4 + 1] = (255 - v) * 257;
            codes[v * 4 + 2] = 0;
            codes[v * 4 + 3] = 65535;
        }
        writeCodeValueRow(shallow, 0, codes.data());
        for (int v = 0; v < 256; ++v) {
            QCOMPARE(qRed(shallow.pixel(v, 0)), v);
            QCOMPARE(qGreen(shallow.pixel(v, 0)), 255 - v);
        }
    }

    void writeCodeValueRowClampsOutOfRange() {
        QImage img(1, 1, QImage::Format_RGBA64);
        const int codes[4] = {-5, 70000, 0, 65535};
        writeCodeValueRow(img, 0, codes);
        const QRgba64 px = reinterpret_cast<const QRgba64*>(img.constScanLine(0))[0];
        QCOMPARE(px.red(), quint16(0));
        QCOMPARE(px.green(), quint16(65535));
    }

    void deepDowngradeStaysWithinOneOfShift() {
        // 16d 复核(Codex 高风险 2):逃生舱降 8 走 convertToFormat(round 语义),
        // TIFF 回退路径走 libTIFF RGBA 的 >>8 截断——固化两者全值域最大差
        // 1 LSB,即两条 8-bit 路径对用户不可感知地一致。
        QImage deep(4096, 1, QImage::Format_RGBA64);
        auto* row = reinterpret_cast<QRgba64*>(deep.scanLine(0));
        for (int x = 0; x < 4096; ++x) {
            const quint16 v = quint16(x * 16 + (x % 16));
            row[x] = qRgba64(v, quint16(65535 - v), quint16(v / 2), 65535);
        }
        const QImage shallow = deep.convertToFormat(QImage::Format_ARGB32);
        const auto* out = reinterpret_cast<const QRgb*>(shallow.constScanLine(0));
        for (int x = 0; x < 4096; ++x) {
            const QRgba64 src = row[x];
            QVERIFY(qAbs(qRed(out[x])   - (src.red() >> 8))   <= 1);
            QVERIFY(qAbs(qGreen(out[x]) - (src.green() >> 8)) <= 1);
            QVERIFY(qAbs(qBlue(out[x])  - (src.blue() >> 8))  <= 1);
        }
    }

    void oddWidthRowsReadAndWriteCleanly() {
        QImage img(3, 1, QImage::Format_ARGB32);
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(0));
        row[0] = qRgba(10, 20, 30, 40);
        row[1] = qRgba(50, 60, 70, 80);
        row[2] = qRgba(90, 100, 110, 120);
        float rgba[3 * 4] = {};
        readNormalizedRow(img, 0, rgba);
        QImage out(3, 1, QImage::Format_ARGB32);
        writeNormalizedRow(out, 0, rgba);
        QCOMPARE(memcmp(out.constScanLine(0), img.constScanLine(0), size_t(3) * 4), 0);
    }

    void imageHasNonOpaqueAlphaCoversFastAndFallbackPaths() {
        QVERIFY(!imageHasNonOpaqueAlpha(QImage()));

        // Opaque formats ignore unused high byte even when raw memory has 0x00.
        QImage rgb32(5, 3, QImage::Format_RGB32);
        memset(rgb32.bits(), 0x00, size_t(rgb32.sizeInBytes()));
        QVERIFY(!imageHasNonOpaqueAlpha(rgb32));

        // ARGB32 with odd width + external zero-filled stride padding must ignore padding bytes.
        constexpr int w = 7, h = 3, stride = w * 4 + 8;
        alignas(8) uchar paddedBuf[stride * h];
        memset(paddedBuf, 0x00, sizeof(paddedBuf));
        QImage argbPadded(paddedBuf, w, h, stride, QImage::Format_ARGB32);
        for (int y = 0; y < h; ++y) {
            auto* row = reinterpret_cast<QRgb*>(argbPadded.scanLine(y));
            for (int x = 0; x < w; ++x)
                row[x] = qRgba(12, 34, 56, 255);
        }
        QVERIFY(!imageHasNonOpaqueAlpha(argbPadded));

        // Single translucent pixel at odd tail column (w - 1, h - 1).
        reinterpret_cast<QRgb*>(argbPadded.scanLine(h - 1))[w - 1] = qRgba(12, 34, 56, 254);
        QVERIFY(imageHasNonOpaqueAlpha(argbPadded));

        // RGBA8888 even & odd tail detection.
        QImage rgba8(5, 2, QImage::Format_RGBA8888);
        rgba8.fill(QColor(10, 20, 30, 255));
        QVERIFY(!imageHasNonOpaqueAlpha(rgba8));
        rgba8.setPixelColor(4, 1, QColor(10, 20, 30, 0));
        QVERIFY(imageHasNonOpaqueAlpha(rgba8));

        // 16-bit RGBA64 uses alpha8() semantics (0xFFFF and 0xFFFE round to 255; <=0xFEFF < 255).
        QImage rgba64(3, 2, QImage::Format_RGBA64);
        rgba64.fill(Qt::white);
        QVERIFY(!imageHasNonOpaqueAlpha(rgba64));
        reinterpret_cast<QRgba64*>(rgba64.scanLine(1))[2] = qRgba64(100, 200, 300, 0xFFFE);
        QVERIFY(!imageHasNonOpaqueAlpha(rgba64));
        reinterpret_cast<QRgba64*>(rgba64.scanLine(1))[2] = qRgba64(100, 200, 300, 0xFE00);
        QVERIFY(imageHasNonOpaqueAlpha(rgba64));

        // Alpha8 fast path.
        QImage alpha8(5, 2, QImage::Format_Alpha8);
        alpha8.fill(0xFF);
        QVERIFY(!imageHasNonOpaqueAlpha(alpha8));
        alpha8.scanLine(1)[4] = 0x7F;
        QVERIFY(imageHasNonOpaqueAlpha(alpha8));

        // Float HDR fast paths: NaN, +/-Inf, and >= 1.0f render as opaque 255 in ExrDisplay.
        QImage rgba32f(3, 2, QImage::Format_RGBA32FPx4);
        for (int y = 0; y < 2; ++y) {
            auto* row = reinterpret_cast<float*>(rgba32f.scanLine(y));
            for (int x = 0; x < 3; ++x) {
                row[x * 4 + 0] = 0.5f;
                row[x * 4 + 1] = 0.25f;
                row[x * 4 + 2] = 0.75f;
                row[x * 4 + 3] = 1.0f;
            }
        }
        reinterpret_cast<float*>(rgba32f.scanLine(0))[0 * 4 + 3] =
            std::numeric_limits<float>::quiet_NaN();
        reinterpret_cast<float*>(rgba32f.scanLine(0))[1 * 4 + 3] =
            std::numeric_limits<float>::infinity();
        reinterpret_cast<float*>(rgba32f.scanLine(0))[2 * 4 + 3] =
            -std::numeric_limits<float>::infinity();
        reinterpret_cast<float*>(rgba32f.scanLine(1))[0 * 4 + 3] = 2.5f;
        reinterpret_cast<float*>(rgba32f.scanLine(1))[1 * 4 + 3] =
            std::numeric_limits<float>::max();
        QVERIFY(!imageHasNonOpaqueAlpha(rgba32f));

        // Exact IEEE-754 254.5 / 255 rounding boundary must agree 1:1 with renderFloatPreview():
        // 254.5f / 255.0f rounds up in binary32 to 0x3f7f8081 (255 opaque), while the adjacent
        // lower ULP 0x3f7f8080 rounds to 254 (non-opaque).
        const float boundaryOpaque = 254.5f / 255.0f;
        const float boundaryNonOpaque = std::nextafter(boundaryOpaque, 0.0f);
        reinterpret_cast<float*>(rgba32f.scanLine(1))[2 * 4 + 3] = boundaryOpaque;
        QCOMPARE(imageHasNonOpaqueAlpha(rgba32f),
                 imageHasNonOpaqueAlpha(renderFloatPreview(rgba32f)));
        QVERIFY(!imageHasNonOpaqueAlpha(rgba32f));

        reinterpret_cast<float*>(rgba32f.scanLine(1))[2 * 4 + 3] = boundaryNonOpaque;
        QCOMPARE(imageHasNonOpaqueAlpha(rgba32f),
                 imageHasNonOpaqueAlpha(renderFloatPreview(rgba32f)));
        QVERIFY(imageHasNonOpaqueAlpha(rgba32f));

        // Extreme negative finite float clamps to alpha 0 without float overflow.
        reinterpret_cast<float*>(rgba32f.scanLine(1))[2 * 4 + 3] =
            -std::numeric_limits<float>::max();
        QCOMPARE(imageHasNonOpaqueAlpha(rgba32f),
                 imageHasNonOpaqueAlpha(renderFloatPreview(rgba32f)));
        QVERIFY(imageHasNonOpaqueAlpha(rgba32f));

        QImage rgba16f(2, 2, QImage::Format_RGBA16FPx4);
        for (int y = 0; y < 2; ++y) {
            auto* row = reinterpret_cast<qfloat16*>(rgba16f.scanLine(y));
            for (int x = 0; x < 2; ++x) {
                row[x * 4 + 0] = qfloat16(0.2f);
                row[x * 4 + 1] = qfloat16(0.4f);
                row[x * 4 + 2] = qfloat16(0.6f);
                row[x * 4 + 3] = qfloat16(1.0f);
            }
        }
        QVERIFY(!imageHasNonOpaqueAlpha(rgba16f));
        reinterpret_cast<qfloat16*>(rgba16f.scanLine(1))[1 * 4 + 3] = qfloat16(0.75f);
        QVERIFY(imageHasNonOpaqueAlpha(rgba16f));

        // Fallback format (Indexed8 with alpha palette entry).
        QImage indexed(3, 2, QImage::Format_Indexed8);
        indexed.setColorTable({qRgba(255, 0, 0, 255), qRgba(0, 255, 0, 128)});
        indexed.fill(0);
        QVERIFY(!imageHasNonOpaqueAlpha(indexed));
        indexed.setPixel(2, 1, 1);
        QVERIFY(imageHasNonOpaqueAlpha(indexed));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(Precision, PrecisionTest)
#include "PrecisionTest.moc"
