#include "janus/base/SimdDispatch.h"
#include "janus/base/ParallelStrips.h"
#include "janus/core/IImagePyramid.h"
#include "janus/core/ImageFilterSimd.h"
#include "janus/core/Precision.h"
#include "janus/imgkernel/Resample.h"
#include "janus/imgkernel/Warp.h"

#include <QImage>
#include <QtGui/qrgbafloat.h>
#include <QtTest/QtTest>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

using janus::base::ScopedSimdIsaOverride;
using janus::base::SimdIsa;

namespace {

std::vector<SimdIsa> supportedNonScalarTiers() {
    std::vector<SimdIsa> tiers;
    for (SimdIsa candidate : {SimdIsa::Sse42, SimdIsa::Avx2Fma, SimdIsa::Neon}) {
        if (janus::base::isSimdIsaSupported(candidate)) {
            tiers.push_back(candidate);
        }
    }
    return tiers;
}

bool equalBytes(const QImage& a, const QImage& b) {
    if (a.isNull() || b.isNull() || a.size() != b.size() || a.format() != b.format()) return false;
    const size_t rowBytes = size_t(a.width()) * size_t(a.depth()) / 8u;
    for (int y = 0; y < a.height(); ++y) {
        if (std::memcmp(a.constScanLine(y), b.constScanLine(y), rowBytes) != 0) return false;
    }
    return true;
}

}  // namespace

class SimdDispatchTest : public QObject {
    Q_OBJECT

private slots:
    void hardwareDetectionAndNameContract() {
        const SimdIsa hw = janus::base::hardwareSimdIsa();
        QVERIFY(janus::base::isSimdIsaSupported(SimdIsa::Scalar));
        QVERIFY(janus::base::isSimdIsaSupported(hw));
        QVERIFY(std::strlen(janus::base::simdIsaName(hw)) > 0);
#if defined(__aarch64__) || defined(_M_ARM64)
        QCOMPARE(hw, SimdIsa::Neon);
        QVERIFY(!janus::base::isSimdIsaSupported(SimdIsa::Sse42));
        QVERIFY(!janus::base::isSimdIsaSupported(SimdIsa::Avx2Fma));
#elif defined(__x86_64__) || defined(_M_X64)
        QVERIFY(!janus::base::isSimdIsaSupported(SimdIsa::Neon));
        if (hw == SimdIsa::Avx2Fma) {
            QVERIFY(janus::base::isSimdIsaSupported(SimdIsa::Sse42));
        }
#endif
    }

    // FM-01: AVX2 hardware bits without OSXSAVE or XCR0[YMM] must never select Avx2Fma.
    void xsaveGateRejectsAvx2WhenYmmStateDisabled() {
        constexpr std::uint32_t kFma     = 1u << 12;
        constexpr std::uint32_t kSse41   = 1u << 19;
        constexpr std::uint32_t kSse42   = 1u << 20;
        constexpr std::uint32_t kOsxsave = 1u << 27;
        constexpr std::uint32_t kAvx     = 1u << 28;
        constexpr std::uint32_t kAvx2    = 1u << 5;

        const std::uint32_t fullEcx = kFma | kSse41 | kSse42 | kOsxsave | kAvx;

        // Happy path: maxLeaf >= 7, OSXSAVE=1, XCR0 has XMM(bit 1) + YMM(bit 2) == 0x6.
        QCOMPARE(janus::base::resolveX86SimdIsaFromCpuid(7u, fullEcx, kAvx2, 0x6ULL), SimdIsa::Avx2Fma);

        // Negative 1: OS disabled YMM context save (XCR0 = 0x2, SSE only) -> falls back to Sse42.
        QCOMPARE(janus::base::resolveX86SimdIsaFromCpuid(7u, fullEcx, kAvx2, 0x2ULL), SimdIsa::Sse42);

        // Negative 2: OSXSAVE bit 27 cleared -> falls back to Sse42 even if XCR0 looks valid.
        QCOMPARE(janus::base::resolveX86SimdIsaFromCpuid(7u, fullEcx & ~kOsxsave, kAvx2, 0x6ULL), SimdIsa::Sse42);

        // Negative 3: FMA missing -> falls back to Sse42.
        QCOMPARE(janus::base::resolveX86SimdIsaFromCpuid(7u, fullEcx & ~kFma, kAvx2, 0x6ULL), SimdIsa::Sse42);

        // Negative 4: CPUID max leaf < 7 -> falls back to Sse42.
        QCOMPARE(janus::base::resolveX86SimdIsaFromCpuid(6u, fullEcx, kAvx2, 0x6ULL), SimdIsa::Sse42);

        // Negative 5: SSE4.2 missing -> falls back to Scalar.
        QCOMPARE(janus::base::resolveX86SimdIsaFromCpuid(7u, fullEcx & ~kSse42, kAvx2, 0x6ULL), SimdIsa::Scalar);
        QCOMPARE(janus::base::resolveX86SimdIsaFromCpuid(0u, fullEcx, kAvx2, 0x6ULL), SimdIsa::Scalar);
    }

    // FM-02: Unknown or unsupported JANUS_FORCE_SIMD_ISA values clamp safely to hardwareSimdIsa.
    void invalidOrUnsupportedForceEnvClampsSafely() {
        bool clamped = false;
        QCOMPARE(janus::base::resolveSimdIsaFromEnv(nullptr, SimdIsa::Avx2Fma, &clamped), SimdIsa::Avx2Fma);
        QVERIFY(!clamped);
        QCOMPARE(janus::base::resolveSimdIsaFromEnv("", SimdIsa::Neon, &clamped), SimdIsa::Neon);
        QVERIFY(!clamped);
        QCOMPARE(janus::base::resolveSimdIsaFromEnv("AUTO", SimdIsa::Avx2Fma, &clamped), SimdIsa::Avx2Fma);
        QVERIFY(!clamped);

        // Valid downgrades:
        QCOMPARE(janus::base::resolveSimdIsaFromEnv("scalar", SimdIsa::Avx2Fma, &clamped), SimdIsa::Scalar);
        QVERIFY(!clamped);
        QCOMPARE(janus::base::resolveSimdIsaFromEnv("sse42", SimdIsa::Avx2Fma, &clamped), SimdIsa::Sse42);
        QVERIFY(!clamped);

        // Unsupported cross-architecture requests must clamp:
        QCOMPARE(janus::base::resolveSimdIsaFromEnv("neon", SimdIsa::Avx2Fma, &clamped), SimdIsa::Avx2Fma);
        QVERIFY(clamped);
        QCOMPARE(janus::base::resolveSimdIsaFromEnv("avx2", SimdIsa::Neon, &clamped), SimdIsa::Neon);
        QVERIFY(clamped);
        QCOMPARE(janus::base::resolveSimdIsaFromEnv("avx2", SimdIsa::Sse42, &clamped), SimdIsa::Sse42);
        QVERIFY(clamped);

        // Garbage string must clamp:
        QCOMPARE(janus::base::resolveSimdIsaFromEnv("avx9999-turbo", SimdIsa::Avx2Fma, &clamped), SimdIsa::Avx2Fma);
        QVERIFY(clamped);

        // Runtime test-override hook also clamps unsupported ISA safely:
        const SimdIsa hw = janus::base::hardwareSimdIsa();
        const SimdIsa unsupported = (hw == SimdIsa::Neon) ? SimdIsa::Avx2Fma : SimdIsa::Neon;
        {
            ScopedSimdIsaOverride guard(unsupported);
            QCOMPARE(janus::base::activeSimdIsa(), hw);
        }
        QCOMPARE(janus::base::activeSimdIsa(), hw);
    }

    // FM-03: Odd widths, custom padded bytesPerLine, and exact 0-ULP parity with Scalar.
    void oddWidthsAndCustomStridesMatchScalarBitExact() {
        const auto tiers = supportedNonScalarTiers();
        QVERIFY(!tiers.empty());

        for (int w : {1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 65}) {
            const int padBytes = 12;
            const int stride8  = w * 4 + padBytes;
            const int stride16 = w * 8 + padBytes;

            std::vector<uchar> srcBuf8(size_t(stride8) * 2, 0xCD);
            std::vector<uchar> srcBuf16(size_t(stride16) * 2, 0xCD);
            QImage src8(srcBuf8.data(), w, 2, stride8, QImage::Format_ARGB32);
            QImage src16(srcBuf16.data(), w, 2, stride16, QImage::Format_RGBA64);

            for (int x = 0; x < w; ++x) {
                reinterpret_cast<QRgb*>(src8.scanLine(1))[x] =
                    qRgba((x * 37 + 11) & 0xFF, (x * 73 + 5) & 0xFF, (x * 19 + 200) & 0xFF, (x * 53 + 1) & 0xFF);
                reinterpret_cast<QRgba64*>(src16.scanLine(1))[x] =
                    qRgba64(quint16(x * 1009 + 3), quint16(65535 - x * 733),
                            quint16((x * 4099) & 0xFFFF), quint16((x * 8191 + 17) & 0xFFFF));
            }

            std::vector<float> refNorm8(size_t(w) * 4), simdNorm8(size_t(w) * 4);
            std::vector<float> refNorm16(size_t(w) * 4), simdNorm16(size_t(w) * 4);
            std::vector<int>   refCode8(size_t(w) * 4), simdCode8(size_t(w) * 4);
            std::vector<int>   refCode16(size_t(w) * 4), simdCode16(size_t(w) * 4);

            std::vector<uchar> refOutBuf8(size_t(stride8) * 2, 0xAB);
            std::vector<uchar> refOutBuf16(size_t(stride16) * 2, 0xAB);
            QImage refOut8(refOutBuf8.data(), w, 2, stride8, QImage::Format_ARGB32);
            QImage refOut16(refOutBuf16.data(), w, 2, stride16, QImage::Format_RGBA64);

            {
                ScopedSimdIsaOverride scalar(SimdIsa::Scalar);
                janus::core::readNormalizedRow(src8, 1, refNorm8.data());
                janus::core::readNormalizedRow(src16, 1, refNorm16.data());
                janus::core::writeNormalizedRow(refOut8, 0, refNorm8.data());
                janus::core::writeNormalizedRow(refOut16, 0, refNorm16.data());
                janus::core::readCodeValueRow(src8, 1, refCode8.data());
                janus::core::readCodeValueRow(src16, 1, refCode16.data());
            }

            for (SimdIsa tier : tiers) {
                std::vector<uchar> outBuf8(size_t(stride8) * 2, 0xAB);
                std::vector<uchar> outBuf16(size_t(stride16) * 2, 0xAB);
                QImage out8(outBuf8.data(), w, 2, stride8, QImage::Format_ARGB32);
                QImage out16(outBuf16.data(), w, 2, stride16, QImage::Format_RGBA64);

                ScopedSimdIsaOverride simd(tier);
                janus::core::readNormalizedRow(src8, 1, simdNorm8.data());
                janus::core::readNormalizedRow(src16, 1, simdNorm16.data());
                QCOMPARE(std::memcmp(simdNorm8.data(), refNorm8.data(), refNorm8.size() * sizeof(float)), 0);
                QCOMPARE(std::memcmp(simdNorm16.data(), refNorm16.data(), refNorm16.size() * sizeof(float)), 0);

                janus::core::writeNormalizedRow(out8, 0, simdNorm8.data());
                janus::core::writeNormalizedRow(out16, 0, simdNorm16.data());
                // Comparing full padded buffer also proves stride sentinel bytes (0xAB) were untouched!
                QCOMPARE(outBuf8, refOutBuf8);
                QCOMPARE(outBuf16, refOutBuf16);

                janus::core::readCodeValueRow(src8, 1, simdCode8.data());
                janus::core::readCodeValueRow(src16, 1, simdCode16.data());
                QCOMPARE(simdCode8, refCode8);
                QCOMPARE(simdCode16, refCode16);
            }
        }
    }

    // FM-04: NaN, -0.0f, -Inf, +Inf, and exhaustive 0..65535 code-value division by 257.
    void normalizedRowClampsNanAndInfinitiesAndExhaustiveCodeValues() {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float inf  = std::numeric_limits<float>::infinity();
        const float edgeInputs[] = {
            qnan, -inf, +inf, -0.0f, -1.0f, 2.0f, 0.5f, 1.0f / 255.0f,
            32767.5f / 65535.0f, 32768.0f / 65535.0f, -qnan, 0.0f,
            0.25f, 0.75f, 1.0f, -0.0001f, 1.0001f, qnan, +inf, -inf
        };
        constexpr int pxCount = int(sizeof(edgeInputs) / (4 * sizeof(float)));

        QImage ref8(pxCount, 1, QImage::Format_ARGB32);
        QImage ref16(pxCount, 1, QImage::Format_RGBA64);
        {
            ScopedSimdIsaOverride scalar(SimdIsa::Scalar);
            janus::core::writeNormalizedRow(ref8, 0, edgeInputs);
            janus::core::writeNormalizedRow(ref16, 0, edgeInputs);
        }

        // Exhaustive [-16, 65551] code-value write test (covers every single uint16 value + out-of-bounds).
        constexpr int totalCodes = 65568;
        constexpr int codePixels = totalCodes / 4;
        std::vector<int> allCodes(totalCodes);
        for (int i = 0; i < totalCodes; ++i) allCodes[size_t(i)] = i - 16;

        QImage refCodeOut8(codePixels, 1, QImage::Format_ARGB32);
        QImage refCodeOut16(codePixels, 1, QImage::Format_RGBA64);
        {
            ScopedSimdIsaOverride scalar(SimdIsa::Scalar);
            janus::core::writeCodeValueRow(refCodeOut8, 0, allCodes.data());
            janus::core::writeCodeValueRow(refCodeOut16, 0, allCodes.data());
        }

        for (SimdIsa tier : supportedNonScalarTiers()) {
            ScopedSimdIsaOverride simd(tier);
            QImage out8(pxCount, 1, QImage::Format_ARGB32);
            QImage out16(pxCount, 1, QImage::Format_RGBA64);
            janus::core::writeNormalizedRow(out8, 0, edgeInputs);
            janus::core::writeNormalizedRow(out16, 0, edgeInputs);
            QVERIFY(equalBytes(out8, ref8));
            QVERIFY(equalBytes(out16, ref16));

            QImage codeOut8(codePixels, 1, QImage::Format_ARGB32);
            QImage codeOut16(codePixels, 1, QImage::Format_RGBA64);
            janus::core::writeCodeValueRow(codeOut8, 0, allCodes.data());
            janus::core::writeCodeValueRow(codeOut16, 0, allCodes.data());
            QVERIFY(equalBytes(codeOut8, refCodeOut8));
            QVERIFY(equalBytes(codeOut16, refCodeOut16));
        }
    }

    void alphaScanBoundaryParityAcrossSimdTiers() {
        for (int w : {1, 3, 4, 7, 8, 9, 16, 31, 32, 33}) {
            QImage img8(w, 2, QImage::Format_ARGB32);
            img8.fill(qRgba(10, 20, 30, 255));
            QImage img64(w, 2, QImage::Format_RGBA64);
            // 65407 is the lowest 16-bit alpha whose alpha8() == 255!
            for (int y = 0; y < 2; ++y) {
                auto* r = reinterpret_cast<QRgba64*>(img64.scanLine(y));
                for (int x = 0; x < w; ++x) r[x] = qRgba64(100, 200, 300, 65407);
            }
            QImage imgA8(w, 2, QImage::Format_Alpha8);
            imgA8.fill(255);

            for (SimdIsa tier : supportedNonScalarTiers()) {
                ScopedSimdIsaOverride simd(tier);
                QVERIFY(!janus::core::imageHasNonOpaqueAlpha(img8));
                QVERIFY(!janus::core::imageHasNonOpaqueAlpha(img64));
                QVERIFY(!janus::core::imageHasNonOpaqueAlpha(imgA8));
            }

            // Flip just the last pixel on row 1 below opaque threshold (254 / 65406):
            reinterpret_cast<QRgb*>(img8.scanLine(1))[w - 1] = qRgba(10, 20, 30, 254);
            reinterpret_cast<QRgba64*>(img64.scanLine(1))[w - 1] = qRgba64(100, 200, 300, 65406);
            imgA8.scanLine(1)[w - 1] = 254;

            for (SimdIsa tier : supportedNonScalarTiers()) {
                ScopedSimdIsaOverride simd(tier);
                QVERIFY(janus::core::imageHasNonOpaqueAlpha(img8));
                QVERIFY(janus::core::imageHasNonOpaqueAlpha(img64));
                QVERIFY(janus::core::imageHasNonOpaqueAlpha(imgA8));
            }
        }
    }

    void pyramidAreaRegionMatchesScalarBitExactAcrossAllTiers() {
        QImage base(73, 47, QImage::Format_RGBA64);
        for (int y = 0; y < base.height(); ++y) {
            auto* row = reinterpret_cast<QRgba64*>(base.scanLine(y));
            for (int x = 0; x < base.width(); ++x) {
                const quint16 alphas[] = {0, 1, 257, 4099, 32768, 65406, 65535};
                row[x] = qRgba64(quint16(x * 2331 + y * 719),
                                 quint16(x * 919 + y * 3557),
                                 quint16(x * 7919 + y * 331),
                                 alphas[(x + y) % 7]);
            }
        }

        const QImage::Format formats[] = {
            QImage::Format_ARGB32,
            QImage::Format_RGB32,
            QImage::Format_RGBA8888,
            QImage::Format_RGBX8888,
            QImage::Format_RGBA64,
            QImage::Format_RGBX64,
            QImage::Format_RGBA32FPx4,
            QImage::Format_RGBA32FPx4_Premultiplied,
        };

        for (QImage::Format fmt : formats) {
            const QImage src = base.convertToFormat(fmt);
            const auto pyr = janus::core::makeMemoryPyramid(src);
            QVERIFY(pyr);

            for (int level = 1; level < pyr->levelSizes().size(); ++level) {
                const QRect region(QPoint(0, 0), pyr->levelSizes()[level]);
                QImage ref;
                {
                    ScopedSimdIsaOverride scalar(SimdIsa::Scalar);
                    ref = pyr->readRegion(level, region);
                }
                QVERIFY(!ref.isNull());
                for (SimdIsa tier : supportedNonScalarTiers()) {
                    ScopedSimdIsaOverride simd(tier);
                    const QImage actual = pyr->readRegion(level, region);
                    QVERIFY2(equalBytes(actual, ref),
                             qPrintable(QStringLiteral("format=%1 level=%2 isa=%3")
                                            .arg(int(fmt)).arg(level)
                                            .arg(QString::fromLatin1(janus::base::simdIsaName(tier)))));
                }
            }
        }

        // Non-finite float32 rejection parity:
        QImage badFp(8, 8, QImage::Format_RGBA32FPx4);
        badFp.fill(Qt::white);
        reinterpret_cast<QRgbaFloat32*>(badFp.scanLine(3))[5] = {
            std::numeric_limits<float>::quiet_NaN(), 0.5f, 0.5f, 1.0f
        };
        const auto badPyr = janus::core::makeMemoryPyramid(badFp);
        for (SimdIsa tier : supportedNonScalarTiers()) {
            ScopedSimdIsaOverride simd(tier);
            QVERIFY(badPyr->readRegion(1, QRect(0, 0, 4, 4)).isNull());
        }
    }

    void imgkernelResampleAndWarpMatchScalarBitExactAcrossAllTiers() {
        QImage src8(67, 43, QImage::Format_ARGB32_Premultiplied);
        QImage src16(67, 43, QImage::Format_RGBA64_Premultiplied);
        QImage rot8(53, 37, QImage::Format_ARGB32);
        QImage rot16(53, 37, QImage::Format_RGBA64);

        for (int y = 0; y < 43; ++y) {
            auto* r8  = reinterpret_cast<QRgb*>(src8.scanLine(y));
            auto* r16 = reinterpret_cast<QRgba64*>(src16.scanLine(y));
            for (int x = 0; x < 67; ++x) {
                const int a8 = 128 + ((x * 13 + y * 7) & 127);
                r8[x] = qRgba(((x * 29 + y * 11) & 127), ((x * 17 + y * 23) & 127), ((x * 31 + y * 5) & 127), a8);
                r16[x] = qRgba64(quint16(x * 733 + y * 509), quint16(x * 419 + y * 811),
                                 quint16(x * 997 + y * 131), quint16(65535));
            }
        }
        for (int y = 0; y < 37; ++y) {
            auto* r8  = reinterpret_cast<QRgb*>(rot8.scanLine(y));
            auto* r16 = reinterpret_cast<QRgba64*>(rot16.scanLine(y));
            for (int x = 0; x < 53; ++x) {
                r8[x]  = qRgba((x * 41 + y * 19) & 0xFF, (x * 13 + y * 59) & 0xFF, (x * 97 + y * 3) & 0xFF, 255);
                r16[x] = qRgba64(quint16(x * 1201 + y * 307), quint16(65535 - x * 809),
                                 quint16(x * 613 + y * 977), quint16(65535));
            }
        }

        for (auto kernel : {janus::imgkernel::Kernel::Bilinear,
                            janus::imgkernel::Kernel::Bicubic,
                            janus::imgkernel::Kernel::Lanczos4}) {
            for (const QSize& dst : {QSize(29, 19), QSize(91, 61)}) {
                QImage ref8, ref16;
                {
                    ScopedSimdIsaOverride scalar(SimdIsa::Scalar);
                    ref8  = janus::imgkernel::resample(src8, dst, kernel, 2);
                    ref16 = janus::imgkernel::resample(src16, dst, kernel, 2);
                }
                for (SimdIsa tier : supportedNonScalarTiers()) {
                    ScopedSimdIsaOverride simd(tier);
                    QVERIFY(equalBytes(janus::imgkernel::resample(src8, dst, kernel, 2), ref8));
                    QVERIFY(equalBytes(janus::imgkernel::resample(src16, dst, kernel, 2), ref16));
                }
            }
        }

        const QPointF center(rot8.width() / 2.0, rot8.height() / 2.0);
        const QSize rotSize(65, 65);
        const QPointF shift(6.0, 14.0);
        QImage refRot8, refRot16;
        {
            ScopedSimdIsaOverride scalar(SimdIsa::Scalar);
            refRot8  = janus::imgkernel::rotateLanczos(rot8, 37.5, rotSize, center, shift, 2);
            refRot16 = janus::imgkernel::rotateLanczos(rot16, 37.5, rotSize, center, shift, 2);
        }
        for (SimdIsa tier : supportedNonScalarTiers()) {
            ScopedSimdIsaOverride simd(tier);
            QVERIFY(equalBytes(janus::imgkernel::rotateLanczos(rot8, 37.5, rotSize, center, shift, 2), refRot8));
            QVERIFY(equalBytes(janus::imgkernel::rotateLanczos(rot16, 37.5, rotSize, center, shift, 2), refRot16));
        }
    }

    void boxBlurAndTrilinearLut3DMatchScalarAcrossAllTiers() {
        QImage src8(59, 37, QImage::Format_ARGB32);
        QImage src16(59, 37, QImage::Format_RGBA64);
        for (int y = 0; y < 37; ++y) {
            auto* r8  = reinterpret_cast<QRgb*>(src8.scanLine(y));
            auto* r16 = reinterpret_cast<QRgba64*>(src16.scanLine(y));
            for (int x = 0; x < 59; ++x) {
                r8[x]  = qRgba((x * 53 + y * 17) & 0xFF, (x * 19 + y * 71) & 0xFF, (x * 97 + y * 7) & 0xFF, 211);
                r16[x] = qRgba64(quint16(x * 1103 + y * 617), quint16(65535 - x * 907),
                                 quint16(x * 503 + y * 1301), quint16(54321));
            }
        }

        for (int radius : {1, 2, 7, 13}) {
            QImage refBlur8, refBlur16;
            {
                ScopedSimdIsaOverride scalar(SimdIsa::Scalar);
                refBlur8  = janus::core::boxBlurRgb3Pass(src8, radius);
                refBlur16 = janus::core::boxBlurRgb3Pass(src16, radius);
            }
            for (SimdIsa tier : supportedNonScalarTiers()) {
                ScopedSimdIsaOverride simd(tier);
                // 100% integer bit-exact reciprocal division!
                QVERIFY(equalBytes(janus::core::boxBlurRgb3Pass(src8, radius), refBlur8));
                QVERIFY(equalBytes(janus::core::boxBlurRgb3Pass(src16, radius), refBlur16));
            }
        }

        // 3D LUT trilinear parity across Scalar & SIMD tiers (size = 5):
        constexpr int lutSize = 5;
        std::vector<float> nodes(size_t(lutSize * lutSize * lutSize) * 4u, 0.0f);
        for (int b = 0; b < lutSize; ++b) {
            for (int g = 0; g < lutSize; ++g) {
                for (int r = 0; r < lutSize; ++r) {
                    float* n = nodes.data() + ((b * lutSize + g) * lutSize + r) * 4;
                    n[0] = 1.0f - float(r) / float(lutSize - 1);
                    n[1] = float(g) * float(g) / float((lutSize - 1) * (lutSize - 1));
                    n[2] = 0.5f * (float(b) / float(lutSize - 1));
                }
            }
        }
        std::vector<float> refRow(59 * 4), simdRow(59 * 4);
        {
            ScopedSimdIsaOverride scalar(SimdIsa::Scalar);
            janus::core::readNormalizedRow(src16, 11, refRow.data());
            janus::core::applyTrilinearLut3DRow(nodes.data(), lutSize, 0.75f, refRow.data(), 59);
        }
        for (SimdIsa tier : supportedNonScalarTiers()) {
            ScopedSimdIsaOverride simd(tier);
            janus::core::readNormalizedRow(src16, 11, simdRow.data());
            janus::core::applyTrilinearLut3DRow(nodes.data(), lutSize, 0.75f, simdRow.data(), 59);
            for (int i = 0; i < 59 * 4; ++i) {
                QVERIFY(std::fabs(simdRow[size_t(i)] - refRow[size_t(i)]) <= 1e-6f);
            }
        }
    }

    // FM-03: Zero/negative rows, 1-row boundary, 3-level nested reentrancy, and work-stealing coverage.
    void parallelForStripsHandlesBoundariesAndNestedReentrancy() {
        std::atomic<int> zeroHits{0};
        janus::base::parallelForStrips(0, 8, [&](int, int) noexcept { zeroHits.fetch_add(1); });
        janus::base::parallelForStrips(-5, 8, [&](int, int) noexcept { zeroHits.fetch_add(1); });
        QCOMPARE(zeroHits.load(), 0);

        int singleHit = 0;
        janus::base::parallelForStrips(1, 8, [&](int b, int e) noexcept {
            if (b == 0 && e == 1) ++singleHit;
        });
        QCOMPARE(singleHit, 1);

        constexpr int kOuter = 513;
        constexpr int kMid   = 11;
        constexpr int kInner = 7;
        std::vector<std::atomic<int>> visits(kOuter);
        for (auto& v : visits) v.store(0, std::memory_order_relaxed);

        janus::base::parallelForStrips(kOuter, 16, [&](int y0, int y1) noexcept {
            for (int y = y0; y < y1; ++y) {
                janus::base::parallelForStrips(kMid, 8, [&](int m0, int m1) noexcept {
                    for (int m = m0; m < m1; ++m) {
                        (void)m;
                        janus::base::parallelForStrips(kInner, 4, [&](int i0, int i1) noexcept {
                            visits[size_t(y)].fetch_add(i1 - i0, std::memory_order_relaxed);
                        }, 1);
                    }
                }, 1);
            }
        }, 4);

        for (int y = 0; y < kOuter; ++y) {
            QCOMPARE(visits[size_t(y)].load(), kMid * kInner);
        }
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(SimdDispatch, SimdDispatchTest)
#include "SimdDispatchTest.moc"
