#include "TgaImageSource.h"
#include "DdsImageSource.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QColorSpace>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QRgb>
#include <QRgba64>
#include <QTemporaryDir>

#include <cmath>
#include <cstring>
#include <limits>

using namespace janus;

namespace {

bool writeBytes(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

void appendLe16(QByteArray& out, quint16 v) {
    out.append(char(v & 0xFFU));
    out.append(char((v >> 8) & 0xFFU));
}

void appendLe32(QByteArray& out, quint32 v) {
    out.append(char(v & 0xFFU));
    out.append(char((v >> 8) & 0xFFU));
    out.append(char((v >> 16) & 0xFFU));
    out.append(char((v >> 24) & 0xFFU));
}

void appendLe64(QByteArray& out, quint64 v) {
    for (int i = 0; i < 8; ++i) out.append(char((v >> (8 * i)) & 0xFFU));
}

quint16 floatToHalfBits(float f) {
    if (std::isnan(f)) return 0x7E00U;
    if (std::isinf(f)) return f > 0.0f ? 0x7C00U : 0xFC00U;
    quint32 x = 0;
    std::memcpy(&x, &f, sizeof(x));
    const quint16 sign = quint16((x >> 16) & 0x8000U);
    int exp = int((x >> 23) & 0xFFU) - 127 + 15;
    quint32 mant = x & 0x007FFFFFU;
    if (exp <= 0) return sign;
    if (exp >= 31) return quint16(sign | 0x7C00U);
    return quint16(sign | (quint16(exp) << 10) | quint16(mant >> 13));
}

QByteArray buildTgaHeader(quint8 idLen, quint8 cmType, quint8 imgType,
                          quint16 cmFirst, quint16 cmLen, quint8 cmEntryBits,
                          quint16 w, quint16 h, quint8 bpp, quint8 desc) {
    QByteArray out;
    out.reserve(18);
    out.append(char(idLen));
    out.append(char(cmType));
    out.append(char(imgType));
    appendLe16(out, cmFirst);
    appendLe16(out, cmLen);
    out.append(char(cmEntryBits));
    appendLe16(out, 0);
    appendLe16(out, 0);
    appendLe16(out, w);
    appendLe16(out, h);
    out.append(char(bpp));
    out.append(char(desc));
    return out;
}

QByteArray buildDdsHeaderFourCc(quint32 w, quint32 h, const char fourCc[4],
                                quint32 dx10Format = 0, quint32 dx10Dim = 3) {
    QByteArray dds;
    dds.append("DDS ", 4);
    appendLe32(dds, 124);                  // dwSize
    appendLe32(dds, 0x1 | 0x2 | 0x4 | 0x1000);
    appendLe32(dds, h);
    appendLe32(dds, w);
    appendLe32(dds, 0);                    // pitchOrLinearSize
    appendLe32(dds, 0);                    // depth
    appendLe32(dds, 1);                    // mipMapCount
    for (int i = 0; i < 11; ++i) appendLe32(dds, 0);
    appendLe32(dds, 32);                   // ddspf.dwSize
    appendLe32(dds, 0x4);                  // DDPF_FOURCC
    dds.append(fourCc, 4);
    for (int i = 0; i < 5; ++i) appendLe32(dds, 0);  // bitcount + masks
    appendLe32(dds, 0x1000);               // caps
    for (int i = 0; i < 4; ++i) appendLe32(dds, 0);
    if (std::memcmp(fourCc, "DX10", 4) == 0) {
        appendLe32(dds, dx10Format);
        appendLe32(dds, dx10Dim);
        appendLe32(dds, 0);
        appendLe32(dds, 1);
        appendLe32(dds, 0);
    }
    return dds;
}

QByteArray buildDdsHeaderNumericFourCc(quint32 w, quint32 h, quint32 d3dFmt) {
    QByteArray dds;
    dds.append("DDS ", 4);
    appendLe32(dds, 124);
    appendLe32(dds, 0x1 | 0x2 | 0x4 | 0x1000);
    appendLe32(dds, h);
    appendLe32(dds, w);
    appendLe32(dds, 0);
    appendLe32(dds, 0);
    appendLe32(dds, 1);
    for (int i = 0; i < 11; ++i) appendLe32(dds, 0);
    appendLe32(dds, 32);
    appendLe32(dds, 0x4);
    appendLe32(dds, d3dFmt);
    for (int i = 0; i < 5; ++i) appendLe32(dds, 0);
    appendLe32(dds, 0x1000);
    for (int i = 0; i < 4; ++i) appendLe32(dds, 0);
    return dds;
}

QByteArray buildDdsHeaderBitMask(quint32 w, quint32 h, quint32 pfFlags,
                                 quint32 bitCount, quint32 rMask, quint32 gMask,
                                 quint32 bMask, quint32 aMask) {
    QByteArray dds;
    dds.append("DDS ", 4);
    appendLe32(dds, 124);
    appendLe32(dds, 0x1 | 0x2 | 0x4 | 0x1000);
    appendLe32(dds, h);
    appendLe32(dds, w);
    appendLe32(dds, w * (bitCount / 8));
    appendLe32(dds, 0);
    appendLe32(dds, 1);
    for (int i = 0; i < 11; ++i) appendLe32(dds, 0);
    appendLe32(dds, 32);
    appendLe32(dds, pfFlags);
    appendLe32(dds, 0);
    appendLe32(dds, bitCount);
    appendLe32(dds, rMask);
    appendLe32(dds, gMask);
    appendLe32(dds, bMask);
    appendLe32(dds, aMask);
    appendLe32(dds, 0x1000);
    for (int i = 0; i < 4; ++i) appendLe32(dds, 0);
    return dds;
}

quint16 packRgb565(int r, int g, int b) {
    return quint16(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

}  // namespace

class TextureFormatTest : public QObject {
    Q_OBJECT

private slots:
    // ---------------- TGA Happy Paths ----------------

    void tgaUncompressed24And32BitOrigins() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        core::TgaImageSource src;

        // 2x2 24-bit bottom-up: file row 0 is bottom (y=1), file row 1 is top (y=0).
        QByteArray raw24 = buildTgaHeader(0, 0, 2, 0, 0, 0, 2, 2, 24, 0x00);
        // BGR order: bottom-left (10,20,30), bottom-right (40,50,60),
        // top-left (200,100,50), top-right (10,240,20)
        const unsigned char px24[] = {
            30, 20, 10,  60, 50, 40,
            50, 100, 200, 20, 240, 10,
        };
        raw24.append(reinterpret_cast<const char*>(px24), sizeof(px24));
        const QString p24 = tmp.filePath(QStringLiteral("raw24.tga"));
        QVERIFY(writeBytes(p24, raw24));

        auto st = src.open(p24);
        QVERIFY(st != nullptr);
        QCOMPARE(st->size(), QSize(2, 2));
        const QImage img24 = st->readFrame(0);
        QCOMPARE(img24.size(), QSize(2, 2));
        QCOMPARE(img24.pixelColor(0, 0), QColor(200, 100, 50, 255));
        QCOMPARE(img24.pixelColor(1, 0), QColor(10, 240, 20, 255));
        QCOMPARE(img24.pixelColor(0, 1), QColor(10, 20, 30, 255));
        QCOMPARE(img24.pixelColor(1, 1), QColor(40, 50, 60, 255));

        // 2x1 32-bit top-down with alphaBits=8
        QByteArray raw32 = buildTgaHeader(0, 0, 2, 0, 0, 0, 2, 1, 32, 0x28);
        const unsigned char px32[] = {
            50, 100, 200, 128,
            10, 20, 30, 0,
        };
        raw32.append(reinterpret_cast<const char*>(px32), sizeof(px32));
        const QString p32 = tmp.filePath(QStringLiteral("raw32.tga"));
        QVERIFY(writeBytes(p32, raw32));
        auto st32 = src.open(p32);
        QVERIFY(st32 != nullptr);
        const QImage img32 = st32->readFrame(0);
        QCOMPARE(img32.pixelColor(0, 0), QColor(200, 100, 50, 128));
        QCOMPARE(img32.pixelColor(1, 0), QColor(30, 20, 10, 0));

        // Legacy 32-bit TGA with alphaBits=0 and all alpha bytes == 0 -> treated as opaque.
        QByteArray legacy32 = buildTgaHeader(0, 0, 2, 0, 0, 0, 2, 1, 32, 0x20);
        const unsigned char pxLeg[] = {
            50, 100, 200, 0,
            10, 20, 30, 0,
        };
        legacy32.append(reinterpret_cast<const char*>(pxLeg), sizeof(pxLeg));
        const QString pLeg = tmp.filePath(QStringLiteral("legacy32.tga"));
        QVERIFY(writeBytes(pLeg, legacy32));
        auto stLeg = src.open(pLeg);
        QVERIFY(stLeg != nullptr);
        const QImage imgLeg = stLeg->readFrame(0);
        QCOMPARE(imgLeg.pixelColor(0, 0), QColor(200, 100, 50, 255));
        QCOMPARE(imgLeg.pixelColor(1, 0), QColor(30, 20, 10, 255));
    }

    void tgaRleTrueColorGrayscaleAndColorMapped() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        core::TgaImageSource src;

        // 4x1 RLE 32-bit top-down + right-to-left (0x38):
        // RLE run of 2 pixels (B=10,G=20,R=30,A=255) + raw run of 2 pixels.
        QByteArray rle32 = buildTgaHeader(0, 0, 10, 0, 0, 0, 4, 1, 32, 0x38);
        const unsigned char rleData[] = {
            0x81, 10, 20, 30, 255,                   // repeat 2x
            0x01, 40, 50, 60, 200, 70, 80, 90, 120,  // raw 2x
        };
        rle32.append(reinterpret_cast<const char*>(rleData), sizeof(rleData));
        const QString pRle = tmp.filePath(QStringLiteral("rle32.tga"));
        QVERIFY(writeBytes(pRle, rle32));
        auto stRle = src.open(pRle);
        QVERIFY(stRle != nullptr);
        const QImage imgRle = stRle->readFrame(0);
        QCOMPARE(imgRle.size(), QSize(4, 1));
        // Because rightToLeft is set, linear index 0 maps to x=3, index 3 maps to x=0.
        QCOMPARE(imgRle.pixelColor(3, 0), QColor(30, 20, 10, 255));
        QCOMPARE(imgRle.pixelColor(2, 0), QColor(30, 20, 10, 255));
        QCOMPARE(imgRle.pixelColor(1, 0), QColor(60, 50, 40, 200));
        QCOMPARE(imgRle.pixelColor(0, 0), QColor(90, 80, 70, 120));

        // 3x1 RLE 16-bit grayscale (luminance + alpha)
        QByteArray rleGray = buildTgaHeader(0, 0, 11, 0, 0, 0, 3, 1, 16, 0x28);
        const unsigned char grayData[] = {
            0x81, 180, 255,   // 2x (180, 255)
            0x00, 64, 100,    // 1x (64, 100)
        };
        rleGray.append(reinterpret_cast<const char*>(grayData), sizeof(grayData));
        const QString pGray = tmp.filePath(QStringLiteral("gray16.tga"));
        QVERIFY(writeBytes(pGray, rleGray));
        auto stGray = src.open(pGray);
        QVERIFY(stGray != nullptr);
        const QImage imgGray = stGray->readFrame(0);
        QCOMPARE(imgGray.pixelColor(0, 0), QColor(180, 180, 180, 255));
        QCOMPARE(imgGray.pixelColor(2, 0), QColor(64, 64, 64, 100));

        // 2x1 RLE 8-bit colormapped with idLength=4 and cmFirstEntry=5
        QByteArray cm = buildTgaHeader(4, 1, 9, 5, 2, 24, 2, 1, 8, 0x20);
        cm.append("ID01", 4);
        // Palette entry 5: BGR(0,0,255)=red; entry 6: BGR(255,0,0)=blue
        const unsigned char pal[] = {0, 0, 255, 255, 0, 0};
        cm.append(reinterpret_cast<const char*>(pal), sizeof(pal));
        const unsigned char idxData[] = {0x01, 5, 6};
        cm.append(reinterpret_cast<const char*>(idxData), sizeof(idxData));
        const QString pCm = tmp.filePath(QStringLiteral("indexed.tga"));
        QVERIFY(writeBytes(pCm, cm));
        auto stCm = src.open(pCm);
        QVERIFY(stCm != nullptr);
        const QImage imgCm = stCm->readFrame(0);
        QCOMPARE(imgCm.pixelColor(0, 0), QColor(255, 0, 0, 255));
        QCOMPARE(imgCm.pixelColor(1, 0), QColor(0, 0, 255, 255));

        // 2x1 16-bit RGB5551 truecolor with 1-bit alpha
        QByteArray tc16 = buildTgaHeader(0, 0, 2, 0, 0, 0, 2, 1, 16, 0x21);
        appendLe16(tc16, quint16(0x8000U | (31U << 10)));  // opaque red
        appendLe16(tc16, quint16(31U));                    // transparent blue
        const QString p16 = tmp.filePath(QStringLiteral("rgb5551.tga"));
        QVERIFY(writeBytes(p16, tc16));
        auto st16 = src.open(p16);
        QVERIFY(st16 != nullptr);
        const QImage img16 = st16->readFrame(0);
        QCOMPARE(img16.pixelColor(0, 0), QColor(255, 0, 0, 255));
        QCOMPARE(img16.pixelColor(1, 0), QColor(0, 0, 255, 0));

        // readFrameScaled keeps aspect ratio and never upscales.
        QByteArray big = buildTgaHeader(0, 0, 11, 0, 0, 0, 40, 20, 8, 0x20);
        // 800 pixels via 7 RLE packets (6*128 + 32 = 800)
        for (int i = 0; i < 6; ++i) {
            big.append(static_cast<char>(quint8(0x80U | 127U)));
            big.append(static_cast<char>(quint8(120U)));
        }
        big.append(static_cast<char>(quint8(0x80U | 31U)));
        big.append(static_cast<char>(quint8(120U)));
        const QString pBig = tmp.filePath(QStringLiteral("scale.tga"));
        QVERIFY(writeBytes(pBig, big));
        auto stBig = src.open(pBig);
        QVERIFY(stBig != nullptr);
        QCOMPARE(stBig->readFrameScaled(0, QSize(10, 10)).size(), QSize(10, 5));
        QCOMPARE(stBig->readFrameScaled(0, QSize(100, 100)).size(), QSize(40, 20));
    }

    // ---------------- TGA Negative / Boundary Paths ----------------

    void tgaRejectsMalformedTruncatedOversizedAndRleOverrun() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        core::TgaImageSource src;

        // 1) Truncated header
        const QString pTruncHdr = tmp.filePath(QStringLiteral("short.tga"));
        QVERIFY(writeBytes(pTruncHdr, QByteArray(10, '\0')));
        QVERIFY(src.open(pTruncHdr) == nullptr);

        // 2) Zero dimensions & unsupported imageType & interleaved descriptor
        const QString pZero = tmp.filePath(QStringLiteral("zero.tga"));
        QVERIFY(writeBytes(pZero, buildTgaHeader(0, 0, 2, 0, 0, 0, 0, 4, 24, 0)));
        QVERIFY(src.open(pZero) == nullptr);

        const QString pBadType = tmp.filePath(QStringLiteral("badtype.tga"));
        QVERIFY(writeBytes(pBadType, buildTgaHeader(0, 0, 7, 0, 0, 0, 4, 4, 24, 0)));
        QVERIFY(src.open(pBadType) == nullptr);

        const QString pInterleaved = tmp.filePath(QStringLiteral("interleaved.tga"));
        QVERIFY(writeBytes(pInterleaved, buildTgaHeader(0, 0, 2, 0, 0, 0, 4, 4, 24, 0x40)));
        QVERIFY(src.open(pInterleaved) == nullptr);

        // 3) Oversized 20000x20000 (400MP > 128MP) rejected before allocation
        const QString pHuge = tmp.filePath(QStringLiteral("huge.tga"));
        QVERIFY(writeBytes(pHuge, buildTgaHeader(0, 0, 10, 0, 0, 0, 20000, 20000, 32, 0x20)));
        QVERIFY(src.open(pHuge) == nullptr);

        // 4) Truncated uncompressed payload
        QByteArray truncRaw = buildTgaHeader(0, 0, 2, 0, 0, 0, 4, 4, 24, 0x20);
        truncRaw.append(QByteArray(12, '\0'));  // needs 48 bytes
        const QString pTruncRaw = tmp.filePath(QStringLiteral("trunc_raw.tga"));
        QVERIFY(writeBytes(pTruncRaw, truncRaw));
        auto stTrunc = src.open(pTruncRaw);
        QVERIFY(stTrunc != nullptr);
        QVERIFY(stTrunc->readFrame(0).isNull());

        // 5) Malicious RLE packet declaring 10 pixels for a 2x2 (4px) image
        QByteArray overrun = buildTgaHeader(0, 0, 10, 0, 0, 0, 2, 2, 24, 0x20);
        const unsigned char badPkt[] = {0x89, 10, 20, 30};  // count=10 > 4
        overrun.append(reinterpret_cast<const char*>(badPkt), sizeof(badPkt));
        const QString pOverrun = tmp.filePath(QStringLiteral("rle_overrun.tga"));
        QVERIFY(writeBytes(pOverrun, overrun));
        auto stOverrun = src.open(pOverrun);
        QVERIFY(stOverrun != nullptr);
        QVERIFY(stOverrun->readFrame(0).isNull());

        // 6) Out-of-bounds colormap index
        QByteArray oobCm = buildTgaHeader(0, 1, 1, 0, 2, 24, 2, 1, 8, 0x20);
        oobCm.append(QByteArray(6, '\x7F'));
        oobCm.append(char(0));
        oobCm.append(char(5));  // out of [0..1]
        const QString pOobCm = tmp.filePath(QStringLiteral("oob_cm.tga"));
        QVERIFY(writeBytes(pOobCm, oobCm));
        auto stOob = src.open(pOobCm);
        QVERIFY(stOob != nullptr);
        QVERIFY(stOob->readFrame(0).isNull());
    }

    // ---------------- DDS Happy Paths ----------------

    void ddsLegacyBc1ThroughBc5AndNonMultipleOf4() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        core::DdsImageSource src;

        // BC1 (DXT1) 5x3 (non-multiple of 4 -> 2x1 blocks):
        // Block 0: c0 <= c1 -> index 3 is transparent black, index 0 is c0 (red).
        // Block 1: c0 > c1 -> index 0 is c0 (green).
        QByteArray dxt1 = buildDdsHeaderFourCc(5, 3, "DXT1");
        const quint16 red565 = packRgb565(255, 0, 0);
        const quint16 blue565 = packRgb565(0, 0, 255);
        const quint16 green565 = packRgb565(0, 255, 0);
        // Block 0: c0=blue565 < c1=red565; pixel 0 -> idx 0 (blue), pixel 1 -> idx 3 (transparent)
        appendLe16(dxt1, blue565);
        appendLe16(dxt1, red565);
        appendLe32(dxt1, (3U << 2));
        // Block 1: c0=green565 > c1=blue565; all idx 0 (green)
        appendLe16(dxt1, green565);
        appendLe16(dxt1, blue565);
        appendLe32(dxt1, 0U);
        const QString pDxt1 = tmp.filePath(QStringLiteral("non4_dxt1.dds"));
        QVERIFY(writeBytes(pDxt1, dxt1));

        auto st1 = src.open(pDxt1);
        QVERIFY(st1 != nullptr);
        QCOMPARE(st1->size(), QSize(5, 3));
        const QImage img1 = st1->readFrame(0);
        QCOMPARE(img1.size(), QSize(5, 3));
        QCOMPARE(img1.pixelColor(0, 0), QColor(0, 0, 255, 255));
        QCOMPARE(img1.pixelColor(1, 0).alpha(), 0);
        QCOMPARE(img1.pixelColor(4, 0), QColor(0, 255, 0, 255));

        // BC2 (DXT3) 4x4 with explicit 4-bit alpha (pixel 0 = 0x8 -> 136, pixel 1 = 0xF -> 255)
        QByteArray dxt3 = buildDdsHeaderFourCc(4, 4, "DXT3");
        appendLe64(dxt3, 0x00000000000000F8ULL);
        appendLe16(dxt3, red565);
        appendLe16(dxt3, blue565);
        appendLe32(dxt3, 0U);
        const QString pDxt3 = tmp.filePath(QStringLiteral("dxt3.dds"));
        QVERIFY(writeBytes(pDxt3, dxt3));
        const QImage img3 = src.open(pDxt3)->readFrame(0);
        QCOMPARE(img3.pixelColor(0, 0), QColor(255, 0, 0, 136));
        QCOMPARE(img3.pixelColor(1, 0), QColor(255, 0, 0, 255));

        // BC3 (DXT5) 4x4 with interpolated alpha (a0=200, a1=100, px0 idx=0 -> 200, px1 idx=1 -> 100)
        QByteArray dxt5 = buildDdsHeaderFourCc(4, 4, "DXT5");
        dxt5.append(static_cast<char>(quint8(200U)));
        dxt5.append(static_cast<char>(quint8(100U)));
        // 6 bytes of 3-bit indices: px0=0, px1=1 (bits 3..5 = 001 -> 0x08)
        const unsigned char idx5[6] = {0x08, 0, 0, 0, 0, 0};
        dxt5.append(reinterpret_cast<const char*>(idx5), 6);
        appendLe16(dxt5, green565);
        appendLe16(dxt5, blue565);
        appendLe32(dxt5, 0U);
        const QString pDxt5 = tmp.filePath(QStringLiteral("dxt5.dds"));
        QVERIFY(writeBytes(pDxt5, dxt5));
        const QImage img5 = src.open(pDxt5)->readFrame(0);
        QCOMPARE(img5.pixelColor(0, 0), QColor(0, 255, 0, 200));
        QCOMPARE(img5.pixelColor(1, 0), QColor(0, 255, 0, 100));

        // BC4 (ATI1) 4x4 grayscale
        QByteArray ati1 = buildDdsHeaderFourCc(4, 4, "ATI1");
        ati1.append(static_cast<char>(quint8(220U)));
        ati1.append(static_cast<char>(quint8(40U)));
        ati1.append(reinterpret_cast<const char*>(idx5), 6);
        const QString pAti1 = tmp.filePath(QStringLiteral("ati1.dds"));
        QVERIFY(writeBytes(pAti1, ati1));
        const QImage imgAti1 = src.open(pAti1)->readFrame(0);
        QCOMPARE(imgAti1.pixelColor(0, 0), QColor(220, 220, 220, 255));
        QCOMPARE(imgAti1.pixelColor(1, 0), QColor(40, 40, 40, 255));

        // BC5 (ATI2) 4x4 two-channel RG
        QByteArray ati2 = buildDdsHeaderFourCc(4, 4, "ATI2");
        ati2.append(static_cast<char>(quint8(210U)));
        ati2.append(static_cast<char>(quint8(30U)));
        ati2.append(QByteArray(6, '\0'));  // all R = 210
        ati2.append(static_cast<char>(quint8(150U)));
        ati2.append(static_cast<char>(quint8(50U)));
        ati2.append(QByteArray(6, '\0'));  // all G = 150
        const QString pAti2 = tmp.filePath(QStringLiteral("ati2.dds"));
        QVERIFY(writeBytes(pAti2, ati2));
        const QImage imgAti2 = src.open(pAti2)->readFrame(0);
        QCOMPARE(imgAti2.pixelColor(0, 0), QColor(210, 150, 0, 255));

        // BC4S (BC4_SNORM) 4x4: s0 = 127 (> s1 = -127), px0 idx=0 -> 255, px1 idx=1 -> 0
        QByteArray bc4s = buildDdsHeaderFourCc(4, 4, "BC4S");
        bc4s.append(static_cast<char>(qint8(127)));
        bc4s.append(static_cast<char>(qint8(-127)));
        bc4s.append(reinterpret_cast<const char*>(idx5), 6);
        const QString pBc4s = tmp.filePath(QStringLiteral("bc4s.dds"));
        QVERIFY(writeBytes(pBc4s, bc4s));
        auto stBc4s = src.open(pBc4s);
        QVERIFY(stBc4s != nullptr);
        const QImage imgBc4s = stBc4s->readFrame(0);
        QCOMPARE(imgBc4s.pixelColor(0, 0), QColor(255, 255, 255, 255));
        QCOMPARE(imgBc4s.pixelColor(1, 0), QColor(0, 0, 0, 255));
        QVERIFY(stBc4s->readFrame(1).isNull());

        // BC5S (BC5_SNORM) 4x4: R=(127, -127) idx0->255, G=(-127, 127) idx0->0
        QByteArray bc5s = buildDdsHeaderFourCc(4, 4, "BC5S");
        bc5s.append(static_cast<char>(qint8(127)));
        bc5s.append(static_cast<char>(qint8(-127)));
        bc5s.append(QByteArray(6, '\0'));
        bc5s.append(static_cast<char>(qint8(-127)));
        bc5s.append(static_cast<char>(qint8(127)));
        bc5s.append(QByteArray(6, '\0'));
        const QString pBc5s = tmp.filePath(QStringLiteral("bc5s.dds"));
        QVERIFY(writeBytes(pBc5s, bc5s));
        const QImage imgBc5s = src.open(pBc5s)->readFrame(0);
        QCOMPARE(imgBc5s.pixelColor(0, 0), QColor(255, 0, 0, 255));

        // DXT2 & DXT4 premultiplied alpha -> Format_ARGB32_Premultiplied
        QByteArray dxt2 = buildDdsHeaderFourCc(4, 4, "DXT2");
        appendLe64(dxt2, 0x0000000000000088ULL); // 4-bit alpha = 8 -> 136
        appendLe16(dxt2, packRgb565(128, 0, 0));
        appendLe16(dxt2, blue565);
        appendLe32(dxt2, 0U);
        const QString pDxt2 = tmp.filePath(QStringLiteral("dxt2.dds"));
        QVERIFY(writeBytes(pDxt2, dxt2));
        const QImage imgDxt2 = src.open(pDxt2)->readFrame(0);
        QCOMPARE(imgDxt2.format(), QImage::Format_ARGB32_Premultiplied);
        QCOMPARE(qAlpha(imgDxt2.pixel(0, 0)), 136);

        QByteArray dxt4 = buildDdsHeaderFourCc(4, 4, "DXT4");
        dxt4.append(static_cast<char>(quint8(128U)));
        dxt4.append(static_cast<char>(quint8(64U)));
        dxt4.append(QByteArray(6, '\0'));
        appendLe16(dxt4, packRgb565(0, 128, 0));
        appendLe16(dxt4, blue565);
        appendLe32(dxt4, 0U);
        const QString pDxt4 = tmp.filePath(QStringLiteral("dxt4.dds"));
        QVERIFY(writeBytes(pDxt4, dxt4));
        const QImage imgDxt4 = src.open(pDxt4)->readFrame(0);
        QCOMPARE(imgDxt4.format(), QImage::Format_ARGB32_Premultiplied);
        QCOMPARE(qAlpha(imgDxt4.pixel(0, 0)), 128);
    }

    void ddsDx10UncompressedAndHdrFloatFormats() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        core::DdsImageSource src;

        // DX10 R8G8B8A8_UNORM_SRGB (29)
        QByteArray rgba8 = buildDdsHeaderFourCc(2, 1, "DX10", 29);
        const unsigned char p8[] = {200, 100, 50, 180, 10, 20, 30, 255};
        rgba8.append(reinterpret_cast<const char*>(p8), sizeof(p8));
        const QString pRgba8 = tmp.filePath(QStringLiteral("dx10_rgba8.dds"));
        QVERIFY(writeBytes(pRgba8, rgba8));
        const QImage i8 = src.open(pRgba8)->readFrame(0);
        QCOMPARE(i8.pixelColor(0, 0), QColor(200, 100, 50, 180));
        QCOMPARE(i8.colorSpace(), QColorSpace(QColorSpace::SRgb));

        // DX10 R16G16B16A16_UNORM (11) -> Format_RGBA64
        QByteArray rgba16 = buildDdsHeaderFourCc(1, 1, "DX10", 11);
        appendLe16(rgba16, 65535);
        appendLe16(rgba16, 32768);
        appendLe16(rgba16, 0);
        appendLe16(rgba16, 40000);
        const QString pRgba16 = tmp.filePath(QStringLiteral("dx10_rgba16.dds"));
        QVERIFY(writeBytes(pRgba16, rgba16));
        const QImage i16 = src.open(pRgba16)->readFrame(0);
        QCOMPARE(i16.format(), QImage::Format_RGBA64);
        const QRgba64 c16 = reinterpret_cast<const QRgba64*>(i16.constScanLine(0))[0];
        QCOMPARE(c16.red(), quint16(65535));
        QCOMPARE(c16.green(), quint16(32768));
        QCOMPARE(c16.alpha(), quint16(40000));

        // DX10 R16G16B16A16_FLOAT (10) -> Format_RGBA32FPx4 + NaN/Inf sanitization + float downsample
        QByteArray hdr = buildDdsHeaderFourCc(4, 2, "DX10", 10);
        for (int i = 0; i < 8; ++i) {
            const float r = (i == 0) ? 2.5f : (i == 1 ? std::numeric_limits<float>::quiet_NaN() : 0.5f);
            const float g = (i == 1) ? std::numeric_limits<float>::infinity() : 1.0f;
            appendLe16(hdr, floatToHalfBits(r));
            appendLe16(hdr, floatToHalfBits(g));
            appendLe16(hdr, floatToHalfBits(0.25f));
            appendLe16(hdr, floatToHalfBits(1.0f));
        }
        const QString pHdr = tmp.filePath(QStringLiteral("dx10_hdr16f.dds"));
        QVERIFY(writeBytes(pHdr, hdr));
        auto stHdr = src.open(pHdr);
        QVERIFY(stHdr != nullptr);
        const QImage iHdr = stHdr->readFrame(0);
        QCOMPARE(iHdr.format(), QImage::Format_RGBA32FPx4);
        QCOMPARE(iHdr.colorSpace(), QColorSpace(QColorSpace::SRgbLinear));
        const auto* fRow = reinterpret_cast<const float*>(iHdr.constScanLine(0));
        QVERIFY(std::abs(fRow[0] - 2.5f) < 1e-2f);
        QVERIFY(std::isfinite(fRow[4]) && fRow[4] == 0.0f);       // NaN -> 0
        QVERIFY(std::isfinite(fRow[5]) && fRow[5] <= 65504.0f);   // +Inf -> finite
        const QImage iHdrScaled = stHdr->readFrameScaled(0, QSize(2, 2));
        QCOMPARE(iHdrScaled.format(), QImage::Format_RGBA32FPx4);
        QCOMPARE(iHdrScaled.size(), QSize(2, 1));

        // Legacy uncompressed bitmask: 8-bit L8 luminance + 32-bit BGRA
        QByteArray l8 = buildDdsHeaderBitMask(2, 1, 0x20000, 8, 0xFF, 0, 0, 0);
        l8.append(static_cast<char>(quint8(90U)));
        l8.append(static_cast<char>(quint8(240U)));
        const QString pL8 = tmp.filePath(QStringLiteral("legacy_l8.dds"));
        QVERIFY(writeBytes(pL8, l8));
        const QImage iL8 = src.open(pL8)->readFrame(0);
        QCOMPARE(iL8.pixelColor(0, 0), QColor(90, 90, 90, 255));
        QCOMPARE(iL8.pixelColor(1, 0), QColor(240, 240, 240, 255));

        // Legacy D3DFMT numeric FourCC float formats: 111 (R16F), 113 (A16B16G16R16F), 114 (R32F), 116 (A32B32G32A32F)
        {
            QByteArray d111 = buildDdsHeaderNumericFourCc(1, 1, 111U);
            appendLe16(d111, floatToHalfBits(1.5f));
            const QString p111 = tmp.filePath(QStringLiteral("d3d_111.dds"));
            QVERIFY(writeBytes(p111, d111));
            const QImage i111 = src.open(p111)->readFrame(0);
            QCOMPARE(i111.format(), QImage::Format_RGBA32FPx4);
            const auto* f111 = reinterpret_cast<const float*>(i111.constScanLine(0));
            QVERIFY(std::abs(f111[0] - 1.5f) < 1e-2f && std::abs(f111[1] - 1.5f) < 1e-2f);
            QCOMPARE(f111[3], 1.0f);

            QByteArray d113 = buildDdsHeaderNumericFourCc(1, 1, 113U);
            appendLe16(d113, floatToHalfBits(2.0f));
            appendLe16(d113, floatToHalfBits(0.5f));
            appendLe16(d113, floatToHalfBits(0.25f));
            appendLe16(d113, floatToHalfBits(0.75f));
            const QString p113 = tmp.filePath(QStringLiteral("d3d_113.dds"));
            QVERIFY(writeBytes(p113, d113));
            const QImage i113 = src.open(p113)->readFrame(0);
            const auto* f113 = reinterpret_cast<const float*>(i113.constScanLine(0));
            QVERIFY(std::abs(f113[0] - 2.0f) < 1e-2f && std::abs(f113[3] - 0.75f) < 1e-2f);

            const auto appendLeFloat = [](QByteArray& out, float fv) {
                quint32 bits = 0;
                std::memcpy(&bits, &fv, sizeof(bits));
                appendLe32(out, bits);
            };
            QByteArray d114 = buildDdsHeaderNumericFourCc(1, 1, 114U);
            appendLeFloat(d114, 3.25f);
            const QString p114 = tmp.filePath(QStringLiteral("d3d_114.dds"));
            QVERIFY(writeBytes(p114, d114));
            const QImage i114 = src.open(p114)->readFrame(0);
            const auto* f114 = reinterpret_cast<const float*>(i114.constScanLine(0));
            QVERIFY(std::abs(f114[0] - 3.25f) < 1e-5f);
            QVERIFY(std::abs(f114[2] - 3.25f) < 1e-5f);

            QByteArray d116 = buildDdsHeaderNumericFourCc(1, 1, 116U);
            appendLeFloat(d116, 4.5f);
            appendLeFloat(d116, 0.5f);
            appendLeFloat(d116, 0.25f);
            appendLeFloat(d116, 0.8f);
            const QString p116 = tmp.filePath(QStringLiteral("d3d_116.dds"));
            QVERIFY(writeBytes(p116, d116));
            const QImage i116 = src.open(p116)->readFrame(0);
            const auto* f116 = reinterpret_cast<const float*>(i116.constScanLine(0));
            QVERIFY(std::abs(f116[0] - 4.5f) < 1e-5f);
            QVERIFY(std::abs(f116[1] - 0.5f) < 1e-5f);
            QVERIFY(std::abs(f116[2] - 0.25f) < 1e-5f);
            QVERIFY(std::abs(f116[3] - 0.8f) < 1e-5f);
        }

        // BitMask B5G6R5, B5G5R5A1, and alpha-only (DDPF_ALPHA)
        {
            QByteArray b565 = buildDdsHeaderBitMask(1, 1, 0x40, 16, 0xF800U, 0x07E0U, 0x001FU, 0);
            appendLe16(b565, packRgb565(255, 0, 0));
            const QString p565 = tmp.filePath(QStringLiteral("b5g6r5.dds"));
            QVERIFY(writeBytes(p565, b565));
            QCOMPARE(src.open(p565)->readFrame(0).pixelColor(0, 0), QColor(255, 0, 0, 255));

            QByteArray b5551 = buildDdsHeaderBitMask(2, 1, 0x41, 16, 0x7C00U, 0x03E0U, 0x001FU, 0x8000U);
            appendLe16(b5551, quint16(0x8000U | (31U << 5))); // opaque green
            appendLe16(b5551, quint16(31U));                  // transparent blue
            const QString p5551 = tmp.filePath(QStringLiteral("b5g5r5a1.dds"));
            QVERIFY(writeBytes(p5551, b5551));
            const QImage i5551 = src.open(p5551)->readFrame(0);
            QCOMPARE(i5551.pixelColor(0, 0), QColor(0, 255, 0, 255));
            QCOMPARE(i5551.pixelColor(1, 0), QColor(0, 0, 255, 0));

            QByteArray alphaOnly = buildDdsHeaderBitMask(2, 1, 0x2, 8, 0, 0, 0, 0xFFU);
            alphaOnly.append(static_cast<char>(quint8(64U)));
            alphaOnly.append(static_cast<char>(quint8(255U)));
            const QString pAlpha = tmp.filePath(QStringLiteral("alpha_only.dds"));
            QVERIFY(writeBytes(pAlpha, alphaOnly));
            const QImage iAlpha = src.open(pAlpha)->readFrame(0);
            QCOMPARE(iAlpha.pixelColor(0, 0), QColor(255, 255, 255, 64));
            QCOMPARE(iAlpha.pixelColor(1, 0), QColor(255, 255, 255, 255));
        }
    }

    // ---------------- DDS Negative / Boundary Paths ----------------

    void ddsRejectsMalformedOversizedAndTruncated() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        core::DdsImageSource src;

        // 1) Truncated header
        const QString pShort = tmp.filePath(QStringLiteral("short.dds"));
        QVERIFY(writeBytes(pShort, QByteArray("DDS ", 4)));
        QVERIFY(src.open(pShort) == nullptr);

        // 2) Bad magic
        QByteArray badMagic = buildDdsHeaderFourCc(4, 4, "DXT1");
        badMagic[0] = 'X';
        const QString pBadMagic = tmp.filePath(QStringLiteral("badmagic.dds"));
        QVERIFY(writeBytes(pBadMagic, badMagic));
        QVERIFY(src.open(pBadMagic) == nullptr);

        // 3) Oversized 20000x20000 (400MP > 128MP)
        const QString pHuge = tmp.filePath(QStringLiteral("huge.dds"));
        QVERIFY(writeBytes(pHuge, buildDdsHeaderFourCc(20000, 20000, "DXT1")));
        QVERIFY(src.open(pHuge) == nullptr);

        // 4) Zero dimensions
        const QString pZero = tmp.filePath(QStringLiteral("zero.dds"));
        QVERIFY(writeBytes(pZero, buildDdsHeaderFourCc(0, 4, "DXT1")));
        QVERIFY(src.open(pZero) == nullptr);

        // 5) Unsupported DX10 format & 3D volume texture
        const QString pBadDxgi = tmp.filePath(QStringLiteral("baddxgi.dds"));
        QVERIFY(writeBytes(pBadDxgi, buildDdsHeaderFourCc(4, 4, "DX10", 999, 3)));
        QVERIFY(src.open(pBadDxgi) == nullptr);

        const QString pVol = tmp.filePath(QStringLiteral("vol3d.dds"));
        QVERIFY(writeBytes(pVol, buildDdsHeaderFourCc(4, 4, "DX10", 28, 4)));
        QVERIFY(src.open(pVol) == nullptr);

        // 6) Valid header but truncated BC1 payload -> readFrame returns null safely
        QByteArray truncData = buildDdsHeaderFourCc(8, 8, "DXT1");
        truncData.append(QByteArray(8, '\0'));  // needs 4*8 = 32 bytes
        const QString pTruncData = tmp.filePath(QStringLiteral("trunc_data.dds"));
        QVERIFY(writeBytes(pTruncData, truncData));
        auto stTrunc = src.open(pTruncData);
        QVERIFY(stTrunc != nullptr);
        QVERIFY(stTrunc->readFrame(0).isNull());

        // 7) Truncated DX10 header (130 bytes < 148)
        QByteArray truncDx10 = buildDdsHeaderFourCc(4, 4, "DX10", 28, 3).left(130);
        const QString pTruncDx10 = tmp.filePath(QStringLiteral("trunc_dx10.dds"));
        QVERIFY(writeBytes(pTruncDx10, truncDx10));
        QVERIFY(src.open(pTruncDx10) == nullptr);

        // 8) Invalid ddspf.dwSize (!= 32)
        QByteArray badPfSize = buildDdsHeaderFourCc(4, 4, "DXT1");
        badPfSize[76] = char(16);
        const QString pBadPf = tmp.filePath(QStringLiteral("bad_pfsize.dds"));
        QVERIFY(writeBytes(pBadPf, badPfSize));
        QVERIFY(src.open(pBadPf) == nullptr);

        // 9) Invalid BitMask bitCount (12)
        QByteArray badBits = buildDdsHeaderBitMask(2, 2, 0x40, 12, 0xF00U, 0x0F0U, 0x00FU, 0);
        badBits.append(QByteArray(16, '\0'));
        const QString pBadBits = tmp.filePath(QStringLiteral("bad_bitcount.dds"));
        QVERIFY(writeBytes(pBadBits, badBits));
        QVERIFY(src.open(pBadBits) == nullptr);
    }

    // ---------------- CoreContext Registry E2E ----------------

    void coreContextRegistersAndGuardsTgaAndDds() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TextureFormatE2E"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        const QStringList names = ctx.imageSources()->sourceNames();
        QVERIFY(names.contains(QStringLiteral("TgaImageSource")));
        QVERIFY(names.contains(QStringLiteral("DdsImageSource")));
        const QStringList exts = ctx.imageSources()->supportedExtensions();
        QVERIFY(exts.contains(QStringLiteral("tga")));
        QVERIFY(exts.contains(QStringLiteral("dds")));

        // Oversized TGA must NOT bypass TgaImageSource into QtImageSource/qtga.dll.
        const QString pHugeTga = tmp.filePath(QStringLiteral("huge_reg.tga"));
        QVERIFY(writeBytes(pHugeTga, buildTgaHeader(0, 0, 2, 0, 0, 0, 20000, 20000, 24, 0)));
        QVERIFY2(ctx.imageSources()->open(pHugeTga) == nullptr,
                 "oversized TGA must not fall back to QtImageSource");

        // Disguised PNG renamed to .tga still opens via QtImageSource.
        const QString pDisguised = tmp.filePath(QStringLiteral("actually_png.tga"));
        QImage pngImg(8, 6, QImage::Format_RGB32);
        pngImg.fill(QColor(12, 34, 56));
        QVERIFY(pngImg.save(pDisguised, "PNG"));
        auto stPng = ctx.imageSources()->open(pDisguised);
        QVERIFY(stPng != nullptr);
        QCOMPARE(stPng->size(), QSize(8, 6));

        // Magic-sniffed DX10 DDS with .bin extension opens via DdsImageSource.
        QByteArray ddsBin = buildDdsHeaderFourCc(2, 2, "DX10", 28);
        const unsigned char px[16] = {
            255, 0, 0, 255,   0, 255, 0, 255,
            0, 0, 255, 255,   255, 255, 0, 255,
        };
        ddsBin.append(reinterpret_cast<const char*>(px), sizeof(px));
        const QString pDdsBin = tmp.filePath(QStringLiteral("tex.bin"));
        QVERIFY(writeBytes(pDdsBin, ddsBin));
        auto stDds = ctx.imageSources()->open(pDdsBin);
        QVERIFY(stDds != nullptr);
        QCOMPARE(stDds->readFrame(0).pixelColor(0, 0), QColor(255, 0, 0, 255));
        QCOMPARE(stDds->readFrame(0).pixelColor(1, 1), QColor(255, 255, 0, 255));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(TextureFormat, TextureFormatTest)
#include "TextureFormatTest.moc"
