#include <QCoreApplication>
#include "ConvertEngine.h"
#include "janus/base/ParallelStrips.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ImageAttributes.h"
#include "janus/core/ImageFilterSimd.h"
#include "janus/core/Precision.h"   // 16f:位深分派 + 行级归一化读写

#if JANUS_CONVERT_HAS_LIBRAW

#include <libraw/libraw.h>
#include "janus/core/DecodePolicy.h"   // H5a:全尺寸冲洗前像素闸(同 512MP 口径)
#endif
#include <memory>
#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#if defined(_MSC_VER)
#define JANUS_RESTRICT __restrict
#elif defined(__GNUC__) || defined(__clang__)
#define JANUS_RESTRICT __restrict__
#else
#define JANUS_RESTRICT
#endif

namespace convert_engine {

namespace {

inline float clamp01f(float v) noexcept {
    if (!(v >= 0.0f)) return 0.0f;
    return v > 1.0f ? 1.0f : v;
}

inline float smoothstepf(float a, float invSpan, float x) noexcept {
    const float t = clamp01f((x - a) * invSpan);
    return t * t * (3.0f - 2.0f * t);
}

inline float lumaOfF(float r, float g, float b) noexcept {
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

inline float clamp01Fast(float v) noexcept {
    return std::min(std::max(v, 0.0f), 1.0f);
}

inline float smoothstepFast(float a, float invSpan, float x) noexcept {
    const float t = clamp01Fast((x - a) * invSpan);
    return t * t * (3.0f - 2.0f * t);
}

inline int plannedConvertChunks(int w, int h) noexcept {
    if (w < 1 || h < 1) return 1;
    // Nested inside a background decode permit: honor nestedWorkerLimit() (<= 4);
    // standalone foreground develop: size to physical cores (~8-10) so all per-thread
    // strip scratch buffers fit simultaneously inside L3 cache without DRAM thrashing.
    const int ideal = std::max(1, QThread::idealThreadCount());
    const int fgCores = std::clamp((ideal >= 16) ? (ideal / 2) : (ideal - 1), 1, 12);
    const int hw = janus::base::currentThreadOwnsHeavyWorkPermit()
        ? std::clamp(janus::base::nestedWorkerLimit(), 1, 64)
        : fgCores;
    if (hw <= 1 || qint64(w) * h < (qint64(1) << 18)) return 1;
    return std::clamp(std::min(hw, std::max(w, h) / 16), 1, hw);
}

template <typename Fn>
void parallelBands(int total, int chunks, Fn&& fn) noexcept {
    janus::base::parallelForStrips(total, chunks, std::forward<Fn>(fn), 16);
}

// 位深分派:统一委托 janus::core::boxBlurRgb3Pass(行主序条带并行 + 精确倒数无除法 SIMD,
// 与原逐行/逐列整数实现 100% 逐位一致)。
QImage blurFor(const QImage& src, int radius) {
    return janus::core::boxBlurRgb3Pass(
        janus::core::isDeepColor(src) ? src : src.convertToFormat(QImage::Format_ARGB32),
        radius);
}

// USM：out = base + (base − blur(base, radius)) × amount。amount 可负（柔化）。
// 16f/H2: 8/16 共用同一 float 核，主线程先 detach 指针后行块并行。
void unsharpInPlace(QImage& base, int radius, double amount) {
    if (radius < 1 || qFuzzyIsNull(amount)) return;
    const QImage blurred = blurFor(base, radius);
    const int w = base.width(), h = base.height();
    const bool deep = (base.format() == QImage::Format_RGBA64);
    uchar* dstBase = base.bits();
    const uchar* blurBase = blurred.constBits();
    const qsizetype dstBpl = base.bytesPerLine();
    const qsizetype blurBpl = blurred.bytesPerLine();
    const float amt = float(amount);
    const int chunks = plannedConvertChunks(w, h);

    parallelBands(h, chunks, [dstBase, blurBase, dstBpl, blurBpl, w, deep, amt](int y0, int y1) noexcept {
        constexpr float kInv8  = 1.0f / 255.0f;
        constexpr float kInv16 = 1.0f / 65535.0f;
        for (int y = y0; y < y1; ++y) {
            if (deep) {
                auto* dst = reinterpret_cast<QRgba64*>(dstBase + qsizetype(y) * dstBpl);
                const auto* blr = reinterpret_cast<const QRgba64*>(blurBase + qsizetype(y) * blurBpl);
                for (int x = 0; x < w; ++x) {
                    const QRgba64 p = dst[x];
                    const QRgba64 q = blr[x];
                    const float pr = p.red()   * kInv16, qr = q.red()   * kInv16;
                    const float pg = p.green() * kInv16, qg = q.green() * kInv16;
                    const float pb = p.blue()  * kInv16, qb = q.blue()  * kInv16;
                    dst[x] = qRgba64(quint16(clamp01f(pr + (pr - qr) * amt) * 65535.0f + 0.5f),
                                     quint16(clamp01f(pg + (pg - qg) * amt) * 65535.0f + 0.5f),
                                     quint16(clamp01f(pb + (pb - qb) * amt) * 65535.0f + 0.5f),
                                     p.alpha());
                }
            } else {
                auto* dst = reinterpret_cast<QRgb*>(dstBase + qsizetype(y) * dstBpl);
                const auto* blr = reinterpret_cast<const QRgb*>(blurBase + qsizetype(y) * blurBpl);
                for (int x = 0; x < w; ++x) {
                    const QRgb p = dst[x];
                    const QRgb q = blr[x];
                    const float pr = qRed(p)   * kInv8, qr = qRed(q)   * kInv8;
                    const float pg = qGreen(p) * kInv8, qg = qGreen(q) * kInv8;
                    const float pb = qBlue(p)  * kInv8, qb = qBlue(q)  * kInv8;
                    dst[x] = qRgba(int(clamp01f(pr + (pr - qr) * amt) * 255.0f + 0.5f),
                                   int(clamp01f(pg + (pg - qg) * amt) * 255.0f + 0.5f),
                                   int(clamp01f(pb + (pb - qb) * amt) * 255.0f + 0.5f),
                                   qAlpha(p));
                }
            }
        }
    });
}

QByteArray writerFormatFor(const QString& fmt) {
    if (fmt == QLatin1String("jpg"))  return QByteArrayLiteral("jpg");
    if (fmt == QLatin1String("tiff")) return QByteArrayLiteral("tiff");
    if (fmt == QLatin1String("heic")) return QByteArrayLiteral("heic");
    return {};
}

QColorSpace colorSpaceFor(const QString& name) {
    if (name == QLatin1String("Adobe RGB"))    return QColorSpace(QColorSpace::AdobeRgb);
    if (name == QLatin1String("Display P3"))   return QColorSpace(QColorSpace::DisplayP3);
    if (name == QLatin1String("ProPhoto RGB")) return QColorSpace(QColorSpace::ProPhotoRgb);
    return QColorSpace(QColorSpace::SRgb);
}

// (16f:prepareForEncode 提升公开,定义移至匿名 namespace 之后。)

}  // namespace

bool DevelopParams::isNeutral() const {
    return qFuzzyCompare(temperature, 5200.0) && qFuzzyIsNull(tint)
        && qFuzzyIsNull(exposure) && qFuzzyIsNull(contrast)
        && qFuzzyIsNull(highlights) && qFuzzyIsNull(shadows)
        && qFuzzyIsNull(whites) && qFuzzyIsNull(blacks)
        && qFuzzyIsNull(texture) && qFuzzyIsNull(clarity)
        && qFuzzyIsNull(dehaze) && qFuzzyIsNull(vibrance)
        && qFuzzyIsNull(saturation) && qFuzzyIsNull(sharpen)
        && qFuzzyIsNull(lumaNR) && qFuzzyIsNull(chromaNR) && !monochrome;
}

QVector<Preset> builtinPresets() {
    // 设计稿 raw.js PRESETS 逐字段转录（顺序即 chips 顺序）。
    auto make = [](double ex, double co, double hi, double sh, double wh,
                   double bl, double tex, double cl, double dh, double vi,
                   double sa) {
        DevelopParams p;
        p.exposure = ex; p.contrast = co; p.highlights = hi; p.shadows = sh;
        p.whites = wh; p.blacks = bl; p.texture = tex; p.clarity = cl;
        p.dehaze = dh; p.vibrance = vi; p.saturation = sa;
        return p;
    };
    return {
        {qtTrId("自动冲洗"), make(35, 18, -58, 44, 10, -14, 14, 20, 16, 28, 6)},
        {qtTrId("中性"),     make(8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)},
        {qtTrId("风光增强"), make(20, 30, -70, 50, 24, -28, 30, 42, 38, 44, 14)},
        {qtTrId("人像"),     make(28, 8, -34, 30, 6, -8, -12, -8, 4, 20, 4)},
        {qtTrId("高动态"),   make(24, 6, -88, 78, 18, -22, 22, 30, 30, 30, 8)},
        {qtTrId("黑白"),     make(22, 26, -40, 36, 14, -20, 24, 34, 18, -100, -100)},
    };
}

namespace {

// 参数入口规整：sidecar 是外部输入面，越界值（如 dehaze=2000）会造成
// 除零/inf 传播（Codex review 中级项）。非有限值回退默认。
double clampFinite(double v, double lo, double hi, double fallback) {
    if (!std::isfinite(v)) return fallback;
    return std::clamp(v, lo, hi);
}

DevelopParams sanitized(const DevelopParams& in) {
    DevelopParams p = in;
    p.temperature = clampFinite(p.temperature, 2000.0, 12000.0, 5200.0);
    for (double* bipolar : {&p.tint, &p.exposure, &p.contrast, &p.highlights,
                            &p.shadows, &p.whites, &p.blacks, &p.texture,
                            &p.clarity, &p.dehaze, &p.vibrance, &p.saturation})
        *bipolar = clampFinite(*bipolar, -100.0, 100.0, 0.0);
    for (double* unipolar : {&p.sharpen, &p.lumaNR, &p.chromaNR})
        *unipolar = clampFinite(*unipolar, 0.0, 100.0, 0.0);
    return p;
}

}  // namespace

// 编码准备：色彩空间转换 + 位深规整。developed 视为 sRGB 像素。
// 16f(D11 根治):16-bit TIFF 目标全程高位深——旧实现先 convertToFormat
// (RGB32) 把 16-bit 冲洗结果杀成 8-bit 再升回 RGBX64,是「假 16-bit」根源;
// 现高位深直通,8-bit 输入的升格行为(v×257)与旧实现等价。
QImage prepareForEncode(const QImage& developed, const QString& fmt,
                        int bitDepth, const QString& colorSpace) {
    const QColorSpace target = colorSpaceFor(colorSpace);
    if (fmt == QLatin1String("tiff") && bitDepth == 16) {
        QImage img = developed.convertToFormat(QImage::Format_RGBX64);
        img.setColorSpace(QColorSpace(QColorSpace::SRgb));
        if (target != img.colorSpace())
            img = img.convertedToColorSpace(target);   // 64 位上做色彩空间转换
        return img;
    }
    QImage img = developed.convertToFormat(QImage::Format_RGB32);
    img.setColorSpace(QColorSpace(QColorSpace::SRgb));
    if (target != img.colorSpace())
        img = img.convertedToColorSpace(target);
    return img;
}

QImage develop(const QImage& src, const DevelopParams& params) {
    if (src.isNull()) return {};
    // 16f:高位深源统一 RGBA64 工作格式,8-bit 维持 ARGB32;主循环与降噪
    // 循环经行级归一化读写(janus::core)通吃两种位深——七阶段数学核只有
    // 一份(设计 D3「归一化浮点在中间、位深适配在两端」)。
    QImage img = janus::core::isDeepColor(src)
        ? janus::core::toWorkingFormat(src)
        : src.convertToFormat(QImage::Format_ARGB32);
    const DevelopParams p = sanitized(params);
    if (p.isNeutral()) return img;

    // 预计算各阶段 float 系数（H2：合并乘数、去内层除零分支，8/16 共用唯一 float 核）。
    const double td = (p.temperature - 5200.0) / 5200.0;   // 暖正冷负（raw.js 同式）
    const double rGain = 1.0 + 0.30 * td;
    const double bGain = 1.0 - 0.30 * td;
    const double tg = p.tint / 100.0;                       // 品红正 / 绿负
    const double gGain  = 1.0 - 0.12 * tg;
    const double rbTint = 1.0 + 0.06 * tg;
    const double expMul = std::pow(2.0, p.exposure / 100.0 * 1.5);
    const double dz = p.dehaze / 100.0;
    const double dzBlack = 0.05 * dz;                       // 去雾：黑点下压
    const bool hasDehaze = !qFuzzyIsNull(dzBlack);
    const float rMul = float(rGain * rbTint * expMul);
    const float gMul = float(gGain * expMul);
    const float bMul = float(bGain * rbTint * expMul);
    const float dzOff = float(dzBlack);
    const float dzInv = hasDehaze ? float(1.0 / (1.0 - dzBlack)) : 1.0f;
    const float hiK = float(p.highlights / 100.0 * 0.35);
    const float shK = float(p.shadows    / 100.0 * 0.35);
    const float whK = float(p.whites     / 100.0 * 0.15);
    const float blK = float(p.blacks     / 100.0 * 0.15);
    const float contrastF = float(
        1.0 + p.contrast / 100.0 * 0.85 + std::max(0.0, dz) * 0.15);
    const float contrastBias = 0.5f - 0.5f * contrastF;
    const float satBase = float(std::max(0.0, 1.0 + p.saturation / 100.0)
        * (1.0 + std::max(0.0, dz) * 0.10));
    const float vib = float(p.vibrance / 100.0);
    const bool mono = p.monochrome;

    const int w = img.width(), h = img.height();
    const bool deep = (img.format() == QImage::Format_RGBA64);
    const int chunks = plannedConvertChunks(w, h);

    const bool hasToneCurve = !qFuzzyIsNull(hiK) || !qFuzzyIsNull(shK)
                           || !qFuzzyIsNull(whK) || !qFuzzyIsNull(blK);
    const bool hasContrast = !qFuzzyCompare(contrastF, 1.0f);
    const bool hasSatVib   = !qFuzzyCompare(satBase, 1.0f) || !qFuzzyIsNull(vib);
    const bool hasGain     = !qFuzzyCompare(rMul, 1.0f) || !qFuzzyCompare(gMul, 1.0f)
                           || !qFuzzyCompare(bMul, 1.0f);
    const bool anyPointTone = hasGain || hasDehaze || hasToneCurve || hasContrast || hasSatVib || mono;

    // 7 阶段共享 float 核（无 NaN 分支内联 clamp01Fast，编译器可直接生成 AVX2/NEON 向量指令）。
    const auto processPixel = [=](float& r, float& g, float& b) noexcept {
        if (hasGain) { r *= rMul; g *= gMul; b *= bMul; }
        if (hasDehaze) {
            r = (r - dzOff) * dzInv;
            g = (g - dzOff) * dzInv;
            b = (b - dzOff) * dzInv;
        }
        if (hasToneCurve) {
            const float luma = clamp01Fast(lumaOfF(r, g, b));
            const float hiW = smoothstepFast(0.45f, 2.0f, luma);
            const float shW = 1.0f - smoothstepFast(0.05f, 2.0f, luma);
            const float whW = luma * luma * luma;
            const float invL = 1.0f - luma;
            const float blW = invL * invL * invL;
            const float delta = hiK * hiW + shK * shW + whK * whW + blK * blW;
            r += delta; g += delta; b += delta;
        }
        if (hasContrast) {
            r = r * contrastF + contrastBias;
            g = g * contrastF + contrastBias;
            b = b * contrastF + contrastBias;
        }
        if (hasSatVib) {
            const float l2 = lumaOfF(r, g, b);
            const float maxC = std::max(r, std::max(g, b));
            const float minC = std::min(r, std::min(g, b));
            const float satLevel = clamp01Fast(maxC - minC);
            const float f = satBase * std::max(0.0f, 1.0f + vib * (1.0f - satLevel));
            r = l2 + (r - l2) * f;
            g = l2 + (g - l2) * f;
            b = l2 + (b - l2) * f;
        }
        if (mono) { const float m = lumaOfF(r, g, b); r = g = b = m; }
    };

    const auto evalRowTone16 = [w, anyPointTone, processPixel](const QRgba64* srcRow, QRgba64* dstRow) noexcept {
        if (!anyPointTone) {
            if (srcRow != dstRow) std::memcpy(dstRow, srcRow, std::size_t(w) * sizeof(QRgba64));
            return;
        }
        constexpr float kInv16 = 1.0f / 65535.0f;
        const auto* sp = reinterpret_cast<const std::uint16_t*>(srcRow);
        auto* dp = reinterpret_cast<std::uint16_t*>(dstRow);
        for (int x = 0; x < w; ++x) {
            const std::size_t off = std::size_t(x) * 4u;
            float r = float(sp[off + 0]) * kInv16;
            float g = float(sp[off + 1]) * kInv16;
            float b = float(sp[off + 2]) * kInv16;
            const std::uint16_t a = sp[off + 3];
            processPixel(r, g, b);
            dp[off + 0] = std::uint16_t(clamp01Fast(r) * 65535.0f + 0.5f);
            dp[off + 1] = std::uint16_t(clamp01Fast(g) * 65535.0f + 0.5f);
            dp[off + 2] = std::uint16_t(clamp01Fast(b) * 65535.0f + 0.5f);
            dp[off + 3] = a;
        }
    };

    const auto evalRowTone8 = [w, anyPointTone, processPixel](const QRgb* srcRow, QRgb* dstRow) noexcept {
        if (!anyPointTone) {
            if (srcRow != dstRow) std::memcpy(dstRow, srcRow, std::size_t(w) * sizeof(QRgb));
            return;
        }
        constexpr float kInv8 = 1.0f / 255.0f;
        for (int x = 0; x < w; ++x) {
            const std::uint32_t px = srcRow[x];
            float r = float((px >> 16) & 0xFFu) * kInv8;
            float g = float((px >> 8) & 0xFFu)  * kInv8;
            float b = float(px & 0xFFu)         * kInv8;
            processPixel(r, g, b);
            const std::uint32_t ro = std::uint32_t(clamp01Fast(r) * 255.0f + 0.5f);
            const std::uint32_t go = std::uint32_t(clamp01Fast(g) * 255.0f + 0.5f);
            const std::uint32_t bo = std::uint32_t(clamp01Fast(b) * 255.0f + 0.5f);
            dstRow[x] = (px & 0xFF000000u) | (ro << 16) | (go << 8) | bo;
        }
    };

    const int clarityR = std::max(2, std::min(w, h) / 48);
    const bool hasClarity = !qFuzzyIsNull(p.clarity);
    const bool hasTexture = !qFuzzyIsNull(p.texture);
    const bool hasSharpen = (p.sharpen > 0.0);
    const bool hasNr      = (p.lumaNR > 0.0 || p.chromaNR > 0.0);
    const bool hasLocalSpatial = hasTexture || hasSharpen || hasNr;

    // Fast Path 1: Tone-only or Clarity-involved base pass (only detach img.bits() when mutating img!)
    if (!hasLocalSpatial || hasClarity) {
        uchar* imgBase = img.bits();
        const qsizetype imgBpl = img.bytesPerLine();
        parallelBands(h, chunks, [imgBase, imgBpl, deep, evalRowTone16, evalRowTone8](int y0, int y1) noexcept {
            for (int y = y0; y < y1; ++y) {
                uchar* ptr = imgBase + qsizetype(y) * imgBpl;
                if (deep) evalRowTone16(reinterpret_cast<const QRgba64*>(ptr), reinterpret_cast<QRgba64*>(ptr));
                else      evalRowTone8(reinterpret_cast<const QRgb*>(ptr), reinterpret_cast<QRgb*>(ptr));
            }
        });
        if (hasClarity)
            unsharpInPlace(img, clarityR, p.clarity / 100.0 * 0.55);
        if (!hasLocalSpatial)
            return img;
    }

    // Fast Path 2: L2/L3 Cache-Resident Halo Strip Fusion for Texture (r=2) + Sharpen (r=1) + Luma/Chroma NR (r=1/3).
    // Replaces up to 4 full-frame QImage allocations and 14 full-frame DRAM sweeps with 1 single strip-parallel pass!
    const float texAmt = float(p.texture / 100.0 * 0.45);
    const float shpAmt = float(p.sharpen / 100.0 * 0.8);
    const float lm = float(p.lumaNR / 100.0 * 0.6);
    const float cm = float(p.chromaNR / 100.0 * 0.8);
    const bool hasLuma = lm > 0.0f;
    const bool wantSoft2 = (p.chromaNR > 0.0);
    const bool hasChroma = wantSoft2 && cm > 0.0f;

    const int totalHalo = (hasTexture ? 6 : 0)
                        + (hasSharpen ? 3 : 0)
                        + (hasNr ? (wantSoft2 ? 9 : 3) : 0);

    QImage out(w, h, img.format());
    if (out.isNull()) return {};
    out.setColorSpace(img.colorSpace());
    out.setDotsPerMeterX(img.dotsPerMeterX());
    out.setDotsPerMeterY(img.dotsPerMeterY());
    out.setDevicePixelRatio(img.devicePixelRatio());

    const uchar* srcBase = img.constBits();
    const qsizetype srcBpl = img.bytesPerLine();
    uchar* dstBase = out.bits();
    const qsizetype dstBpl = out.bytesPerLine();
    const bool toneAlreadyBaked = hasClarity;

    // 24 output rows + 18 halo rows = 42 rows (~1.34 MiB/buffer on 12.6MP RGBA64),
    // keeping active blur pair (2.68 MiB/thread * 8-10 physical cores) 100% L3-resident!
    const int kSubStripH = 24;

    const auto blendNrPixel = [lm, cm, hasLuma, hasChroma](
        float& r, float& g, float& b,
        float s1r, float s1g, float s1b,
        float s2r, float s2g, float s2b) noexcept {
        if (hasLuma) {
            const float ln = lumaOfF(s1r, s1g, s1b);
            const float lc = lumaOfF(r, g, b);
            const float dl = (ln - lc) * lm;
            r += dl; g += dl; b += dl;
        }
        if (hasChroma) {
            const float lc = lumaOfF(r, g, b);
            const float l2s = lumaOfF(s2r, s2g, s2b);
            const float nr = s2r - l2s;
            const float ng = s2g - l2s;
            const float nb = s2b - l2s;
            const float keep = 1.0f - cm;
            r = lc + ((r - lc) * keep + nr * cm);
            g = lc + ((g - lc) * keep + ng * cm);
            b = lc + ((b - lc) * keep + nb * cm);
        }
    };

    janus::base::parallelForStrips(h, chunks, [&](int yBegin, int yEnd) noexcept {
        const int maxRows = std::min(kSubStripH, yEnd - yBegin) + 2 * totalHalo;
        std::vector<std::uint32_t> colSums(std::size_t(w) * 4u);

        if (deep) {
            const std::size_t rowU16 = std::size_t(w) * 4u;
            std::vector<std::uint16_t> bufCur(std::size_t(maxRows) * rowU16);
            std::vector<std::uint16_t> bufBlr(std::size_t(maxRows) * rowU16);
            std::vector<std::uint16_t> bufTmp(std::size_t(maxRows) * rowU16);
            std::vector<std::uint16_t> bufSoft2(wantSoft2 ? std::size_t(maxRows) * rowU16 : 0u);
            constexpr float kInv16 = 1.0f / 65535.0f;

            const auto applyUsmRows16 = [&](int rLo, int rHi, float amt) noexcept {
                for (int r = rLo; r <= rHi; ++r) {
                    auto* dst = reinterpret_cast<QRgba64*>(bufCur.data() + std::size_t(r) * rowU16);
                    const auto* blr = reinterpret_cast<const QRgba64*>(bufBlr.data() + std::size_t(r) * rowU16);
                    for (int x = 0; x < w; ++x) {
                        const QRgba64 px = dst[x];
                        const QRgba64 qx = blr[x];
                        const float pr = px.red()   * kInv16, qr = qx.red()   * kInv16;
                        const float pg = px.green() * kInv16, qg = qx.green() * kInv16;
                        const float pb = px.blue()  * kInv16, qb = qx.blue()  * kInv16;
                        dst[x] = qRgba64(quint16(clamp01f(pr + (pr - qr) * amt) * 65535.0f + 0.5f),
                                         quint16(clamp01f(pg + (pg - qg) * amt) * 65535.0f + 0.5f),
                                         quint16(clamp01f(pb + (pb - qb) * amt) * 65535.0f + 0.5f),
                                         px.alpha());
                    }
                }
            };

            for (int sy0 = yBegin; sy0 < yEnd; sy0 += kSubStripH) {
                const int sy1 = std::min(yEnd, sy0 + kSubStripH);
                const int outH = sy1 - sy0;
                const int totalRows = outH + 2 * totalHalo;
                const int globalY0 = sy0 - totalHalo;
                const int rImgTop = std::max(0, -globalY0);
                const int rImgLast = std::min(totalRows - 1, h - 1 - globalY0);

                for (int r = rImgTop; r <= rImgLast; ++r) {
                    const int gy = globalY0 + r;
                    const auto* sRow = reinterpret_cast<const QRgba64*>(srcBase + qsizetype(gy) * srcBpl);
                    auto* dRow = reinterpret_cast<QRgba64*>(bufCur.data() + std::size_t(r) * rowU16);
                    if (toneAlreadyBaked) std::memcpy(dRow, sRow, std::size_t(w) * sizeof(QRgba64));
                    else                  evalRowTone16(sRow, dRow);
                }

                int validTop = 0;
                int validBottom = totalRows;

                if (hasTexture) {
                    const int lo = std::max(validTop, rImgTop);
                    const int hi = std::min(validBottom - 1, rImgLast);
                    if (lo <= hi) {
                        std::memcpy(bufBlr.data() + std::size_t(lo) * rowU16,
                                    bufCur.data() + std::size_t(lo) * rowU16,
                                    std::size_t(hi - lo + 1) * rowU16 * sizeof(std::uint16_t));
                    }
                    janus::core::boxBlurStrip3Pass16(bufBlr.data(), bufTmp.data(), colSums.data(),
                                                     w, h, globalY0, validTop, validBottom, 2);
                    const int nLo = std::max(validTop, rImgTop);
                    const int nHi = std::min(validBottom - 1, rImgLast);
                    if (nLo <= nHi) applyUsmRows16(nLo, nHi, texAmt);
                }

                if (hasSharpen) {
                    const int lo = std::max(validTop, rImgTop);
                    const int hi = std::min(validBottom - 1, rImgLast);
                    if (lo <= hi) {
                        std::memcpy(bufBlr.data() + std::size_t(lo) * rowU16,
                                    bufCur.data() + std::size_t(lo) * rowU16,
                                    std::size_t(hi - lo + 1) * rowU16 * sizeof(std::uint16_t));
                    }
                    janus::core::boxBlurStrip3Pass16(bufBlr.data(), bufTmp.data(), colSums.data(),
                                                     w, h, globalY0, validTop, validBottom, 1);
                    const int nLo = std::max(validTop, rImgTop);
                    const int nHi = std::min(validBottom - 1, rImgLast);
                    if (nLo <= nHi) applyUsmRows16(nLo, nHi, shpAmt);
                }

                if (hasNr) {
                    const int lo = std::max(validTop, rImgTop);
                    const int hi = std::min(validBottom - 1, rImgLast);
                    // soft1 (r=1, 3 passes) only requires 3 halo rows around [totalHalo .. totalHalo+outH),
                    // avoiding unnecessary blur work on the outer 6 chroma-NR halo rows on each side!
                    int vt1 = std::max(validTop, totalHalo - 3);
                    int vb1 = std::min(validBottom, totalHalo + outH + 3);
                    const int lo1 = std::max(vt1, rImgTop);
                    const int hi1 = std::min(vb1 - 1, rImgLast);
                    if (lo1 <= hi1) {
                        std::memcpy(bufBlr.data() + std::size_t(lo1) * rowU16,
                                    bufCur.data() + std::size_t(lo1) * rowU16,
                                    std::size_t(hi1 - lo1 + 1) * rowU16 * sizeof(std::uint16_t));
                    }
                    if (wantSoft2 && lo <= hi) {
                        std::memcpy(bufSoft2.data() + std::size_t(lo) * rowU16,
                                    bufCur.data() + std::size_t(lo) * rowU16,
                                    std::size_t(hi - lo + 1) * rowU16 * sizeof(std::uint16_t));
                    }
                    janus::core::boxBlurStrip3Pass16(bufBlr.data(), bufTmp.data(), colSums.data(),
                                                     w, h, globalY0, vt1, vb1, 1);
                    if (wantSoft2) {
                        int vt2 = validTop, vb2 = validBottom;
                        janus::core::boxBlurStrip3Pass16(bufSoft2.data(), bufTmp.data(), colSums.data(),
                                                         w, h, globalY0, vt2, vb2, 3);
                    }
                    for (int dy = 0; dy < outH; ++dy) {
                        const int r = totalHalo + dy;
                        auto* JANUS_RESTRICT outRow = reinterpret_cast<std::uint16_t*>(dstBase + qsizetype(sy0 + dy) * dstBpl);
                        const std::uint16_t* JANUS_RESTRICT curRow = bufCur.data() + std::size_t(r) * rowU16;
                        const std::uint16_t* JANUS_RESTRICT s1Row  = bufBlr.data() + std::size_t(r) * rowU16;
                        const std::uint16_t* JANUS_RESTRICT s2Row  = hasChroma ? (bufSoft2.data() + std::size_t(r) * rowU16) : nullptr;
                        for (int x = 0; x < w; ++x) {
                            const std::size_t off = std::size_t(x) * 4u;
                            float cr = float(curRow[off + 0]) * kInv16;
                            float cg = float(curRow[off + 1]) * kInv16;
                            float cb = float(curRow[off + 2]) * kInv16;
                            const float s1r = float(s1Row[off + 0]) * kInv16;
                            const float s1g = float(s1Row[off + 1]) * kInv16;
                            const float s1b = float(s1Row[off + 2]) * kInv16;
                            float s2r = 0.0f, s2g = 0.0f, s2b = 0.0f;
                            if (s2Row) {
                                s2r = float(s2Row[off + 0]) * kInv16;
                                s2g = float(s2Row[off + 1]) * kInv16;
                                s2b = float(s2Row[off + 2]) * kInv16;
                            }
                            blendNrPixel(cr, cg, cb, s1r, s1g, s1b, s2r, s2g, s2b);
                            outRow[off + 0] = std::uint16_t(clamp01Fast(cr) * 65535.0f + 0.5f);
                            outRow[off + 1] = std::uint16_t(clamp01Fast(cg) * 65535.0f + 0.5f);
                            outRow[off + 2] = std::uint16_t(clamp01Fast(cb) * 65535.0f + 0.5f);
                            outRow[off + 3] = curRow[off + 3];
                        }
                    }
                } else {
                    for (int dy = 0; dy < outH; ++dy) {
                        const int r = totalHalo + dy;
                        std::memcpy(dstBase + qsizetype(sy0 + dy) * dstBpl,
                                    bufCur.data() + std::size_t(r) * rowU16,
                                    std::size_t(w) * sizeof(QRgba64));
                    }
                }
            }
        } else {
            const std::size_t rowU32 = std::size_t(w);
            std::vector<std::uint32_t> bufCur(std::size_t(maxRows) * rowU32);
            std::vector<std::uint32_t> bufBlr(std::size_t(maxRows) * rowU32);
            std::vector<std::uint32_t> bufTmp(std::size_t(maxRows) * rowU32);
            std::vector<std::uint32_t> bufSoft2(wantSoft2 ? std::size_t(maxRows) * rowU32 : 0u);
            constexpr float kInv8 = 1.0f / 255.0f;

            const auto applyUsmRows8 = [&](int rLo, int rHi, float amt) noexcept {
                for (int r = rLo; r <= rHi; ++r) {
                    auto* dst = reinterpret_cast<QRgb*>(bufCur.data() + std::size_t(r) * rowU32);
                    const auto* blr = reinterpret_cast<const QRgb*>(bufBlr.data() + std::size_t(r) * rowU32);
                    for (int x = 0; x < w; ++x) {
                        const QRgb px = dst[x];
                        const QRgb qx = blr[x];
                        const float pr = qRed(px)   * kInv8, qr = qRed(qx)   * kInv8;
                        const float pg = qGreen(px) * kInv8, qg = qGreen(qx) * kInv8;
                        const float pb = qBlue(px)  * kInv8, qb = qBlue(qx)  * kInv8;
                        dst[x] = qRgba(int(clamp01f(pr + (pr - qr) * amt) * 255.0f + 0.5f),
                                       int(clamp01f(pg + (pg - qg) * amt) * 255.0f + 0.5f),
                                       int(clamp01f(pb + (pb - qb) * amt) * 255.0f + 0.5f),
                                       qAlpha(px));
                    }
                }
            };

            for (int sy0 = yBegin; sy0 < yEnd; sy0 += kSubStripH) {
                const int sy1 = std::min(yEnd, sy0 + kSubStripH);
                const int outH = sy1 - sy0;
                const int totalRows = outH + 2 * totalHalo;
                const int globalY0 = sy0 - totalHalo;
                const int rImgTop = std::max(0, -globalY0);
                const int rImgLast = std::min(totalRows - 1, h - 1 - globalY0);

                for (int r = rImgTop; r <= rImgLast; ++r) {
                    const int gy = globalY0 + r;
                    const auto* sRow = reinterpret_cast<const QRgb*>(srcBase + qsizetype(gy) * srcBpl);
                    auto* dRow = reinterpret_cast<QRgb*>(bufCur.data() + std::size_t(r) * rowU32);
                    if (toneAlreadyBaked) std::memcpy(dRow, sRow, std::size_t(w) * sizeof(QRgb));
                    else                  evalRowTone8(sRow, dRow);
                }

                int validTop = 0;
                int validBottom = totalRows;

                if (hasTexture) {
                    const int lo = std::max(validTop, rImgTop);
                    const int hi = std::min(validBottom - 1, rImgLast);
                    if (lo <= hi) {
                        std::memcpy(bufBlr.data() + std::size_t(lo) * rowU32,
                                    bufCur.data() + std::size_t(lo) * rowU32,
                                    std::size_t(hi - lo + 1) * rowU32 * sizeof(std::uint32_t));
                    }
                    janus::core::boxBlurStrip3Pass8(bufBlr.data(), bufTmp.data(), colSums.data(),
                                                    w, h, globalY0, validTop, validBottom, 2);
                    const int nLo = std::max(validTop, rImgTop);
                    const int nHi = std::min(validBottom - 1, rImgLast);
                    if (nLo <= nHi) applyUsmRows8(nLo, nHi, texAmt);
                }

                if (hasSharpen) {
                    const int lo = std::max(validTop, rImgTop);
                    const int hi = std::min(validBottom - 1, rImgLast);
                    if (lo <= hi) {
                        std::memcpy(bufBlr.data() + std::size_t(lo) * rowU32,
                                    bufCur.data() + std::size_t(lo) * rowU32,
                                    std::size_t(hi - lo + 1) * rowU32 * sizeof(std::uint32_t));
                    }
                    janus::core::boxBlurStrip3Pass8(bufBlr.data(), bufTmp.data(), colSums.data(),
                                                    w, h, globalY0, validTop, validBottom, 1);
                    const int nLo = std::max(validTop, rImgTop);
                    const int nHi = std::min(validBottom - 1, rImgLast);
                    if (nLo <= nHi) applyUsmRows8(nLo, nHi, shpAmt);
                }

                if (hasNr) {
                    const int lo = std::max(validTop, rImgTop);
                    const int hi = std::min(validBottom - 1, rImgLast);
                    if (lo <= hi) {
                        std::memcpy(bufBlr.data() + std::size_t(lo) * rowU32,
                                    bufCur.data() + std::size_t(lo) * rowU32,
                                    std::size_t(hi - lo + 1) * rowU32 * sizeof(std::uint32_t));
                        if (wantSoft2) {
                            std::memcpy(bufSoft2.data() + std::size_t(lo) * rowU32,
                                        bufCur.data() + std::size_t(lo) * rowU32,
                                        std::size_t(hi - lo + 1) * rowU32 * sizeof(std::uint32_t));
                        }
                    }
                    int vt1 = validTop, vb1 = validBottom;
                    janus::core::boxBlurStrip3Pass8(bufBlr.data(), bufTmp.data(), colSums.data(),
                                                    w, h, globalY0, vt1, vb1, 1);
                    if (wantSoft2) {
                        int vt2 = validTop, vb2 = validBottom;
                        janus::core::boxBlurStrip3Pass8(bufSoft2.data(), bufTmp.data(), colSums.data(),
                                                        w, h, globalY0, vt2, vb2, 3);
                    }
                    for (int dy = 0; dy < outH; ++dy) {
                        const int r = totalHalo + dy;
                        auto* outRow = reinterpret_cast<QRgb*>(dstBase + qsizetype(sy0 + dy) * dstBpl);
                        const auto* curRow = reinterpret_cast<const QRgb*>(bufCur.data() + std::size_t(r) * rowU32);
                        const auto* s1Row  = reinterpret_cast<const QRgb*>(bufBlr.data() + std::size_t(r) * rowU32);
                        const auto* s2Row  = hasChroma
                            ? reinterpret_cast<const QRgb*>(bufSoft2.data() + std::size_t(r) * rowU32)
                            : nullptr;
                        for (int x = 0; x < w; ++x) {
                            const QRgb px = curRow[x];
                            const QRgb p1 = s1Row[x];
                            float cr = qRed(px) * kInv8, cg = qGreen(px) * kInv8, cb = qBlue(px) * kInv8;
                            float s2r = 0.0f, s2g = 0.0f, s2b = 0.0f;
                            if (s2Row) {
                                const QRgb p2 = s2Row[x];
                                s2r = qRed(p2) * kInv8; s2g = qGreen(p2) * kInv8; s2b = qBlue(p2) * kInv8;
                            }
                            blendNrPixel(cr, cg, cb, qRed(p1) * kInv8, qGreen(p1) * kInv8, qBlue(p1) * kInv8,
                                         s2r, s2g, s2b);
                            outRow[x] = qRgba(int(clamp01f(cr) * 255.0f + 0.5f),
                                              int(clamp01f(cg) * 255.0f + 0.5f),
                                              int(clamp01f(cb) * 255.0f + 0.5f),
                                              qAlpha(px));
                        }
                    }
                } else {
                    for (int dy = 0; dy < outH; ++dy) {
                        const int r = totalHalo + dy;
                        std::memcpy(dstBase + qsizetype(sy0 + dy) * dstBpl,
                                    bufCur.data() + std::size_t(r) * rowU32,
                                    std::size_t(w) * sizeof(QRgb));
                    }
                }
            }
        }
    }, 16);
    return out;
}

bool isRawFile(const QString& path) {
    return janus::core::isRawExtension(QFileInfo(path).suffix());
}

QImage loadRawFullSize(const QString& path) {
#if JANUS_CONVERT_HAS_LIBRAW
    if (!isRawFile(path)) return {};
    auto rawHolder = std::make_unique<LibRaw>(); LibRaw& raw = *rawHolder;
#ifdef Q_OS_WIN
    if (raw.open_file(reinterpret_cast<const wchar_t*>(path.utf16()))
        != LIBRAW_SUCCESS) return {};
#else
    const QByteArray bytes = path.toUtf8();
    if (raw.open_file(bytes.constData()) != LIBRAW_SUCCESS) return {};
#endif
    // H5a:解码前像素闸(审查发现 H5,Codex 复核 P1)——按【传感器缓冲】
    // raw_width×raw_height(unpack 分配的真实驱动)判超限,而非裁切后的
    // iwidth/iheight(畸形头可声称极小 active 区却保留巨大缓冲绕过);零/非法
    // 尺寸一并拒绝。超 512MP 直接返回空,防 demosaic 巨额分配 OOM。合法相机
    // RAW(含中画幅约 1 亿像素)远低于上限。
    const int rawW = int(raw.imgdata.sizes.raw_width);
    const int rawH = int(raw.imgdata.sizes.raw_height);
    if (rawW <= 0 || rawH <= 0
        || janus::core::chooseTarget(QSize(rawW, rawH), {}).action
               == janus::core::DecodeDecision::Reject)
        return {};
    if (raw.unpack() != LIBRAW_SUCCESS) return {};
    raw.imgdata.params.use_camera_wb = 1;   // 冲洗基底用相机白平衡
    // 16f:16-bit 冲洗基底(设计 D7 同源)。布局假设(native 序紧凑行)与
    // core RawImageSource 一致,留真实样张人工验证;8-bit 分支保留作容错。
    // 与 core 的差异:此处只接冲洗后的 3 通道 RGB bitmap(dcraw_process 输出
    // 形态),core 侧另支持 1/4 通道——覆盖面收窄是有意为之,勿盲目同步。
    raw.imgdata.params.output_bps   = 16;
    if (raw.dcraw_process() != LIBRAW_SUCCESS) return {};
    int status = LIBRAW_SUCCESS;
    libraw_processed_image_t* mem = raw.dcraw_make_mem_image(&status);
    if (!mem || status != LIBRAW_SUCCESS) {
        if (mem) LibRaw::dcraw_clear_mem(mem);
        return {};
    }
    QImage out;
    if (mem->type == LIBRAW_IMAGE_BITMAP && mem->colors == 3 && mem->bits == 16
        && qsizetype(mem->width) * mem->height * 3 * 2 <= qsizetype(mem->data_size)) {
        QImage img(mem->width, mem->height, QImage::Format_RGBA64);
        if (!img.isNull()) {
            const auto* srcPx = reinterpret_cast<const quint16*>(mem->data);
            for (int y = 0; y < int(mem->height); ++y) {
                auto* dst = reinterpret_cast<QRgba64*>(img.scanLine(y));
                const quint16* row = srcPx + qsizetype(y) * mem->width * 3;
                for (int x = 0; x < int(mem->width); ++x)
                    dst[x] = qRgba64(row[x * 3], row[x * 3 + 1], row[x * 3 + 2], 0xFFFF);
            }
            out = img;
        }
    } else if (mem->type == LIBRAW_IMAGE_BITMAP && mem->colors == 3 && mem->bits == 8
               && qsizetype(mem->width) * mem->height * 3 <= qsizetype(mem->data_size)) {
        out = QImage(mem->data, mem->width, mem->height, mem->width * 3,
                     QImage::Format_RGB888).copy();
    }
    LibRaw::dcraw_clear_mem(mem);
    return out;
#else
    Q_UNUSED(path);
    return {};   // 无 LibRaw 构建（引擎单测）：降级为不可全尺寸解码
#endif
}

QList<int> allowedBitDepths(const QString& fmt) {
    if (fmt == QLatin1String("jpg"))  return {8};
    // 设计稿 FMT_BIT 写 heic:[8,10]，但位深段选只有 8/16 且 Qt 编码器无
    // 10-bit HEIC 输出——按 UI 与真实编码能力收敛为 8（Codex review 高级项）。
    if (fmt == QLatin1String("heic")) return {8};
    if (fmt == QLatin1String("tiff")) return {8, 16};
    if (fmt == QLatin1String("dng"))  return {16};
    return {8};
}

bool formatWritable(const QString& fmt) {
    const QByteArray wf = writerFormatFor(fmt);
    if (wf.isEmpty()) return false;   // dng：无编码器
    return QImageWriter::supportedImageFormats().contains(wf);
}

QStringList colorSpaceNames() {
    return {QStringLiteral("sRGB"), QStringLiteral("Adobe RGB"),
            QStringLiteral("Display P3"), QStringLiteral("ProPhoto RGB")};
}

bool encodeTo(const QString& targetPath, const QImage& developed,
              const QString& fmt, int bitDepth, int quality,
              const QString& colorSpace) {
    if (developed.isNull() || !formatWritable(fmt)) return false;
    const QImage out = prepareForEncode(developed, fmt, bitDepth, colorSpace);
    QSaveFile file(targetPath);   // 原子提交：失败不触碰既有目标
    if (!file.open(QIODevice::WriteOnly)) return false;
    QImageWriter writer(&file, writerFormatFor(fmt));
    if (fmt == QLatin1String("jpg") || fmt == QLatin1String("heic"))
        writer.setQuality(std::clamp(quality, 1, 100));
    if (!writer.write(out)) return false;
    return file.commit();
}

qint64 estimateBytes(const QImage& preview, qint64 fullPixelCount,
                     const QString& fmt, int bitDepth, int quality) {
    if (preview.isNull() || fullPixelCount <= 0 || !formatWritable(fmt)) return 0;
    const QImage out = prepareForEncode(preview, fmt, bitDepth,
                                        QStringLiteral("sRGB"));
    QBuffer buf;
    buf.open(QIODevice::WriteOnly);
    QImageWriter writer(&buf, writerFormatFor(fmt));
    if (fmt == QLatin1String("jpg") || fmt == QLatin1String("heic"))
        writer.setQuality(std::clamp(quality, 1, 100));
    if (!writer.write(out)) return 0;
    const qint64 previewPixels =
        qint64(preview.width()) * qint64(preview.height());
    if (previewPixels <= 0) return 0;
    return qint64(double(buf.data().size()) * double(fullPixelCount)
                  / double(previewPixels));
}

QString sidecarPathFor(const QString& sourcePath) {
    return sourcePath + QStringLiteral(".janusdev.json");
}

bool saveSidecar(const QString& sourcePath, const DevelopParams& p) {
    QJsonObject o;
    o[QStringLiteral("temperature")] = p.temperature;
    o[QStringLiteral("tint")]        = p.tint;
    o[QStringLiteral("exposure")]    = p.exposure;
    o[QStringLiteral("contrast")]    = p.contrast;
    o[QStringLiteral("highlights")]  = p.highlights;
    o[QStringLiteral("shadows")]     = p.shadows;
    o[QStringLiteral("whites")]      = p.whites;
    o[QStringLiteral("blacks")]      = p.blacks;
    o[QStringLiteral("texture")]     = p.texture;
    o[QStringLiteral("clarity")]     = p.clarity;
    o[QStringLiteral("dehaze")]      = p.dehaze;
    o[QStringLiteral("vibrance")]    = p.vibrance;
    o[QStringLiteral("saturation")]  = p.saturation;
    o[QStringLiteral("sharpen")]     = p.sharpen;
    o[QStringLiteral("lumaNR")]      = p.lumaNR;
    o[QStringLiteral("chromaNR")]    = p.chromaNR;
    o[QStringLiteral("monochrome")]  = p.monochrome;
    QSaveFile file(sidecarPathFor(sourcePath));
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool loadSidecar(const QString& sourcePath, DevelopParams* out) {
    if (!out) return false;
    QFile file(sidecarPathFor(sourcePath));
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) return false;
    const QJsonObject o = doc.object();
    DevelopParams p;
    p.temperature = o.value(QStringLiteral("temperature")).toDouble(5200.0);
    p.tint        = o.value(QStringLiteral("tint")).toDouble();
    p.exposure    = o.value(QStringLiteral("exposure")).toDouble();
    p.contrast    = o.value(QStringLiteral("contrast")).toDouble();
    p.highlights  = o.value(QStringLiteral("highlights")).toDouble();
    p.shadows     = o.value(QStringLiteral("shadows")).toDouble();
    p.whites      = o.value(QStringLiteral("whites")).toDouble();
    p.blacks      = o.value(QStringLiteral("blacks")).toDouble();
    p.texture     = o.value(QStringLiteral("texture")).toDouble();
    p.clarity     = o.value(QStringLiteral("clarity")).toDouble();
    p.dehaze      = o.value(QStringLiteral("dehaze")).toDouble();
    p.vibrance    = o.value(QStringLiteral("vibrance")).toDouble();
    p.saturation  = o.value(QStringLiteral("saturation")).toDouble();
    p.sharpen     = o.value(QStringLiteral("sharpen")).toDouble();
    p.lumaNR      = o.value(QStringLiteral("lumaNR")).toDouble();
    p.chromaNR    = o.value(QStringLiteral("chromaNR")).toDouble();
    p.monochrome  = o.value(QStringLiteral("monochrome")).toBool();
    *out = p;
    return true;
}

}  // namespace convert_engine
