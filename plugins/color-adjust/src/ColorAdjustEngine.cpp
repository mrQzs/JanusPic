#include <QCoreApplication>
#include "ColorAdjustEngine.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ImageFilterSimd.h"
#include "janus/core/Precision.h"
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <thread>
#include <vector>

namespace color_adjust {

bool Params::isIdentity() const noexcept {
    const bool hslZero = std::all_of(hsl.begin(), hsl.end(),
                                     [](const HslShift& s) { return s.isZero(); });
    return brightness == 0 && temperature == 0 && tint == 0
           && shadows == 0 && highlights == 0
           && whites == 0 && blacks == 0
           && clarity == 0 && vibrance == 0
           && sharpen == 0 && denoise == 0
           && curveRgb.isEmpty() && curveR.isEmpty()
           && curveG.isEmpty() && curveB.isEmpty()
           && hslZero
           && qFuzzyCompare(contrast, 1.0)
           && qFuzzyCompare(gamma, 1.0)
           && qFuzzyCompare(saturation, 1.0);
}

namespace detail {

namespace {
const std::vector<float>& hslWeightTableF32() {
    static const auto table = [] {
        std::vector<float> t(1801);
        for (size_t i = 0; i < t.size(); ++i) {
            const double d = double(i) * 0.1;
            t[i] = static_cast<float>(std::exp(-(d * d) / (2.0 * 30.0 * 30.0)));
        }
        return t;
    }();
    return table;
}
}  // namespace

double hslDomainWeight(double dist) {
    constexpr double kStep = 0.1;
    static const auto lut = [] {
        std::vector<double> t(1801);
        for (size_t i = 0; i < t.size(); ++i) {
            const double d = double(i) * kStep;
            t[i] = std::exp(-(d * d) / (2.0 * 30.0 * 30.0));
        }
        return t;
    }();
    return lut[size_t(dist / kStep + 0.5)];
}

}  // namespace detail

namespace {

inline int plannedColorChunks(int w, int h) noexcept {
    if (w < 1 || h < 1) return 1;
    const int hw = std::clamp(janus::base::nestedWorkerLimit(), 1, 64);
    if (hw <= 1 || qint64(w) * h < (qint64(1) << 15)) return 1;
    return std::clamp(std::min(hw, std::max(w, h) / 16), 1, hw);
}

template <typename Fn>
void parallelRows(int totalRows, int chunks, Fn&& fn) {
    if (totalRows < 1) return;
    const int k = std::clamp(chunks, 1, totalRows);
    if (k == 1) {
        fn(0, totalRows);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(size_t(k - 1));
    struct Joiner {
        std::vector<std::thread>& threads;
        ~Joiner() {
            for (auto& th : threads) {
                if (th.joinable()) th.join();
            }
        }
    } joiner{pool};
    const int base = totalRows / k;
    const int rem  = totalRows % k;
    int pos = 0;
    for (int i = 0; i < k - 1; ++i) {
        const int len = base + (i < rem ? 1 : 0);
        pool.emplace_back(fn, pos, pos + len);
        pos += len;
    }
    fn(pos, totalRows);
}

double toneScalar(const Params& p, double gain, double v01) {
    double v = v01 * gain;
    v += p.shadows / 100.0 * (1.0 - v) * (1.0 - v) * 0.5;
    v += p.highlights / 100.0 * v * v * 0.5;
    v += p.whites / 100.0 * v * v * v * 0.25;
    v += p.blacks / 100.0 * (1.0 - v) * (1.0 - v) * (1.0 - v) * 0.25;
    v += p.brightness / 100.0 * 0.5;
    v = (v - 0.5) * p.contrast + 0.5;
    v = qBound(0.0, v, 1.0);
    v = std::pow(v, 1.0 / p.gamma);
    return qBound(0.0, v, 1.0);
}

void buildLut(const Params& p, double gain, uchar* lut) {
    for (int i = 0; i < 256; ++i)
        lut[i] = static_cast<uchar>(qRound(toneScalar(p, gain, i / 255.0) * 255.0));
}

void buildDeepLut(const Params& p, double gain, quint16* lut) {
    for (int i = 0; i < 65536; ++i)
        lut[i] = static_cast<quint16>(qRound(toneScalar(p, gain, i / 65535.0) * 65535.0));
}

void identityLut(uchar* lut) {
    for (int i = 0; i < 256; ++i) lut[i] = uchar(i);
}

void composeLut(const uchar* outer, const uchar* inner, uchar* lut) {
    for (int i = 0; i < 256; ++i) lut[i] = inner[outer[i]];
}

void unsharpInPlace(QImage& base, int radius, double amount) {
    if (radius < 1 || qFuzzyIsNull(amount)) return;
    const QImage blurred = janus::core::boxBlurRgb3Pass(base, radius);
    janus::core::unsharpMaskRgbInPlace(base, blurred, amount);
}

struct ActiveHslBand {
    float center = 0.0f;
    float hueScale = 0.0f;
    float satScale = 0.0f;
    float lightScale = 0.0f;
};

int extractActiveHslBands(const std::array<HslShift, 8>& hsl, ActiveHslBand (&out)[8]) noexcept {
    int count = 0;
    for (size_t k = 0; k < 8; ++k) {
        if (hsl[k].isZero()) continue;
        out[count++] = {
            static_cast<float>(kHslCenters[k]),
            static_cast<float>(hsl[k].hue) * (30.0f / 100.0f),
            static_cast<float>(hsl[k].saturation) * 0.01f,
            static_cast<float>(hsl[k].lightness) * (0.25f / 100.0f),
        };
    }
    return count;
}

// Fast branch-minimal float RGB(0..1) <-> HSL(h in 0..360) with zero CRT std::fmod calls.
inline void rgbToHslF(float r, float g, float b, float& h, float& s, float& l) noexcept {
    const float mx = std::max(r, std::max(g, b));
    const float mn = std::min(r, std::min(g, b));
    l = (mx + mn) * 0.5f;
    const float d = mx - mn;
    if (d <= 1e-6f) {
        h = 0.0f;
        s = 0.0f;
        return;
    }
    const float denom = (l > 0.5f) ? (2.0f - mx - mn) : (mx + mn);
    s = denom > 1e-6f ? (d / denom) : 0.0f;
    float hh = 0.0f;
    if (mx == r) {
        hh = (g - b) / d;
        if (hh < 0.0f) hh += 6.0f;
    } else if (mx == g) {
        hh = (b - r) / d + 2.0f;
    } else {
        hh = (r - g) / d + 4.0f;
    }
    h = hh * 60.0f;
}

inline float hueToRgbF(float p, float q, float t) noexcept {
    if (t < 0.0f) t += 1.0f;
    else if (t > 1.0f) t -= 1.0f;
    if (t < (1.0f / 6.0f)) return p + (q - p) * 6.0f * t;
    if (t < 0.5f)          return q;
    if (t < (2.0f / 3.0f)) return p + (q - p) * ((2.0f / 3.0f) - t) * 6.0f;
    return p;
}

inline void hslToRgbF(float h, float s, float l, float& r, float& g, float& b) noexcept {
    if (s <= 1e-6f) {
        r = g = b = l;
        return;
    }
    const float q = (l < 0.5f) ? (l * (1.0f + s)) : (l + s - l * s);
    const float p = 2.0f * l - q;
    const float hn = h * (1.0f / 360.0f);
    r = hueToRgbF(p, q, hn + (1.0f / 3.0f));
    g = hueToRgbF(p, q, hn);
    b = hueToRgbF(p, q, hn - (1.0f / 3.0f));
}

inline void applyHslBandsF(float& rn, float& gn, float& bn,
                           const ActiveHslBand* bands, int bandCount,
                           const float* weightLut) noexcept {
    float hh = 0.0f, ss = 0.0f, ll = 0.0f;
    rgbToHslF(rn, gn, bn, hh, ss, ll);
    if (ss < 0.02f) return;

    float dH = 0.0f, mulS = 1.0f, dL = 0.0f, wSum = 0.0f;
    for (int k = 0; k < bandCount; ++k) {
        float dist = std::fabs(hh - bands[k].center);
        if (dist > 180.0f) dist = 360.0f - dist;
        const float w = weightLut[static_cast<size_t>(dist * 10.0f + 0.5f)];
        if (w < 1e-3f) continue;
        dH   += w * bands[k].hueScale;
        mulS += w * bands[k].satScale;
        dL   += w * bands[k].lightScale;
        wSum += w;
    }
    if (wSum > 0.0f) {
        hh += dH;
        while (hh < 0.0f)    hh += 360.0f;
        while (hh >= 360.0f) hh -= 360.0f;
        ss = std::clamp(ss * std::max(0.0f, mulS), 0.0f, 1.0f);
        ll = std::clamp(ll + dL, 0.0f, 1.0f);
        hslToRgbF(hh, ss, ll, rn, gn, bn);
    }
}

inline int roundClampNonNeg(float v, float maxVal) noexcept {
    if (!(v > 0.0f)) return 0;
    if (v >= maxVal) return static_cast<int>(maxVal);
    const float f = std::floor(v);
    return static_cast<int>(f) + ((v - f >= 0.5f) ? 1 : 0);
}

class CurveSampler {
public:
    explicit CurveSampler(const CurvePoints& pointsIn) {
        CurvePoints pts = pointsIn;
        for (QPointF& pt : pts) {
            pt.setX(qBound(0.0, pt.x(), 1.0));
            pt.setY(qBound(0.0, pt.y(), 1.0));
        }
        std::sort(pts.begin(), pts.end(),
                  [](const QPointF& a, const QPointF& b) { return a.x() < b.x(); });
        for (int i = int(pts.size()) - 1; i > 0; --i) {
            if (pts[i].x() - pts[i - 1].x() < 1e-4) pts.removeAt(i);
        }
        if (pts.size() < 2) return;
        m_identity = false;
        m_pts = pts;
        const int n = int(pts.size());
        m_h.resize(n - 1);
        m_m.resize(n);
        QVector<double> delta(n - 1);
        for (int i = 0; i < n - 1; ++i) {
            m_h[i] = std::max(1e-6, pts[i + 1].x() - pts[i].x());
            delta[i] = (pts[i + 1].y() - pts[i].y()) / m_h[i];
        }
        m_m[0] = delta[0];
        m_m[n - 1] = delta[n - 2];
        for (int i = 1; i < n - 1; ++i) {
            if (delta[i - 1] * delta[i] <= 0.0) m_m[i] = 0.0;
            else {
                const double w1 = 2.0 * m_h[i] + m_h[i - 1];
                const double w2 = m_h[i] + 2.0 * m_h[i - 1];
                m_m[i] = (w1 + w2) / (w1 / delta[i - 1] + w2 / delta[i]);
            }
        }
    }

    bool isIdentity() const noexcept { return m_identity; }

    double eval(double x) const {
        if (m_identity) return x;
        if (x <= m_pts.first().x()) return m_pts.first().y();
        if (x >= m_pts.last().x())  return m_pts.last().y();
        const int n = int(m_pts.size());
        int k = 0;
        while (k < n - 2 && x > m_pts[k + 1].x()) ++k;
        const double t = (x - m_pts[k].x()) / m_h[k];
        const double t2 = t * t, t3 = t2 * t;
        return m_pts[k].y() * (2 * t3 - 3 * t2 + 1)
             + m_m[k] * m_h[k] * (t3 - 2 * t2 + t)
             + m_pts[k + 1].y() * (-2 * t3 + 3 * t2)
             + m_m[k + 1] * m_h[k] * (t3 - t2);
    }

private:
    bool            m_identity = true;
    CurvePoints     m_pts;
    QVector<double> m_h, m_m;
};

}  // namespace

void sampleCurve(const CurvePoints& pointsIn, uchar* lut) {
    const CurveSampler curve(pointsIn);
    if (curve.isIdentity()) { identityLut(lut); return; }
    for (int i = 0; i < 256; ++i)
        lut[i] = static_cast<uchar>(
            qRound(qBound(0.0, curve.eval(i / 255.0), 1.0) * 255.0));
}

namespace {

QImage applyDeep(const QImage& working, const Params& params) {
    std::vector<quint16> lutR(65536), lutG(65536), lutB(65536);
    buildDeepLut(params, 1.0 + params.temperature / 200.0, lutR.data());
    buildDeepLut(params, 1.0 + params.tint / 200.0,        lutG.data());
    buildDeepLut(params, 1.0 - params.temperature / 200.0, lutB.data());

    if (!params.curveRgb.isEmpty() || !params.curveR.isEmpty()
        || !params.curveG.isEmpty() || !params.curveB.isEmpty()) {
        const CurveSampler main(params.curveRgb);
        const auto composeInto = [&main](const CurvePoints& chanPts, quint16* lut) {
            const CurveSampler chan(chanPts);
            if (main.isIdentity() && chan.isIdentity()) return;
            for (int i = 0; i < 65536; ++i) {
                const double x = lut[i] / 65535.0;
                const double y = chan.eval(qBound(0.0, main.eval(x), 1.0));
                lut[i] = static_cast<quint16>(qRound(qBound(0.0, y, 1.0) * 65535.0));
            }
        };
        composeInto(params.curveR, lutR.data());
        composeInto(params.curveG, lutG.data());
        composeInto(params.curveB, lutB.data());
    }

    ActiveHslBand activeBands[8];
    const int activeBandCount = extractActiveHslBands(params.hsl, activeBands);
    const bool anyHsl = activeBandCount > 0;
    const bool resaturate = !qFuzzyCompare(params.saturation, 1.0) || params.vibrance != 0;
    const float satF = static_cast<float>(params.saturation);
    const float vibScale = static_cast<float>(params.vibrance) * 0.01f;
    const bool hasVib = (params.vibrance != 0);
    const float* weightLut = anyHsl ? detail::hslWeightTableF32().data() : nullptr;

    QImage out = working;
    const int w = out.width();
    const int h = out.height();
    uchar* outBase = out.bits();  // Pre-detach before worker threads
    const qsizetype outBpl = out.bytesPerLine();
    const quint16* pLutR = lutR.data();
    const quint16* pLutG = lutG.data();
    const quint16* pLutB = lutB.data();
    const int chunks = plannedColorChunks(w, h);

    parallelRows(h, chunks, [outBase, outBpl, w, pLutR, pLutG, pLutB,
                             anyHsl, activeBands, activeBandCount, weightLut,
                             resaturate, satF, hasVib, vibScale](int y0, int y1) noexcept {
        constexpr float kInv65535 = 1.0f / 65535.0f;
        for (int y = y0; y < y1; ++y) {
            auto* line = reinterpret_cast<QRgba64*>(outBase + qsizetype(y) * outBpl);
            if (!anyHsl && !resaturate) {
                for (int x = 0; x < w; ++x) {
                    const QRgba64 px = line[x];
                    line[x] = qRgba64(pLutR[px.red()], pLutG[px.green()], pLutB[px.blue()], px.alpha());
                }
                continue;
            }
            for (int x = 0; x < w; ++x) {
                const QRgba64 px = line[x];
                float r = static_cast<float>(pLutR[px.red()]);
                float g = static_cast<float>(pLutG[px.green()]);
                float b = static_cast<float>(pLutB[px.blue()]);

                if (anyHsl) {
                    float rn = r * kInv65535, gn = g * kInv65535, bn = b * kInv65535;
                    applyHslBandsF(rn, gn, bn, activeBands, activeBandCount, weightLut);
                    r = rn * 65535.0f; g = gn * 65535.0f; b = bn * 65535.0f;
                }

                if (resaturate) {
                    const float luma = 0.299f * r + 0.587f * g + 0.114f * b;
                    float f = satF;
                    if (hasVib) {
                        const float mx = std::max(r, std::max(g, b));
                        const float mn = std::min(r, std::min(g, b));
                        const float satLevel = std::clamp((mx - mn) * kInv65535, 0.0f, 1.0f);
                        const float vib = std::clamp(1.0f + vibScale * (1.0f - satLevel), 0.0f, 2.0f);
                        f = std::clamp(f * vib, 0.0f, 4.0f);
                    }
                    r = luma + (r - luma) * f;
                    g = luma + (g - luma) * f;
                    b = luma + (b - luma) * f;
                }
                line[x] = qRgba64(static_cast<quint16>(roundClampNonNeg(r, 65535.0f)),
                                  static_cast<quint16>(roundClampNonNeg(g, 65535.0f)),
                                  static_cast<quint16>(roundClampNonNeg(b, 65535.0f)),
                                  px.alpha());
            }
        }
    });

    if (params.clarity != 0) {
        const int radius = std::max(2, std::min(out.width(), out.height()) / 48);
        unsharpInPlace(out, radius, params.clarity / 100.0 * 0.55);
    }
    if (params.sharpen > 0) {
        unsharpInPlace(out, 1, params.sharpen / 100.0 * 0.8);
    }
    if (params.denoise > 0) {
        const QImage soft = janus::core::boxBlurRgb3Pass(out, 1);
        janus::core::lerpRgbInPlace(out, soft, params.denoise / 100.0 * 0.6);
    }
    return out;
}

}  // namespace

QImage apply(const QImage& src, const Params& params) {
    if (src.isNull()) return {};
    if (params.isIdentity()) return src;

    if (janus::core::isDeepColor(src))
        return applyDeep(janus::core::toWorkingFormat(src), params);

    uchar lutR[256], lutG[256], lutB[256];
    buildLut(params, 1.0 + params.temperature / 200.0, lutR);
    buildLut(params, 1.0 + params.tint / 200.0,        lutG);
    buildLut(params, 1.0 - params.temperature / 200.0, lutB);

    if (!params.curveRgb.isEmpty() || !params.curveR.isEmpty()
        || !params.curveG.isEmpty() || !params.curveB.isEmpty()) {
        uchar main[256], chan[256], composed[256];
        sampleCurve(params.curveRgb, main);
        sampleCurve(params.curveR, chan);
        composeLut(main, chan, composed);
        composeLut(lutR, composed, lutR);
        sampleCurve(params.curveG, chan);
        composeLut(main, chan, composed);
        composeLut(lutG, composed, lutG);
        sampleCurve(params.curveB, chan);
        composeLut(main, chan, composed);
        composeLut(lutB, composed, lutB);
    }

    ActiveHslBand activeBands[8];
    const int activeBandCount = extractActiveHslBands(params.hsl, activeBands);
    const bool anyHsl = activeBandCount > 0;
    const bool resaturate = !qFuzzyCompare(params.saturation, 1.0) || params.vibrance != 0;
    const float satF = static_cast<float>(params.saturation);
    const float vibScale = static_cast<float>(params.vibrance) * 0.01f;
    const bool hasVib = (params.vibrance != 0);
    const float* weightLut = anyHsl ? detail::hslWeightTableF32().data() : nullptr;

    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    const int w = out.width();
    const int h = out.height();
    uchar* outBase = out.bits();  // Pre-detach before worker threads
    const qsizetype outBpl = out.bytesPerLine();
    const uchar* pLutR = lutR;
    const uchar* pLutG = lutG;
    const uchar* pLutB = lutB;
    const int chunks = plannedColorChunks(w, h);

    parallelRows(h, chunks, [outBase, outBpl, w, pLutR, pLutG, pLutB,
                             anyHsl, activeBands, activeBandCount, weightLut,
                             resaturate, satF, hasVib, vibScale](int y0, int y1) noexcept {
        constexpr float kInv255 = 1.0f / 255.0f;
        for (int y = y0; y < y1; ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(outBase + qsizetype(y) * outBpl);
            if (!anyHsl && !resaturate) {
                for (int x = 0; x < w; ++x) {
                    const QRgb px = line[x];
                    line[x] = qRgba(pLutR[qRed(px)], pLutG[qGreen(px)], pLutB[qBlue(px)], qAlpha(px));
                }
                continue;
            }
            for (int x = 0; x < w; ++x) {
                const QRgb px = line[x];
                float r = static_cast<float>(pLutR[qRed(px)]);
                float g = static_cast<float>(pLutG[qGreen(px)]);
                float b = static_cast<float>(pLutB[qBlue(px)]);

                if (anyHsl) {
                    float rn = r * kInv255, gn = g * kInv255, bn = b * kInv255;
                    applyHslBandsF(rn, gn, bn, activeBands, activeBandCount, weightLut);
                    r = rn * 255.0f; g = gn * 255.0f; b = bn * 255.0f;
                }

                if (resaturate) {
                    const float luma = 0.299f * r + 0.587f * g + 0.114f * b;
                    float f = satF;
                    if (hasVib) {
                        const float mx = std::max(r, std::max(g, b));
                        const float mn = std::min(r, std::min(g, b));
                        const float satLevel = std::clamp((mx - mn) * kInv255, 0.0f, 1.0f);
                        const float vib = std::clamp(1.0f + vibScale * (1.0f - satLevel), 0.0f, 2.0f);
                        f = std::clamp(f * vib, 0.0f, 4.0f);
                    }
                    r = luma + (r - luma) * f;
                    g = luma + (g - luma) * f;
                    b = luma + (b - luma) * f;
                }
                line[x] = qRgba(roundClampNonNeg(r, 255.0f),
                                roundClampNonNeg(g, 255.0f),
                                roundClampNonNeg(b, 255.0f),
                                qAlpha(px));
            }
        }
    });

    if (params.clarity != 0) {
        const int radius = std::max(2, std::min(out.width(), out.height()) / 48);
        unsharpInPlace(out, radius, params.clarity / 100.0 * 0.55);
    }
    if (params.sharpen > 0) {
        unsharpInPlace(out, 1, params.sharpen / 100.0 * 0.8);
    }
    if (params.denoise > 0) {
        const QImage soft = janus::core::boxBlurRgb3Pass(out, 1);
        janus::core::lerpRgbInPlace(out, soft, params.denoise / 100.0 * 0.6);
    }
    return out;
}

QVector<WbPreset> wbPresets() {
    return {
        {qtTrId("自动"),   8,   0},
        {qtTrId("日光"),  12,   2},
        {qtTrId("阴天"),  24,   4},
        {qtTrId("钨丝灯"), -42, 6},
        {qtTrId("荧光灯"), -18, 18},
        {qtTrId("闪光灯"), 16, -2},
    };
}

QVector<BuiltinPreset> builtinPresets() {
    auto make = [](int ex, int co, int hi, int sh, int wh, int bl, int cl,
                   int vi, int sa, int temp, int tint) {
        Params p;
        p.brightness = ex;
        p.contrast = co >= 0 ? 1.0 + co / 100.0 : 1.0 + co / 200.0;
        p.highlights = hi;
        p.shadows = sh;
        p.whites = wh;
        p.blacks = bl;
        p.clarity = cl;
        p.vibrance = vi;
        p.saturation = qMax(0.0, 1.0 + sa / 100.0);
        p.temperature = temp;
        p.tint = tint;
        return p;
    };
    return {
        {qtTrId("自动"), make(12, 10, -28, 22, 0, -6, 16, 20, 6, 8, 0)},
        {qtTrId("原始"), Params{}},
        {qtTrId("人像"), make(8, 4, -14, 16, 0, 0, -10, 14, 0, 6, 4)},
        {qtTrId("风景"), make(6, 18, -22, 14, 0, 0, 28, 32, 10, 2, 0)},
        {qtTrId("胶片"), make(4, -8, -10, 28, 0, 0, 6, 8, -6, 10, 6)},
        {qtTrId("黑白"), make(6, 22, -16, 18, 0, 0, 24, -100, -100, 0, 0)},
        {qtTrId("青橙"), make(6, 16, -18, 20, 0, 0, 14, 24, 8, 14, -6)},
        {qtTrId("褪色"), make(10, -18, -6, 34, 0, 22, -6, -14, -18, 6, 4)},
    };
}

void neutralizeFromSample(const QColor& sample, int* tempOut, int* tintOut) {
    const double r = sample.redF(), g = sample.greenF(), b = sample.blueF();
    const double avg = (r + g + b) / 3.0;
    if (tempOut) {
        const double t = avg > 0.001 ? (b - r) / (2.0 * avg) * 200.0 : 0.0;
        *tempOut = qBound(-100, qRound(t), 100);
    }
    if (tintOut) {
        const double t = avg > 0.001 ? (avg - g) / avg * 200.0 : 0.0;
        *tintOut = qBound(-100, qRound(t), 100);
    }
}

}  // namespace color_adjust
