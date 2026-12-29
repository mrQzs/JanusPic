#include "janus/core/DisplayColorLut3D.h"

#include <QCryptographicHash>
#include <QFloat16>
#include <QImage>
#include <QMutex>
#include <QMutexLocker>
#include <QRgba64>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace janus::core {
namespace {

constexpr float kSdrRefWhiteNits = 203.0f;

inline float pqToLinearRef(float n) noexcept {
    n = std::clamp(n, 0.0f, 1.0f);
    constexpr float m1 = 2610.0f / 16384.0f;
    constexpr float m2 = (2523.0f / 4096.0f) * 128.0f;
    constexpr float c1 = 3424.0f / 4096.0f;
    constexpr float c2 = (2413.0f / 4096.0f) * 32.0f;
    constexpr float c3 = (2392.0f / 4096.0f) * 32.0f;
    const float np = std::pow(n, 1.0f / m2);
    const float num = std::max(0.0f, np - c1);
    const float den = c2 - c3 * np;
    if (den <= 1e-7f) return 10000.0f / kSdrRefWhiteNits;
    const float linear01 = std::pow(num / den, 1.0f / m1);
    return (linear01 * 10000.0f) / kSdrRefWhiteNits;
}

inline float hlgToLinearRef(float e) noexcept {
    e = std::clamp(e, 0.0f, 1.0f);
    constexpr float a = 0.17883277f;
    constexpr float b = 0.28466892f;
    constexpr float c = 0.55991073f;
    const float linear = (e <= 0.5f)
        ? ((e * e) / 3.0f)
        : ((std::exp((e - c) / a) + b) / 12.0f);
    return linear * 4.0f;
}

inline void bt2020ToRec709Linear(float& r, float& g, float& b) noexcept {
    const float nr =  1.6604910f * r - 0.5876411f * g - 0.0728499f * b;
    const float ng = -0.1245505f * r + 1.1328999f * g - 0.0083494f * b;
    const float nb = -0.0181508f * r - 0.1005789f * g + 1.1187297f * b;
    r = std::max(0.0f, nr);
    g = std::max(0.0f, ng);
    b = std::max(0.0f, nb);
}

inline float toneMapScalar(float x, ToneMapMode mode) noexcept {
    if (!std::isfinite(x) || x <= 0.0f) return 0.0f;
    switch (mode) {
    case ToneMapMode::Aces: {
        constexpr float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
        const float den = x * (c * x + d) + e;
        return den > 0.0f ? std::clamp((x * (a * x + b)) / den, 0.0f, 1.0f) : 0.0f;
    }
    case ToneMapMode::Reinhard:
        return std::clamp(x / (1.0f + x), 0.0f, 1.0f);
    case ToneMapMode::Linear:
        return std::clamp(x, 0.0f, 1.0f);
    }
    return std::clamp(x, 0.0f, 1.0f);
}

inline quint16 linearToSrgb16(float c) noexcept {
    c = std::clamp(c, 0.0f, 1.0f);
    const float enc = (c <= 0.0031308f)
        ? (12.92f * c)
        : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    return quint16(std::clamp(int(std::lround(enc * 65535.0f)), 0, 65535));
}

quint64 computeLutCacheKey(const QColorSpace& srcCs,
                           HdrTransfer transfer,
                           const DisplayColorSettings& settings,
                           const QColorSpace& targetCs,
                           const FloatPreviewOptions& floatOpts) {
    QCryptographicHash hasher(QCryptographicHash::Blake2b_160);
    const auto feedInt = [&](int v) {
        hasher.addData(QByteArrayView(reinterpret_cast<const char*>(&v), sizeof(v)));
    };
    const auto feedFloat = [&](float v) {
        hasher.addData(QByteArrayView(reinterpret_cast<const char*>(&v), sizeof(v)));
    };
    feedInt(int(srcCs.primaries()));
    feedInt(int(srcCs.transferFunction()));
    hasher.addData(srcCs.iccProfile());
    feedInt(int(transfer));
    feedInt(settings.iccEnabled ? 1 : 0);
    feedInt(settings.hdrToneMapToSdr ? 1 : 0);
    feedInt(int(settings.hdrToneMapMode));
    feedInt(int(targetCs.primaries()));
    feedInt(int(targetCs.transferFunction()));
    hasher.addData(targetCs.iccProfile());
    if (transfer == HdrTransfer::LinearFloat) {
        feedFloat(floatOpts.exposureEv);
        feedInt(int(floatOpts.channel));
    }
    const QByteArray digest = hasher.result();
    quint64 token = 0;
    std::memcpy(&token, digest.constData(), sizeof(token));
    return token == 0 ? 1ULL : token;
}

struct LutCacheSlot {
    quint64             key = 0;
    quint64             lastTick = 0;
    DisplayLut3DPayload payload;
};

QMutex& lutCacheMutex() {
    static QMutex m;
    return m;
}

std::array<LutCacheSlot, 4>& lutCacheRing() {
    static std::array<LutCacheSlot, 4> ring;
    return ring;
}

}  // namespace

DisplayLut3DPayload bakeDisplayColorLut3D(const QColorSpace& sourceSpace,
                                          HdrTransfer transfer,
                                          const DisplayColorSettings& settings,
                                          const DisplayProfileInfo& monitor,
                                          const FloatPreviewOptions& floatOpts) {
    const QColorSpace srgb(QColorSpace::SRgb);
    const QColorSpace targetCs = (settings.iccEnabled && monitor.customIcc
                                  && !monitor.fallback && monitor.colorSpace.isValidTarget())
        ? monitor.colorSpace
        : srgb;
    const QColorSpace srcCs = (sourceSpace.isValid()
                               && sourceSpace.colorModel() == QColorSpace::ColorModel::Rgb)
        ? sourceSpace
        : srgb;

    if (transfer == HdrTransfer::Sdr && (!settings.iccEnabled || srcCs == targetCs)) {
        return {};
    }

    const quint64 token = computeLutCacheKey(srcCs, transfer, settings, targetCs, floatOpts);
    {
        QMutexLocker lock(&lutCacheMutex());
        auto& ring = lutCacheRing();
        static quint64 s_tick = 0;
        for (auto& slot : ring) {
            if (slot.key == token && !slot.payload.rgba16fBytes.isEmpty()) {
                slot.lastTick = ++s_tick;
                return slot.payload;
            }
        }
    }

    constexpr int N = DisplayLut3DPayload::kEdgeSize;
    constexpr int kStrideX = DisplayLut3DPayload::kSliceStrideX;
    QImage lattice(N, N * N, QImage::Format_RGBA64);
    if (lattice.isNull()) return {};

    const ToneMapMode tm = settings.hdrToneMapToSdr ? settings.hdrToneMapMode : ToneMapMode::Linear;
    const auto srcPrimaries = sourceSpace.isValid() ? sourceSpace.primaries() : QColorSpace::Primaries::SRgb;
    const bool isBt2020 = (srcPrimaries == QColorSpace::Primaries::Bt2020);
    const float expScale = (transfer == HdrTransfer::LinearFloat)
        ? std::pow(2.0f, std::clamp(floatOpts.exposureEv, -6.0f, 6.0f))
        : 1.0f;

    for (int bz = 0; bz < N; ++bz) {
        const float bf = float(bz) / float(N - 1);
        for (int gy = 0; gy < N; ++gy) {
            const float gf = float(gy) / float(N - 1);
            auto* row = reinterpret_cast<QRgba64*>(lattice.scanLine(bz * N + gy));
            for (int rx = 0; rx < N; ++rx) {
                const float rf = float(rx) / float(N - 1);
                if (transfer == HdrTransfer::Sdr) {
                    row[rx] = qRgba64(quint16((rx * 65535 + 16) / 32),
                                      quint16((gy * 65535 + 16) / 32),
                                      quint16((bz * 65535 + 16) / 32),
                                      65535);
                } else if (transfer == HdrTransfer::Pq || transfer == HdrTransfer::Hlg) {
                    float lr = (transfer == HdrTransfer::Pq) ? pqToLinearRef(rf) : hlgToLinearRef(rf);
                    float lg = (transfer == HdrTransfer::Pq) ? pqToLinearRef(gf) : hlgToLinearRef(gf);
                    float lb = (transfer == HdrTransfer::Pq) ? pqToLinearRef(bf) : hlgToLinearRef(bf);
                    if (isBt2020) bt2020ToRec709Linear(lr, lg, lb);
                    row[rx] = qRgba64(linearToSrgb16(toneMapScalar(lr, tm)),
                                      linearToSrgb16(toneMapScalar(lg, tm)),
                                      linearToSrgb16(toneMapScalar(lb, tm)),
                                      65535);
                } else {
                    float lr = rf * expScale;
                    float lg = gf * expScale;
                    float lb = bf * expScale;
                    if (floatOpts.channel == PreviewChannel::Red)        { lg = lr; lb = lr; }
                    else if (floatOpts.channel == PreviewChannel::Green) { lr = lg; lb = lg; }
                    else if (floatOpts.channel == PreviewChannel::Blue)  { lr = lb; lg = lb; }
                    else if (floatOpts.channel == PreviewChannel::Luminance) {
                        const float y = 0.2126f * lr + 0.7152f * lg + 0.0722f * lb;
                        lr = lg = lb = y;
                    }
                    row[rx] = qRgba64(linearToSrgb16(toneMapScalar(lr, tm)),
                                      linearToSrgb16(toneMapScalar(lg, tm)),
                                      linearToSrgb16(toneMapScalar(lb, tm)),
                                      65535);
                }
            }
        }
    }

    if (transfer == HdrTransfer::Sdr) {
        lattice.setColorSpace(srcCs);
    } else if (!isBt2020 && srcPrimaries != QColorSpace::Primaries::SRgb
               && srcPrimaries != QColorSpace::Primaries::Custom) {
        const QColorSpace tagged(srcPrimaries, QColorSpace::TransferFunction::SRgb);
        lattice.setColorSpace(tagged.isValid() ? tagged : srgb);
    } else {
        lattice.setColorSpace(srgb);
    }

    if (settings.iccEnabled && lattice.colorSpace().isValid() && lattice.colorSpace() != targetCs) {
        QImage converted = lattice.convertedToColorSpace(targetCs);
        if (!converted.isNull()) {
            lattice = (converted.format() == QImage::Format_RGBA64)
                ? std::move(converted)
                : converted.convertToFormat(QImage::Format_RGBA64);
        }
    }

    DisplayLut3DPayload out;
    out.edgeSize = N;
    out.isIdentity = false;
    out.cacheToken = token;
    out.rgba16fBytes.resize(qsizetype(DisplayLut3DPayload::kStripWidth)
                            * DisplayLut3DPayload::kStripHeight * 4 * qsizetype(sizeof(qfloat16)));
    auto* dst = reinterpret_cast<qfloat16*>(out.rgba16fBytes.data());
    constexpr float kInv65535 = 1.0f / 65535.0f;

    for (int gy = 0; gy < N; ++gy) {
        qfloat16* dstRow = dst + qsizetype(gy) * DisplayLut3DPayload::kStripWidth * 4;
        for (int bz = 0; bz < N; ++bz) {
            const auto* srcRow = reinterpret_cast<const QRgba64*>(lattice.constScanLine(bz * N + gy));
            qfloat16* sliceDst = dstRow + qsizetype(bz * kStrideX) * 4;
            const auto writeTexel = [&](int slot, const QRgba64& px) noexcept {
                sliceDst[slot * 4 + 0] = qfloat16(px.red()   * kInv65535);
                sliceDst[slot * 4 + 1] = qfloat16(px.green() * kInv65535);
                sliceDst[slot * 4 + 2] = qfloat16(px.blue()  * kInv65535);
                sliceDst[slot * 4 + 3] = qfloat16(1.0f);
            };
            writeTexel(0, srcRow[0]);
            for (int rx = 0; rx < N; ++rx) {
                writeTexel(rx + 1, srcRow[rx]);
            }
            writeTexel(N + 1, srcRow[N - 1]);
        }
    }

    {
        QMutexLocker lock(&lutCacheMutex());
        auto& ring = lutCacheRing();
        static quint64 s_insertTick = 0;
        LutCacheSlot* victim = &ring[0];
        for (auto& slot : ring) {
            if (slot.key == 0 || slot.lastTick < victim->lastTick)
                victim = &slot;
        }
        victim->key = token;
        victim->lastTick = ++s_insertTick;
        victim->payload = out;
    }
    return out;
}

void evalDisplayLut3DTrilinear(const DisplayLut3DPayload& lut,
                               float r, float g, float b,
                               float* outR, float* outG, float* outB) noexcept {
    r = std::clamp(r, 0.0f, 1.0f);
    g = std::clamp(g, 0.0f, 1.0f);
    b = std::clamp(b, 0.0f, 1.0f);
    if (lut.isIdentity || lut.rgba16fBytes.isEmpty()) {
        if (outR) *outR = r;
        if (outG) *outG = g;
        if (outB) *outB = b;
        return;
    }
    constexpr int N = DisplayLut3DPayload::kEdgeSize;
    constexpr int kStrideX = DisplayLut3DPayload::kSliceStrideX;
    constexpr int kW = DisplayLut3DPayload::kStripWidth;
    const auto* tex = reinterpret_cast<const qfloat16*>(lut.rgba16fBytes.constData());

    const float rf = r * float(N - 1);
    const float gf = g * float(N - 1);
    const float bf = b * float(N - 1);
    const int r0 = std::min(int(rf), N - 2), r1 = r0 + 1;
    const int g0 = std::min(int(gf), N - 2), g1 = g0 + 1;
    const int b0 = std::min(int(bf), N - 2), b1 = b0 + 1;
    const float fr = rf - float(r0);
    const float fg = gf - float(g0);
    const float fb = bf - float(b0);

    const auto sample = [&](int rx, int gy, int bz, int ch) noexcept -> float {
        const qsizetype idx = (qsizetype(gy) * kW + qsizetype(bz * kStrideX + rx + 1)) * 4 + ch;
        return float(tex[idx]);
    };

    const auto interpChannel = [&](int ch) noexcept -> float {
        const float c000 = sample(r0, g0, b0, ch);
        const float c100 = sample(r1, g0, b0, ch);
        const float c010 = sample(r0, g1, b0, ch);
        const float c110 = sample(r1, g1, b0, ch);
        const float c001 = sample(r0, g0, b1, ch);
        const float c101 = sample(r1, g0, b1, ch);
        const float c011 = sample(r0, g1, b1, ch);
        const float c111 = sample(r1, g1, b1, ch);
        const float c00 = c000 + (c100 - c000) * fr;
        const float c10 = c010 + (c110 - c010) * fr;
        const float c01 = c001 + (c101 - c001) * fr;
        const float c11 = c011 + (c111 - c011) * fr;
        const float c0 = c00 + (c10 - c00) * fg;
        const float c1 = c01 + (c11 - c01) * fg;
        return std::clamp(c0 + (c1 - c0) * fb, 0.0f, 1.0f);
    };

    if (outR) *outR = interpChannel(0);
    if (outG) *outG = interpChannel(1);
    if (outB) *outB = interpChannel(2);
}

}  // namespace janus::core
