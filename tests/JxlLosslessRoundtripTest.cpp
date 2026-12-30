#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QColorSpace>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QRgba64>
#include <QTemporaryDir>
#include <QtTest>

#include <cstring>

using namespace janus::core;

namespace {

class MemoryConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def = {}) const override { return m.value(k, def); }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

// Synthesizes a realistic 4-channel RGBA8888 desktop window capture with:
// 1) Transparent rounded corners where alpha == 0 BUT unpremultiplied window RGB remains non-zero (FM-04);
// 2) Soft semi-transparent Gaussian-like drop shadow ring (0 < alpha < 255);
// 3) Realistic anti-aliased UI chrome, typography, 2D gradient cards, and photographic preview content.
QImage makeSyntheticWindowWithShadowRgba8(int width, int height) {
    QImage img(width, height, QImage::Format_RGBA8888);
    // Start exterior with non-zero unpremultiplied window frame RGB at alpha == 0 (FM-04).
    img.fill(QColor(36, 41, 52, 0));

    const int margin = 20;
    const QRect winRect(margin, margin, width - margin * 2, height - margin * 2);

    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        for (int r = 16; r >= 1; --r) {
            const int alpha = (17 - r) * 7;
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(10, 14, 22, alpha));
            p.drawRoundedRect(winRect.adjusted(-r, -r + 4, r, r + 4), 12.0 + r * 0.5, 12.0 + r * 0.5);
        }

        QPainterPath clip;
        clip.addRoundedRect(winRect, 10.0, 10.0);
        p.setClipPath(clip);

        QLinearGradient bgGrad(winRect.topLeft(), winRect.bottomRight());
        bgGrad.setColorAt(0.0, QColor(22, 26, 35, 255));
        bgGrad.setColorAt(0.55, QColor(30, 36, 48, 255));
        bgGrad.setColorAt(1.0, QColor(18, 22, 30, 255));
        p.fillRect(winRect, bgGrad);
        p.fillRect(QRect(winRect.left(), winRect.top(), winRect.width(), 36), QColor(36, 42, 54, 255));

        // 2D radial/diagonal preview cards (realistic photo/hero card inside captured app window)
        const QRect heroRect(winRect.left() + 20, winRect.top() + 50,
                             std::max(80, winRect.width() / 2 - 28),
                             std::max(60, winRect.height() - 74));
        QRadialGradient radial(heroRect.center(), std::max(heroRect.width(), heroRect.height()) * 0.75);
        radial.setColorAt(0.0, QColor(74, 156, 232, 255));
        radial.setColorAt(0.45, QColor(138, 86, 204, 255));
        radial.setColorAt(1.0, QColor(28, 42, 68, 255));
        p.setPen(QPen(QColor(120, 175, 240, 180), 1.5));
        p.setBrush(radial);
        p.drawRoundedRect(heroRect, 8.0, 8.0);

        QFont codeFont(QStringLiteral("Consolas"));
        codeFont.setPixelSize(13);
        p.setFont(codeFont);
        const int textLeft = heroRect.right() + 18;
        int idx = 0;
        for (int y = winRect.top() + 64; y < winRect.bottom() - 16; y += 20, ++idx) {
            p.setPen((idx % 3 == 0) ? QColor(126, 208, 255, 255)
                                    : ((idx % 3 == 1) ? QColor(224, 231, 242, 255)
                                                      : QColor(142, 224, 176, 255)));
            p.drawText(QPoint(textLeft, y),
                       QStringLiteral("JxlLosslessCodec::encode(row=%1, keep_invisible=1);").arg(idx));
        }
    }

    // Re-stamp exterior alpha == 0 corner pixels with deterministic non-zero RGB values
    // so invisible-RGB preservation (FM-04) is strictly verified alongside realistic UI compression.
    for (int y = 0; y < 12 && y < height; ++y) {
        uchar* row = img.scanLine(y);
        for (int x = 0; x < 12 && x < width; ++x) {
            uchar* px = row + x * 4;
            if (px[3] == 0) {
                px[0] = static_cast<uchar>((x * 37 + y * 13 + 173) & 0xFF);
                px[1] = static_cast<uchar>((x * 59 + y * 29 + 91) & 0xFF);
                px[2] = static_cast<uchar>((x * 17 + y * 71 + 241) & 0xFF);
            }
        }
    }
    img.setColorSpace(QColorSpace::SRgb);
    return img;
}

void assertImagesBitExact(const QImage& expected, const QImage& actual) {
    QCOMPARE(actual.size(), expected.size());
    QCOMPARE(actual.format(), expected.format());
    const qsizetype rowBytes = static_cast<qsizetype>(expected.width())
                             * (expected.depth() / 8);
    for (int y = 0; y < expected.height(); ++y) {
        const int cmp = std::memcmp(expected.constScanLine(y),
                                    actual.constScanLine(y),
                                    static_cast<size_t>(rowBytes));
        if (cmp != 0) {
            QFAIL(qPrintable(QStringLiteral("Scanline %1 pixel mismatch (non-lossless round-trip)").arg(y)));
        }
    }
}

}  // namespace

class JxlLosslessRoundtripTest final : public QObject {
    Q_OBJECT
private slots:
    void rgbaTransparentShadowBitExactRoundtrip();
    void displayP3IccAnd16BitRgba64LosslessRoundtrip();
    void pngFallbackAndDiskWriteFailureLeaveZeroOrphanFiles();
    void benchmarkLosslessJxlVsPngCompressionAndLatency();
    void oddDimensionsAndArgb32InvisibleRgbBitExactRoundtrip();
};

void JxlLosslessRoundtripTest::rgbaTransparentShadowBitExactRoundtrip() {
    const QImage original = makeSyntheticWindowWithShadowRgba8(480, 320);
    QVERIFY(JxlLosslessCodec::detectEffectiveAlpha(original));

    // Verify alpha == 0 pixels indeed hold non-zero RGB before round-trip.
    const uchar* cornerPx = original.constScanLine(0);
    QCOMPARE(int(cornerPx[3]), 0);
    QVERIFY(cornerPx[0] != 0 || cornerPx[1] != 0 || cornerPx[2] != 0);

    // 1. Lossless PNG encode/decode preserves straight RGBA including A==0 RGB.
    QByteArray pngBytes;
    QString err;
    QCOMPARE(JxlLosslessCodec::encodeLosslessPng(original, pngBytes, 50, &err),
             JxlCodecStatus::Ok);
    QVERIFY2(!pngBytes.isEmpty(), qPrintable(err));

    QImage pngDecoded;
    QCOMPARE(JxlLosslessCodec::decodePngToRgba(pngBytes, pngDecoded, &err),
             JxlCodecStatus::Ok);
    assertImagesBitExact(original, pngDecoded);

    // 2. Full PNG -> Modular Lossless JXL (keep_invisible=1) -> Exported PNG round-trip.
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    if (JxlLosslessCodec::isJxlEncoderAvailable()) {
        QByteArray jxlBytes;
        JxlEncodeOptions opts;
        opts.effort = 4;
        opts.keepInvisibleRgb = true;
        QCOMPARE(JxlLosslessCodec::encodeLosslessJxl(pngDecoded, jxlBytes, opts, &err),
                 JxlCodecStatus::Ok);
        QVERIFY2(!jxlBytes.isEmpty(), qPrintable(err));
        QVERIFY2(jxlBytes.size() < pngBytes.size(),
                 qPrintable(QStringLiteral("Expected JXL (%1 B) < PNG (%2 B) on UI screenshot")
                                .arg(jxlBytes.size())
                                .arg(pngBytes.size())));

        QImage jxlDecoded;
        QCOMPARE(JxlLosslessCodec::decodeJxlToRgba(jxlBytes, jxlDecoded, &err),
                 JxlCodecStatus::Ok);
        assertImagesBitExact(pngDecoded, jxlDecoded);

        const auto diskWrite = JxlLosslessCodec::writeArchiveAtomically(
            pngDecoded, tempDir.filePath(QStringLiteral("win_shadow")),
            ScreenshotArchiveFormat::LosslessJxl, opts, /*allowPngFallback=*/false);
        QVERIFY2(diskWrite.ok(), qPrintable(diskWrite.error));
        QCOMPARE(diskWrite.actualFormat, ScreenshotArchiveFormat::LosslessJxl);
        QVERIFY(!diskWrite.fellBackToPng);
        QVERIFY(diskWrite.hasAlpha);
        QVERIFY(diskWrite.finalPath.endsWith(QStringLiteral(".jxl")));

        // Verify viewer ImageSourceRegistry can open the archived .jxl directly.
        MemoryConfig cfg;
        CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        auto stream = ctx.imageSources()->open(diskWrite.finalPath);
        QVERIFY(stream != nullptr);
        const QImage viewerImg = stream->readFrame(0);
        QVERIFY(!viewerImg.isNull());
        QCOMPARE(viewerImg.size(), original.size());

        // Export archived .jxl back to .png and verify 100% bit-exact pixel match.
        const QString exportedPngPath = tempDir.filePath(QStringLiteral("exported.png"));
        QCOMPARE(JxlLosslessCodec::exportArchivedFile(
                     diskWrite.finalPath, exportedPngPath, "PNG", -1, &err),
                 JxlCodecStatus::Ok);
        QFile expFile(exportedPngPath);
        QVERIFY(expFile.open(QIODevice::ReadOnly));
        QImage exportedDecoded;
        QCOMPARE(JxlLosslessCodec::decodePngToRgba(expFile.readAll(), exportedDecoded, &err),
                 JxlCodecStatus::Ok);
        assertImagesBitExact(pngDecoded, exportedDecoded);
    } else {
        // CI baseline without libjxl: verify explicit Unavailable when fallback disabled,
        // and lossless PNG fallback when fallback enabled (FM-03).
        QByteArray jxlBytes;
        QCOMPARE(JxlLosslessCodec::encodeLosslessJxl(pngDecoded, jxlBytes),
                 JxlCodecStatus::Unavailable);

        const auto fallbackWrite = JxlLosslessCodec::writeArchiveAtomically(
            pngDecoded, tempDir.filePath(QStringLiteral("win_shadow_fb")),
            ScreenshotArchiveFormat::LosslessJxl, {}, /*allowPngFallback=*/true);
        QVERIFY(fallbackWrite.ok());
        QVERIFY(fallbackWrite.fellBackToPng);
        QCOMPARE(fallbackWrite.actualFormat, ScreenshotArchiveFormat::Png);
        QVERIFY(fallbackWrite.finalPath.endsWith(QStringLiteral(".png")));
    }
}

void JxlLosslessRoundtripTest::displayP3IccAnd16BitRgba64LosslessRoundtrip() {
    if (!JxlLosslessCodec::isJxlEncoderAvailable())
        QSKIP("libjxl encoder disabled in no-thirdparty build");

    // 1. Display P3 ICC profile preservation on 8-bit RGBA.
    QImage p3Img = makeSyntheticWindowWithShadowRgba8(160, 120);
    const QColorSpace p3Space(QColorSpace::DisplayP3);
    p3Img.setColorSpace(p3Space);
    const QByteArray expectedIcc = p3Img.colorSpace().iccProfile();
    QVERIFY(!expectedIcc.isEmpty());

    QByteArray p3Jxl;
    QString err;
    QCOMPARE(JxlLosslessCodec::encodeLosslessJxl(p3Img, p3Jxl, {}, &err), JxlCodecStatus::Ok);
    QImage p3Decoded;
    QCOMPARE(JxlLosslessCodec::decodeJxlToRgba(p3Jxl, p3Decoded, &err), JxlCodecStatus::Ok);
    assertImagesBitExact(p3Img, p3Decoded);
    QCOMPARE(p3Decoded.colorSpace().iccProfile(), expectedIcc);

    // 2. 16-bit RGBA64 HDR/deep-color lossless round-trip (including A==0 non-zero RGB).
    QImage img16(128, 96, QImage::Format_RGBA64);
    for (int y = 0; y < img16.height(); ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img16.scanLine(y));
        for (int x = 0; x < img16.width(); ++x) {
            const quint16 r = static_cast<quint16>((x * 521 + y * 131) & 0xFFFF);
            const quint16 g = static_cast<quint16>((x * 257 + y * 677 + 1023) & 0xFFFF);
            const quint16 b = static_cast<quint16>((x * 911 + y * 37 + 4095) & 0xFFFF);
            const quint16 a = (x < 12 && y < 12)
                ? quint16(0)
                : ((x < 24) ? static_cast<quint16>(x * 2048) : quint16(65535));
            row[x] = QRgba64::fromRgba64(r, g, b, a);
        }
    }
    img16.setColorSpace(p3Space);

    QByteArray jxl16;
    QCOMPARE(JxlLosslessCodec::encodeLosslessJxl(img16, jxl16, {}, &err), JxlCodecStatus::Ok);
    QImage decoded16;
    QCOMPARE(JxlLosslessCodec::decodeJxlToRgba(jxl16, decoded16, &err), JxlCodecStatus::Ok);
    assertImagesBitExact(img16, decoded16);
    QCOMPARE(decoded16.colorSpace().iccProfile(), expectedIcc);
}

void JxlLosslessRoundtripTest::pngFallbackAndDiskWriteFailureLeaveZeroOrphanFiles() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QImage sample = makeSyntheticWindowWithShadowRgba8(96, 72);

    // 1. Explicit PNG archive mode writes atomic .png with exact SHA-256.
    const auto pngRes = JxlLosslessCodec::writeArchiveAtomically(
        sample, tempDir.filePath(QStringLiteral("explicit_png")),
        ScreenshotArchiveFormat::Png);
    QVERIFY2(pngRes.ok(), qPrintable(pngRes.error));
    QCOMPARE(pngRes.actualFormat, ScreenshotArchiveFormat::Png);
    QVERIFY(!pngRes.fellBackToPng);
    QVERIFY(pngRes.finalPath.endsWith(QStringLiteral(".png")));
    QFile f(pngRes.finalPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray rawOnDisk = f.readAll();
    QCOMPARE(rawOnDisk.size(), pngRes.fileSize);
    QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(rawOnDisk, QCryptographicHash::Sha256).toHex()),
             pngRes.sha256Hex);

    // 2. Negative FM-05a: Null input image rejected cleanly with zero disk artifacts.
    const auto nullRes = JxlLosslessCodec::writeArchiveAtomically(
        QImage(), tempDir.filePath(QStringLiteral("should_not_exist")));
    QCOMPARE(nullRes.status, JxlCodecStatus::InvalidInput);
    QVERIFY(!QFileInfo::exists(tempDir.filePath(QStringLiteral("should_not_exist.jxl"))));
    QVERIFY(!QFileInfo::exists(tempDir.filePath(QStringLiteral("should_not_exist.png"))));

    // 3. Negative FM-05b: Unwritable target directory (parent blocked by regular file)
    // fails atomically via QSaveFile and leaves zero orphan/temp files.
    QTemporaryDir blockedDir;
    QVERIFY(blockedDir.isValid());
    const QString blockerFile = blockedDir.filePath(QStringLiteral("file_blocker"));
    {
        QFile bf(blockerFile);
        QVERIFY(bf.open(QIODevice::WriteOnly));
        bf.write("blocker");
    }
    const auto ioFailRes = JxlLosslessCodec::writeArchiveAtomically(
        sample, blockerFile + QStringLiteral("/nested/shot_fail"),
        ScreenshotArchiveFormat::Png);
    QCOMPARE(ioFailRes.status, JxlCodecStatus::IoFailed);
    QCOMPARE(QDir(blockedDir.path()).entryList(QDir::Files | QDir::Hidden).size(), 1);

    // 4. Negative: Corrupted bytes fail decoding explicitly without crashing.
    QImage badOut;
    const QByteArray corruptBytes("NOT_A_VALID_JXL_OR_PNG_STREAM_1234567890");
    QCOMPARE(JxlLosslessCodec::decodePngToRgba(corruptBytes, badOut),
             JxlCodecStatus::DecodeFailed);
    if (JxlLosslessCodec::isJxlEncoderAvailable()) {
        QCOMPARE(JxlLosslessCodec::decodeJxlToRgba(corruptBytes, badOut),
                 JxlCodecStatus::DecodeFailed);
    }
}

void JxlLosslessRoundtripTest::benchmarkLosslessJxlVsPngCompressionAndLatency() {
    const QImage hdShot = makeSyntheticWindowWithShadowRgba8(1920, 1080);

    QByteArray pngBytes;
    QElapsedTimer timer;
    timer.start();
    QCOMPARE(JxlLosslessCodec::encodeLosslessPng(hdShot, pngBytes, 50), JxlCodecStatus::Ok);
    const double pngEncodeMs = timer.nsecsElapsed() / 1.0e6;

    if (!JxlLosslessCodec::isJxlEncoderAvailable()) {
        qInfo().noquote() << QStringLiteral("[ScreenshotCodecBench] 1920x1080 RGBA8888 PNG=%1 KiB (%2 ms), JXL=disabled")
                                 .arg(pngBytes.size() / 1024.0, 0, 'f', 1)
                                 .arg(pngEncodeMs, 0, 'f', 2);
        return;
    }

    QByteArray jxlBytes;
    JxlEncodeOptions opts;
    opts.effort = 4;
    opts.keepInvisibleRgb = true;
    timer.restart();
    QCOMPARE(JxlLosslessCodec::encodeLosslessJxl(hdShot, jxlBytes, opts), JxlCodecStatus::Ok);
    const double jxlEncodeMs = timer.nsecsElapsed() / 1.0e6;

    QImage decoded;
    timer.restart();
    QCOMPARE(JxlLosslessCodec::decodeJxlToRgba(jxlBytes, decoded), JxlCodecStatus::Ok);
    const double jxlDecodeMs = timer.nsecsElapsed() / 1.0e6;

    assertImagesBitExact(hdShot, decoded);

    const double savingsPct = (1.0 - double(jxlBytes.size()) / double(pngBytes.size())) * 100.0;
    qInfo().noquote()
        << QStringLiteral("[ScreenshotCodecBench] 1920x1080 RGBA8888: PNG=%1 KiB (%2 ms) | "
                          "Modular Lossless JXL(e4)=%3 KiB (enc=%4 ms, dec=%5 ms) | Space saved=%6%")
               .arg(pngBytes.size() / 1024.0, 0, 'f', 1)
               .arg(pngEncodeMs, 0, 'f', 2)
               .arg(jxlBytes.size() / 1024.0, 0, 'f', 1)
               .arg(jxlEncodeMs, 0, 'f', 2)
               .arg(jxlDecodeMs, 0, 'f', 2)
               .arg(savingsPct, 0, 'f', 1);
    QVERIFY(jxlBytes.size() < pngBytes.size());
}

// Probe P1: 1x1 & odd 333x197 geometries plus QImage::Format_ARGB32 carrying non-zero RGB
// under alpha == 0 must round-trip bit-exactly across PNG <-> Modular Lossless JXL.
void JxlLosslessRoundtripTest::oddDimensionsAndArgb32InvisibleRgbBitExactRoundtrip() {
    for (const QSize sz : {QSize(1, 1), QSize(333, 197)}) {
        QImage argb(sz, QImage::Format_ARGB32);
        for (int y = 0; y < sz.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(argb.scanLine(y));
            for (int x = 0; x < sz.width(); ++x) {
                const int a = ((x + y) % 5 == 0) ? 0 : (((x * 13 + y * 7) % 255) + 1);
                row[x] = qRgba((x * 73 + 213) & 0xFF,
                               (y * 41 + 77) & 0xFF,
                               ((x + y) * 97 + 149) & 0xFF,
                               a);
            }
        }
        const QImage expectedRgba = JxlLosslessCodec::normalizeToStraightRgba(argb);
        QVERIFY(!expectedRgba.isNull());
        QCOMPARE(qRed(argb.pixel(0, 0)), 213);
        QCOMPARE(qAlpha(argb.pixel(0, 0)), 0);
        QCOMPARE(int(expectedRgba.constScanLine(0)[0]), 213);
        QCOMPARE(int(expectedRgba.constScanLine(0)[3]), 0);

        QByteArray pngBytes;
        QCOMPARE(JxlLosslessCodec::encodeLosslessPng(argb, pngBytes, 60), JxlCodecStatus::Ok);
        QImage fromPng;
        QCOMPARE(JxlLosslessCodec::decodePngToRgba(pngBytes, fromPng), JxlCodecStatus::Ok);
        assertImagesBitExact(expectedRgba, fromPng);

        if (JxlLosslessCodec::isJxlEncoderAvailable()) {
            QByteArray jxlBytes;
            QCOMPARE(JxlLosslessCodec::encodeLosslessJxl(argb, jxlBytes), JxlCodecStatus::Ok);
            QImage fromJxl;
            QCOMPARE(JxlLosslessCodec::decodeJxlToRgba(jxlBytes, fromJxl), JxlCodecStatus::Ok);
            assertImagesBitExact(expectedRgba, fromJxl);
        }
    }
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(JxlLosslessRoundtrip, JxlLosslessRoundtripTest)
#include "JxlLosslessRoundtripTest.moc"
