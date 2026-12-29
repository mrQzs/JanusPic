#include "janus/core/RawDevelop.h"

#include "CodecFileAdapters.h"
#include "janus/base/ParallelStrips.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"
#include "janus/core/ImageAttributes.h"

#include <QFileInfo>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#if JANUS_HAS_LIBRAW
#include <libraw/libraw.h>
#endif

namespace janus::core {

namespace {

bool stopped(const std::atomic_bool* cancel) { return cancel && cancel->load(std::memory_order_relaxed); }

float srgbToLinear(float v) {
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}
float linearToSrgb(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

// 黑体色温 → 线性 sRGB 的近似(Tanner Helland 拟合),只用来算相对增益。
void kelvinToLinear(double kelvin, double* rgb) {
    const double t = std::clamp(kelvin, 1000.0, 40000.0) / 100.0;
    double r, g, b;
    if (t <= 66) {
        r = 255;
        g = 99.4708025861 * std::log(t) - 161.1195681661;
        b = t <= 19 ? 0 : 138.5177312231 * std::log(t - 10) - 305.0447927307;
    } else {
        r = 329.698727446 * std::pow(t - 60, -0.1332047592);
        g = 288.1221695283 * std::pow(t - 60, -0.0755148492);
        b = 255;
    }
    const double c[3] = {r, g, b};
    for (int i = 0; i < 3; ++i) rgb[i] = srgbToLinear(float(std::clamp(c[i], 1.0, 255.0) / 255.0));
}

template <typename Fn>
void parallelFor(int count, Fn&& fn) {
    if (count <= 0) return;
    const int hw = std::clamp(janus::base::nestedWorkerLimit(), 1, 64);
    janus::base::parallelForStrips(count, hw, [&](int b, int e) noexcept {
        for (int i = b; i < e; ++i) fn(i);
    }, 1);
}

const std::array<float, 65536>& srgb16ToLinearTable() {
    static const auto table = [] {
        std::array<float, 65536> t{};
        for (int i = 0; i < 65536; ++i) t[size_t(i)] = srgbToLinear(i / 65535.0f);
        return t;
    }();
    return table;
}

const std::array<quint16, 65536>& linearToSrgb16Table() {
    static const auto table = [] {
        std::array<quint16, 65536> t{};
        for (int i = 0; i < 65536; ++i)
            t[size_t(i)] = quint16(std::lround(linearToSrgb(float(i) / 65535.0f) * 65535.0f));
        return t;
    }();
    return table;
}

// 单平面方框模糊(半径 r,边缘复制),两遍可分离,O(1) / 像素。
std::vector<float> boxBlur(const std::vector<float>& src, int w, int h, int r) {
    std::vector<float> tmp(src.size()), out(src.size());
    const float norm = 1.0f / float(2 * r + 1);
    parallelFor(h, [&](int y) {
        const float* row = src.data() + size_t(y) * w;
        float* dst = tmp.data() + size_t(y) * w;
        float sum = 0;
        for (int i = -r; i <= r; ++i) sum += row[std::clamp(i, 0, w - 1)];
        for (int x = 0; x < w; ++x) {
            dst[x] = sum * norm;
            sum += row[std::min(x + r + 1, w - 1)] - row[std::max(x - r, 0)];
        }
    });
    constexpr int kColumns = 64;   // 一次处理一条列带,行方向连续访问
    parallelFor((w + kColumns - 1) / kColumns, [&](int band) {
        const int x0 = band * kColumns, x1 = std::min(w, x0 + kColumns);
        std::vector<float> sum(size_t(x1 - x0), 0.0f);
        for (int i = -r; i <= r; ++i) {
            const float* row = tmp.data() + size_t(std::clamp(i, 0, h - 1)) * w;
            for (int x = x0; x < x1; ++x) sum[size_t(x - x0)] += row[x];
        }
        for (int y = 0; y < h; ++y) {
            float* dst = out.data() + size_t(y) * w;
            const float* add = tmp.data() + size_t(std::min(y + r + 1, h - 1)) * w;
            const float* sub = tmp.data() + size_t(std::max(y - r, 0)) * w;
            for (int x = x0; x < x1; ++x) {
                float& s = sum[size_t(x - x0)];
                dst[x] = s * norm;
                s += add[x] - sub[x];
            }
        }
    });
    return out;
}

#if JANUS_HAS_LIBRAW
struct ProgressSink {
    const std::atomic_bool* cancel;
    std::atomic_int* progress;
};

int onProgress(void* data, enum LibRaw_progress stage, int, int) {
    auto* sink = static_cast<ProgressSink*>(data);
    if (sink->progress && stage > 0) {
        int bit = 0;
        while ((1 << (bit + 1)) <= int(stage) && bit < 20) ++bit;
        sink->progress->store(std::min(950, 50 + bit * 45), std::memory_order_relaxed);
    }
    return stopped(sink->cancel) ? 1 : 0;   // 非零 = 让 LibRaw 中止
}

QImage toRgba64(const libraw_processed_image_t& img) {
    if (img.bits != 16 || img.colors != 3 || img.width == 0 || img.height == 0) return {};
    if (qsizetype(img.width) * img.height * 6 > qsizetype(img.data_size)) return {};
    QImage out(img.width, img.height, QImage::Format_RGBA64);
    if (out.isNull()) return {};
    uchar* outBase = out.bits();
    const qsizetype outBpl = out.bytesPerLine();
    const auto* src = reinterpret_cast<const quint16*>(img.data);
    const int w = int(img.width), h = int(img.height);
    const int hw = std::clamp(janus::base::nestedWorkerLimit(), 1, 64);
    janus::base::parallelForStrips(h, hw, [outBase, outBpl, src, w](int y0, int y1) noexcept {
        for (int y = y0; y < y1; ++y) {
            auto* dst = reinterpret_cast<QRgba64*>(outBase + qsizetype(y) * outBpl);
            const quint16* row = src + qsizetype(y) * w * 3;
            for (int x = 0; x < w; ++x)
                dst[x] = qRgba64(row[x * 3], row[x * 3 + 1], row[x * 3 + 2], 0xFFFF);
        }
    }, 16);
    return out;
}
#endif

}  // namespace

bool RawDevelopParams::isDefault() const { return *this == RawDevelopParams{}; }

int RawDevelopParams::libRawHighlightMode() const {
    if (highlight <= 0) return 0;   // 裁切
    return highlight < 40 ? 2 : 5;  // 混合 / 重建
}

bool RawDevelopParams::sameDecode(const RawDevelopParams& o) const {
    const auto source = [](WhiteBalance wb) { return wb == WhiteBalance::Auto; };   // 自定义也从拍摄时解
    return source(whiteBalance) == source(o.whiteBalance) && libRawHighlightMode() == o.libRawHighlightMode();
}

QVariantMap RawDevelopParams::toMap() const {
    static const char* kWb[] = {"asShot", "auto", "custom"};
    return {{QStringLiteral("whiteBalance"), QString::fromLatin1(kWb[int(whiteBalance)])},
            {QStringLiteral("temperature"), temperature},
            {QStringLiteral("tint"), tint},
            {QStringLiteral("highlight"), highlight},
            {QStringLiteral("exposure"), exposure},
            {QStringLiteral("denoise"), denoise},
            {QStringLiteral("sharpen"), sharpen}};
}

RawDevelopParams RawDevelopParams::fromMap(const QVariantMap& m) {
    RawDevelopParams p;
    const QString wb = m.value(QStringLiteral("whiteBalance")).toString();
    p.whiteBalance = wb == QLatin1String("auto") ? WhiteBalance::Auto
                   : wb == QLatin1String("custom") ? WhiteBalance::Custom : WhiteBalance::AsShot;
    p.temperature = std::clamp(m.value(QStringLiteral("temperature"), 5500.0).toDouble(), 2000.0, 12000.0);
    p.tint = std::clamp(m.value(QStringLiteral("tint"), 0.0).toDouble(), -100.0, 100.0);
    p.highlight = std::clamp(m.value(QStringLiteral("highlight"), 0).toInt(), 0, 100);
    p.exposure = std::clamp(m.value(QStringLiteral("exposure"), 0.0).toDouble(), -3.0, 3.0);
    p.denoise = std::clamp(m.value(QStringLiteral("denoise"), 0).toInt(), 0, 100);
    p.sharpen = std::clamp(m.value(QStringLiteral("sharpen"), 0).toInt(), 0, 100);
    return p;
}

bool isRawPath(const QString& path) {
    return isRawExtension(QFileInfo(path).suffix());
}

QImage decodeRaw(const QString& path, const RawDevelopParams& p, bool halfSize,
                 const std::atomic_bool* cancel, std::atomic_int* progress, QSize* fullSize) {
#if JANUS_HAS_LIBRAW
    if (progress) progress->store(0, std::memory_order_relaxed);
    ProgressSink sink{cancel, progress};
    detail::RawStreamHolder stream(path);
    auto raw = std::make_unique<LibRaw>();   // LibRaw 对象很大,别放栈上
    raw->set_progress_handler(&onProgress, &sink);
    if (stream.open(*raw) != LIBRAW_SUCCESS) return {};
    // 与 RawImageSource 同一道像素闸:按传感器缓冲算 unpack + 冲洗的峰值。
    if (!fitsDecodeWorkingSet(QSize(int(raw->imgdata.sizes.raw_width), int(raw->imgdata.sizes.raw_height)), 20))
        return {};
    if (fullSize) {
        const auto& s = raw->imgdata.sizes;
        *fullSize = (s.flip & 4) ? QSize(s.height, s.width) : QSize(s.width, s.height);
    }
    auto& params = raw->imgdata.params;
    params.output_bps = 16;
    params.half_size = halfSize ? 1 : 0;
    params.use_camera_wb = p.whiteBalance == RawDevelopParams::WhiteBalance::Auto ? 0 : 1;
    params.use_auto_wb = p.whiteBalance == RawDevelopParams::WhiteBalance::Auto ? 1 : 0;
    params.highlight = p.libRawHighlightMode();
    params.gamm[0] = 1.0 / 2.4;   // sRGB 曲线(图像层按 sRGB 线性化)
    params.gamm[1] = 12.92;
    if (raw->unpack() != LIBRAW_SUCCESS || stopped(cancel) || raw->dcraw_process() != LIBRAW_SUCCESS) return {};
    int status = LIBRAW_SUCCESS;
    libraw_processed_image_t* image = raw->dcraw_make_mem_image(&status);
    if (!image || status != LIBRAW_SUCCESS) {
        if (image) LibRaw::dcraw_clear_mem(image);
        return {};
    }
    QImage out = toRgba64(*image);
    LibRaw::dcraw_clear_mem(image);
    if (progress) progress->store(1000, std::memory_order_relaxed);
    return stopped(cancel) ? QImage() : out;
#else
    Q_UNUSED(path) Q_UNUSED(p) Q_UNUSED(halfSize) Q_UNUSED(cancel) Q_UNUSED(progress) Q_UNUSED(fullSize)
    return {};
#endif
}

QImage developDecoded(const QImage& decoded, const RawDevelopParams& p, double pixelScale,
                      const std::atomic_bool* cancel) {
    if (decoded.isNull()) return {};
    QImage out = decoded.format() == QImage::Format_RGBA64 ? decoded.copy()
                                                           : decoded.convertToFormat(QImage::Format_RGBA64);
    const int w = out.width(), h = out.height();

    // ---- 线性光里的逐像素:自定义白平衡、曝光、高光压缩 ----
    double gains[3] = {1, 1, 1};
    if (p.whiteBalance == RawDevelopParams::WhiteBalance::Custom) {
        double ref[3], target[3];
        kelvinToLinear(5500, ref);
        kelvinToLinear(p.temperature, target);
        for (int i = 0; i < 3; ++i) gains[i] = ref[i] / target[i];
        gains[1] *= 1.0 - p.tint / 250.0;   // 色调:正值减绿 = 偏品红
        const double g = gains[1];
        for (double& v : gains) v /= g;
    }
    const double exposure = std::exp2(p.exposure);
    const float strength = p.highlight / 100.0f;
    const float knee = 1.0f - 0.5f * strength;
    const bool pointwise = exposure != 1.0 || strength > 0 || gains[0] != 1 || gains[1] != 1 || gains[2] != 1;
    if (pointwise) {
        const auto& toLinear = srgb16ToLinearTable();
        constexpr int kSteps = 65535;
        const auto& toEncoded = linearToSrgb16Table();
        const float k[3] = {float(gains[0] * exposure), float(gains[1] * exposure), float(gains[2] * exposure)};
        // 高光:膝点以上渐近地压向 1,而不是一刀切掉(曝光加上去的亮部细节留得住)。
        const auto tone = [&](float v) {
            if (strength <= 0 || v <= knee) return std::min(v, 1.0f);
            const float span = 1.0f - knee;
            return knee + span * (1.0f - std::exp(-(v - knee) / span));
        };
        uchar* outBase = out.bits();
        const qsizetype outBpl = out.bytesPerLine();
        parallelFor(h, [&](int y) {
            if (stopped(cancel)) return;
            auto* row = reinterpret_cast<QRgba64*>(outBase + qsizetype(y) * outBpl);
            for (int x = 0; x < w; ++x) {
                const QRgba64 px = row[x];
                const quint16 c[3] = {px.red(), px.green(), px.blue()};
                quint16 o[3];
                for (int i = 0; i < 3; ++i)
                    o[i] = toEncoded[size_t(std::lround(tone(toLinear[c[i]] * k[i]) * kSteps))];
                row[x] = qRgba64(o[0], o[1], o[2], px.alpha());
            }
        });
    }
    if (stopped(cancel)) return {};
    if (p.denoise <= 0 && p.sharpen <= 0) return out;

    // ---- 亮度平面上的降噪(自引导滤波)和锐化(USM),差值加回三个通道,不动色彩 ----
    std::vector<float> y0(size_t(w) * h);
    parallelFor(h, [&](int y) {
        const auto* row = reinterpret_cast<const QRgba64*>(out.constScanLine(y));
        float* dst = y0.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x)
            dst[x] = (0.2126f * row[x].red() + 0.7152f * row[x].green() + 0.0722f * row[x].blue()) / 65535.0f;
    });
    std::vector<float> luma = y0;
    if (p.denoise > 0) {
        const int r = std::max(1, int(std::lround(2.0 * pixelScale)));
        const float d = p.denoise / 100.0f;
        const float eps = (0.004f + 0.04f * d) * (0.004f + 0.04f * d);
        std::vector<float> sq(luma.size());
        for (size_t i = 0; i < luma.size(); ++i) sq[i] = luma[i] * luma[i];
        const auto mean = boxBlur(luma, w, h, r);
        const auto meanSq = boxBlur(sq, w, h, r);
        std::vector<float> a(luma.size()), b(luma.size());
        for (size_t i = 0; i < luma.size(); ++i) {
            const float var = std::max(0.0f, meanSq[i] - mean[i] * mean[i]);
            a[i] = var / (var + eps);
            b[i] = mean[i] - a[i] * mean[i];
        }
        const auto ma = boxBlur(a, w, h, r), mb = boxBlur(b, w, h, r);
        for (size_t i = 0; i < luma.size(); ++i) luma[i] = ma[i] * luma[i] + mb[i];
    }
    if (stopped(cancel)) return {};
    if (p.sharpen > 0) {
        const int r = std::max(1, int(std::lround(1.0 * pixelScale)));
        const auto blurred = boxBlur(boxBlur(luma, w, h, r), w, h, r);
        const float amount = p.sharpen / 100.0f * 1.2f;
        for (size_t i = 0; i < luma.size(); ++i) luma[i] += amount * (luma[i] - blurred[i]);
    }
    uchar* outBase = out.bits();
    const qsizetype outBpl = out.bytesPerLine();
    parallelFor(h, [&](int y) {
        auto* row = reinterpret_cast<QRgba64*>(outBase + qsizetype(y) * outBpl);
        const float* before = y0.data() + size_t(y) * w;
        const float* after = luma.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            const float delta = (after[x] - before[x]) * 65535.0f;
            const auto q = [delta](quint16 v) { return quint16(std::clamp(std::lround(v + delta), 0L, 65535L)); };
            row[x] = qRgba64(q(row[x].red()), q(row[x].green()), q(row[x].blue()), row[x].alpha());
        }
    });
    return stopped(cancel) ? QImage() : out;
}

}  // namespace janus::core
