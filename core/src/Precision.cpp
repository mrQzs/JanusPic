#include "janus/core/Precision.h"
#include "CoreSimd.h"
#include "janus/base/SimdDispatch.h"

#include <QFloat16>
#include <QRgb>
#include <QRgba64>
#include <QSysInfo>

#include <cmath>
#include <cstring>

namespace janus::core {

namespace {
inline float clamp01(float v) {
    // !(v >= 0):NaN 与负值统一归 0(NaN 一切比较为 false,不能只写 v < 0)。
    if (!(v >= 0.0f)) return 0.0f;
    return v > 1.0f ? 1.0f : v;
}

inline int clampCode(int c) {
    return c < 0 ? 0 : (c > 65535 ? 65535 : c);
}

// Matches SIMD cvttps(v * scale + 0.5f) / vcvtq_u32_f32(v * scale + 0.5f) across all compilers,
// avoiding Linux ARM64 GCC qRound(float) -> __builtin_roundf 1-LSB divergence at binade edges.
inline int roundNonNegativeF32(float scaledNonNegative) noexcept {
    return static_cast<int>(scaledNonNegative + 0.5f);
}

inline int roundNonNegativeF64(double scaledNonNegative) noexcept {
    return static_cast<int>(scaledNonNegative + 0.5);
}
}  // namespace

namespace simd {

void readNormalizedRowArgb32(const std::uint32_t* src, int width, float* dstRgba) noexcept {
    if (width <= 0) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::readNormalizedRowArgb32(src, width, dstRgba);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::readNormalizedRowArgb32(src, width, dstRgba);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::readNormalizedRowArgb32(src, width, dstRgba);
        return;
#endif
    default:
        break;
    }
    const auto* row = reinterpret_cast<const QRgb*>(src);
    for (int x = 0; x < width; ++x) {
        const QRgb px = row[x];
        dstRgba[x * 4 + 0] = qRed(px)   / 255.0f;
        dstRgba[x * 4 + 1] = qGreen(px) / 255.0f;
        dstRgba[x * 4 + 2] = qBlue(px)  / 255.0f;
        dstRgba[x * 4 + 3] = qAlpha(px) / 255.0f;
    }
}

void readNormalizedRowRgba64(const std::uint16_t* srcRgba16, int width, float* dstRgba) noexcept {
    if (width <= 0) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::readNormalizedRowRgba64(srcRgba16, width, dstRgba);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::readNormalizedRowRgba64(srcRgba16, width, dstRgba);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::readNormalizedRowRgba64(srcRgba16, width, dstRgba);
        return;
#endif
    default:
        break;
    }
    const auto* row = reinterpret_cast<const QRgba64*>(srcRgba16);
    for (int x = 0; x < width; ++x) {
        const QRgba64 px = row[x];
        dstRgba[x * 4 + 0] = px.red()   / 65535.0f;
        dstRgba[x * 4 + 1] = px.green() / 65535.0f;
        dstRgba[x * 4 + 2] = px.blue()  / 65535.0f;
        dstRgba[x * 4 + 3] = px.alpha() / 65535.0f;
    }
}

void writeNormalizedRowArgb32(const float* srcRgba, int width, std::uint32_t* dst) noexcept {
    if (width <= 0) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::writeNormalizedRowArgb32(srcRgba, width, dst);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::writeNormalizedRowArgb32(srcRgba, width, dst);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::writeNormalizedRowArgb32(srcRgba, width, dst);
        return;
#endif
    default:
        break;
    }
    auto* row = reinterpret_cast<QRgb*>(dst);
    for (int x = 0; x < width; ++x) {
        row[x] = qRgba(roundNonNegativeF32(clamp01(srcRgba[x * 4 + 0]) * 255.0f),
                       roundNonNegativeF32(clamp01(srcRgba[x * 4 + 1]) * 255.0f),
                       roundNonNegativeF32(clamp01(srcRgba[x * 4 + 2]) * 255.0f),
                       roundNonNegativeF32(clamp01(srcRgba[x * 4 + 3]) * 255.0f));
    }
}

void writeNormalizedRowRgba64(const float* srcRgba, int width, std::uint16_t* dstRgba16) noexcept {
    if (width <= 0) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::writeNormalizedRowRgba64(srcRgba, width, dstRgba16);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::writeNormalizedRowRgba64(srcRgba, width, dstRgba16);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::writeNormalizedRowRgba64(srcRgba, width, dstRgba16);
        return;
#endif
    default:
        break;
    }
    auto* row = reinterpret_cast<QRgba64*>(dstRgba16);
    for (int x = 0; x < width; ++x) {
        row[x] = qRgba64(quint16(roundNonNegativeF32(clamp01(srcRgba[x * 4 + 0]) * 65535.0f)),
                         quint16(roundNonNegativeF32(clamp01(srcRgba[x * 4 + 1]) * 65535.0f)),
                         quint16(roundNonNegativeF32(clamp01(srcRgba[x * 4 + 2]) * 65535.0f)),
                         quint16(roundNonNegativeF32(clamp01(srcRgba[x * 4 + 3]) * 65535.0f)));
    }
}

void readCodeValueRowArgb32(const std::uint32_t* src, int width, int* dstRgba) noexcept {
    if (width <= 0) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::readCodeValueRowArgb32(src, width, dstRgba);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::readCodeValueRowArgb32(src, width, dstRgba);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::readCodeValueRowArgb32(src, width, dstRgba);
        return;
#endif
    default:
        break;
    }
    const auto* row = reinterpret_cast<const QRgb*>(src);
    for (int x = 0; x < width; ++x) {
        const QRgb px = row[x];
        dstRgba[x * 4 + 0] = qRed(px)   * 257;
        dstRgba[x * 4 + 1] = qGreen(px) * 257;
        dstRgba[x * 4 + 2] = qBlue(px)  * 257;
        dstRgba[x * 4 + 3] = qAlpha(px) * 257;
    }
}

void readCodeValueRowRgba64(const std::uint16_t* srcRgba16, int width, int* dstRgba) noexcept {
    if (width <= 0) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::readCodeValueRowRgba64(srcRgba16, width, dstRgba);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::readCodeValueRowRgba64(srcRgba16, width, dstRgba);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::readCodeValueRowRgba64(srcRgba16, width, dstRgba);
        return;
#endif
    default:
        break;
    }
    const auto* row = reinterpret_cast<const QRgba64*>(srcRgba16);
    for (int x = 0; x < width; ++x) {
        const QRgba64 px = row[x];
        dstRgba[x * 4 + 0] = px.red();
        dstRgba[x * 4 + 1] = px.green();
        dstRgba[x * 4 + 2] = px.blue();
        dstRgba[x * 4 + 3] = px.alpha();
    }
}

void writeCodeValueRowArgb32(const int* srcRgba, int width, std::uint32_t* dst) noexcept {
    if (width <= 0) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::writeCodeValueRowArgb32(srcRgba, width, dst);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::writeCodeValueRowArgb32(srcRgba, width, dst);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::writeCodeValueRowArgb32(srcRgba, width, dst);
        return;
#endif
    default:
        break;
    }
    auto* row = reinterpret_cast<QRgb*>(dst);
    for (int x = 0; x < width; ++x) {
        row[x] = qRgba(roundNonNegativeF64(clampCode(srcRgba[x * 4 + 0]) / 257.0),
                       roundNonNegativeF64(clampCode(srcRgba[x * 4 + 1]) / 257.0),
                       roundNonNegativeF64(clampCode(srcRgba[x * 4 + 2]) / 257.0),
                       roundNonNegativeF64(clampCode(srcRgba[x * 4 + 3]) / 257.0));
    }
}

void writeCodeValueRowRgba64(const int* srcRgba, int width, std::uint16_t* dstRgba16) noexcept {
    if (width <= 0) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::writeCodeValueRowRgba64(srcRgba, width, dstRgba16);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::writeCodeValueRowRgba64(srcRgba, width, dstRgba16);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::writeCodeValueRowRgba64(srcRgba, width, dstRgba16);
        return;
#endif
    default:
        break;
    }
    auto* row = reinterpret_cast<QRgba64*>(dstRgba16);
    for (int x = 0; x < width; ++x) {
        row[x] = qRgba64(quint16(clampCode(srcRgba[x * 4 + 0])),
                         quint16(clampCode(srcRgba[x * 4 + 1])),
                         quint16(clampCode(srcRgba[x * 4 + 2])),
                         quint16(clampCode(srcRgba[x * 4 + 3])));
    }
}

bool hasNonOpaqueAlphaArgb32(const std::uint32_t* row, int width) noexcept {
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma: return avx2::hasNonOpaqueAlphaArgb32(row, width);
    case janus::base::SimdIsa::Sse42:   return sse42::hasNonOpaqueAlphaArgb32(row, width);
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:    return neon::hasNonOpaqueAlphaArgb32(row, width);
#endif
    default: break;
    }
    int x = 0;
    for (; x + 1 < width; x += 2) {
        quint64 pair = 0;
        std::memcpy(&pair, row + x, sizeof(pair));
        if ((pair & 0xFF000000FF000000ULL) != 0xFF000000FF000000ULL) return true;
    }
    return x < width && (row[x] >> 24) != 0xFFu;
}

bool hasNonOpaqueAlphaRgba8888(const std::uint8_t* row, int width) noexcept {
    if constexpr (QSysInfo::ByteOrder == QSysInfo::LittleEndian) {
        switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
        case janus::base::SimdIsa::Avx2Fma: return avx2::hasNonOpaqueAlphaRgba8888(row, width);
        case janus::base::SimdIsa::Sse42:   return sse42::hasNonOpaqueAlphaRgba8888(row, width);
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
        case janus::base::SimdIsa::Neon:    return neon::hasNonOpaqueAlphaRgba8888(row, width);
#endif
        default: break;
        }
    }
    for (int x = 0; x < width; ++x) {
        if (row[x * 4 + 3] != 0xFFu) return true;
    }
    return false;
}

bool hasNonOpaqueAlphaRgba64(const std::uint16_t* rowRgba16, int width) noexcept {
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma: return avx2::hasNonOpaqueAlphaRgba64(rowRgba16, width);
    case janus::base::SimdIsa::Sse42:   return sse42::hasNonOpaqueAlphaRgba64(rowRgba16, width);
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:    return neon::hasNonOpaqueAlphaRgba64(rowRgba16, width);
#endif
    default: break;
    }
    const auto* line = reinterpret_cast<const QRgba64*>(rowRgba16);
    for (int x = 0; x < width; ++x) {
        if (line[x].alpha8() != 0xFFu) return true;
    }
    return false;
}

bool hasNonOpaqueAlpha8(const std::uint8_t* row, int width) noexcept {
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma: return avx2::hasNonOpaqueAlpha8(row, width);
    case janus::base::SimdIsa::Sse42:   return sse42::hasNonOpaqueAlpha8(row, width);
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:    return neon::hasNonOpaqueAlpha8(row, width);
#endif
    default: break;
    }
    for (int x = 0; x < width; ++x) {
        if (row[x] != 0xFFu) return true;
    }
    return false;
}

bool tryAreaRegionSimd(const QImage& source, QImage& output, QSize targetSize, const QRect& region,
                       const detail::AreaFootprint* columns, const std::atomic_bool* cancel, bool& okOut) noexcept {
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        return avx2::tryAreaRegion(source, output, targetSize, region, columns, cancel, okOut);
    case janus::base::SimdIsa::Sse42:
        return sse42::tryAreaRegion(source, output, targetSize, region, columns, cancel, okOut);
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        return neon::tryAreaRegion(source, output, targetSize, region, columns, cancel, okOut);
#endif
    default:
        return false;
    }
}

}  // namespace simd

bool isDeepColor(const QImage& image) {
    switch (image.format()) {
    case QImage::Format_Grayscale16:
    case QImage::Format_RGBX64:
    case QImage::Format_RGBA64:
    case QImage::Format_RGBA64_Premultiplied:
    case QImage::Format_RGBX16FPx4:
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBA16FPx4_Premultiplied:
    case QImage::Format_RGBX32FPx4:
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBA32FPx4_Premultiplied:
        return true;
    default:
        return false;
    }
}

QImage::Format workingFormatFor(const QImage& source) {
    return isDeepColor(source) ? QImage::Format_RGBA64 : QImage::Format_ARGB32;
}

QImage toWorkingFormat(const QImage& source) {
    if (source.isNull()) return source;
    const QImage::Format target = workingFormatFor(source);
    if (source.format() == target) return source;
    return source.convertToFormat(target);
}

void readNormalizedRow(const QImage& image, int y, float* rgba) {
    Q_ASSERT(y >= 0 && y < image.height());
    const int w = image.width();
    if (image.format() == QImage::Format_RGBA64) {
        simd::readNormalizedRowRgba64(reinterpret_cast<const std::uint16_t*>(image.constScanLine(y)), w, rgba);
        return;
    }
    Q_ASSERT(image.format() == QImage::Format_ARGB32);
    simd::readNormalizedRowArgb32(reinterpret_cast<const std::uint32_t*>(image.constScanLine(y)), w, rgba);
}

void writeNormalizedRow(QImage& image, int y, const float* rgba) {
    Q_ASSERT(y >= 0 && y < image.height());
    const int w = image.width();
    if (image.format() == QImage::Format_RGBA64) {
        simd::writeNormalizedRowRgba64(rgba, w, reinterpret_cast<std::uint16_t*>(image.scanLine(y)));
        return;
    }
    Q_ASSERT(image.format() == QImage::Format_ARGB32);
    simd::writeNormalizedRowArgb32(rgba, w, reinterpret_cast<std::uint32_t*>(image.scanLine(y)));
}

void readCodeValueRow(const QImage& image, int y, int* rgba) {
    Q_ASSERT(y >= 0 && y < image.height());
    const int w = image.width();
    if (image.format() == QImage::Format_RGBA64) {
        simd::readCodeValueRowRgba64(reinterpret_cast<const std::uint16_t*>(image.constScanLine(y)), w, rgba);
        return;
    }
    Q_ASSERT(image.format() == QImage::Format_ARGB32);
    simd::readCodeValueRowArgb32(reinterpret_cast<const std::uint32_t*>(image.constScanLine(y)), w, rgba);
}

void writeCodeValueRow(QImage& image, int y, const int* rgba) {
    Q_ASSERT(y >= 0 && y < image.height());
    const int w = image.width();
    if (image.format() == QImage::Format_RGBA64) {
        simd::writeCodeValueRowRgba64(rgba, w, reinterpret_cast<std::uint16_t*>(image.scanLine(y)));
        return;
    }
    Q_ASSERT(image.format() == QImage::Format_ARGB32);
    simd::writeCodeValueRowArgb32(rgba, w, reinterpret_cast<std::uint32_t*>(image.scanLine(y)));
}

bool imageHasNonOpaqueAlpha(const QImage& image) {
    if (image.isNull() || !image.hasAlphaChannel()) return false;
    const int w = image.width();
    const int h = image.height();
    if (w <= 0 || h <= 0) return false;

    switch (image.format()) {
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied: {
        for (int y = 0; y < h; ++y) {
            if (simd::hasNonOpaqueAlphaArgb32(reinterpret_cast<const std::uint32_t*>(image.constScanLine(y)), w))
                return true;
        }
        return false;
    }
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied: {
        for (int y = 0; y < h; ++y) {
            if (simd::hasNonOpaqueAlphaRgba8888(image.constScanLine(y), w))
                return true;
        }
        return false;
    }
    case QImage::Format_RGBA64:
    case QImage::Format_RGBA64_Premultiplied: {
        for (int y = 0; y < h; ++y) {
            if (simd::hasNonOpaqueAlphaRgba64(reinterpret_cast<const std::uint16_t*>(image.constScanLine(y)), w))
                return true;
        }
        return false;
    }
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBA16FPx4_Premultiplied: {
        for (int y = 0; y < h; ++y) {
            const auto* line = reinterpret_cast<const qfloat16*>(image.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                const float a = float(line[qsizetype(x) * 4 + 3]);
                if (std::isfinite(a) && (a <= 0.0f || (a < 1.0f && a * 255.0f < 254.5f)))
                    return true;
            }
        }
        return false;
    }
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBA32FPx4_Premultiplied: {
        for (int y = 0; y < h; ++y) {
            const auto* line = reinterpret_cast<const float*>(image.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                const float a = line[qsizetype(x) * 4 + 3];
                if (std::isfinite(a) && (a <= 0.0f || (a < 1.0f && a * 255.0f < 254.5f)))
                    return true;
            }
        }
        return false;
    }
    case QImage::Format_Alpha8: {
        for (int y = 0; y < h; ++y) {
            if (simd::hasNonOpaqueAlpha8(image.constScanLine(y), w))
                return true;
        }
        return false;
    }
    default: {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (image.pixelColor(x, y).alpha() != 255) return true;
            }
        }
        return false;
    }
    }
}

}  // namespace janus::core
