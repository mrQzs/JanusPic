#include "ColorAdjustEngine.h"

#include "janus/core/Precision.h"   // 16e:isDeepColor/toWorkingFormat 分派

#include <QtMath>

#include <algorithm>
#include <cmath>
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

// 片P5:HSL 域权重查表(替换逐像素 std::exp——最坏 8 域全开时 8 次/px,
// 12.6MP 即 1 亿次;基准对照 color/hsl8-worst 见 docs/perf/2026-07-07-
// optimization-eval.md)。0.1° 量化:|dw/dd|=d/900·w 峰值 ~0.0202/°(d=30),
// 半步 0.05° → |Δw|≤~1.0e-3,精度契约(≤2e-3,tColorAdjustEngine::
// hslWeightLutMatchesExp)细扫钉死;表 1801 项 ×8B=14KB,首调一次构建。
// dist 由调用方保证 ∈[0,180](色相距离取劣弧),索引不会越界。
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

// 头文件文档中的标量管线——16e:唯一浮点核(设计 D3),8/16 两端采样器
// 共用同一份数学,杜绝双路径语义漂移。0..1 入出。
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

// 8-bit 采样器:烘焙 256 级 LUT(行为与历史实现逐值一致)。
void buildLut(const Params& p, double gain, uchar* lut) {
    for (int i = 0; i < 256; ++i)
        lut[i] = static_cast<uchar>(qRound(toneScalar(p, gain, i / 255.0) * 255.0));
}

// 16-bit 采样器:65536 级直索引 LUT(quint16,无插值——量化台阶即 16-bit
// LSB,无色带;8-bit 源升 16(v×257)的求值点 x=v/255 与 256 表重合)。
void buildDeepLut(const Params& p, double gain, quint16* lut) {
    for (int i = 0; i < 65536; ++i)
        lut[i] = static_cast<quint16>(qRound(toneScalar(p, gain, i / 65535.0) * 65535.0));
}

void identityLut(uchar* lut) {
    for (int i = 0; i < 256; ++i) lut[i] = uchar(i);
}

// lut = inner ∘ outer（先 outer 再 inner）。
void composeLut(const uchar* outer, const uchar* inner, uchar* lut) {
    for (int i = 0; i < 256; ++i) lut[i] = inner[outer[i]];
}

// 单趟水平+垂直滑动窗口盒式模糊 ×3 ≈ 高斯（clarity/sharpen/denoise 用）。
QImage boxBlur(const QImage& src, int radius) {
    if (radius < 1 || src.isNull()) return src;
    QImage img = src;
    const int w = img.width(), h = img.height();
    QImage tmp(w, h, QImage::Format_ARGB32);
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < h; ++y) {
            const QRgb* in = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            QRgb* out = reinterpret_cast<QRgb*>(tmp.scanLine(y));
            int sr = 0, sg = 0, sb = 0;
            const int win = 2 * radius + 1;
            for (int x = -radius; x <= radius; ++x) {
                const QRgb px = in[std::clamp(x, 0, w - 1)];
                sr += qRed(px); sg += qGreen(px); sb += qBlue(px);
            }
            for (int x = 0; x < w; ++x) {
                out[x] = qRgb(sr / win, sg / win, sb / win);
                const QRgb add = in[std::clamp(x + radius + 1, 0, w - 1)];
                const QRgb sub = in[std::clamp(x - radius, 0, w - 1)];
                sr += qRed(add) - qRed(sub);
                sg += qGreen(add) - qGreen(sub);
                sb += qBlue(add) - qBlue(sub);
            }
        }
        for (int x = 0; x < w; ++x) {
            int sr = 0, sg = 0, sb = 0;
            const int win = 2 * radius + 1;
            for (int y = -radius; y <= radius; ++y) {
                const QRgb px = reinterpret_cast<const QRgb*>(
                    tmp.constScanLine(std::clamp(y, 0, h - 1)))[x];
                sr += qRed(px); sg += qGreen(px); sb += qBlue(px);
            }
            for (int y = 0; y < h; ++y) {
                reinterpret_cast<QRgb*>(img.scanLine(y))[x] =
                    qRgb(sr / win, sg / win, sb / win);
                const QRgb add = reinterpret_cast<const QRgb*>(
                    tmp.constScanLine(std::clamp(y + radius + 1, 0, h - 1)))[x];
                const QRgb sub = reinterpret_cast<const QRgb*>(
                    tmp.constScanLine(std::clamp(y - radius, 0, h - 1)))[x];
                sr += qRed(add) - qRed(sub);
                sg += qGreen(add) - qGreen(sub);
                sb += qBlue(add) - qBlue(sub);
            }
        }
    }
    return img;
}

void unsharpInPlace(QImage& base, int radius, double amount) {
    if (radius < 1 || qFuzzyIsNull(amount)) return;
    const QImage blurred = boxBlur(base, radius);
    const int w = base.width(), h = base.height();
    for (int y = 0; y < h; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(base.scanLine(y));
        const QRgb* blr = reinterpret_cast<const QRgb*>(blurred.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p = row[x], q = blr[x];
            const int r = qRed(p)   + int(std::lround((qRed(p)   - qRed(q))   * amount));
            const int g = qGreen(p) + int(std::lround((qGreen(p) - qGreen(q)) * amount));
            const int b = qBlue(p)  + int(std::lround((qBlue(p)  - qBlue(q))  * amount));
            row[x] = qRgba(std::clamp(r, 0, 255), std::clamp(g, 0, 255),
                           std::clamp(b, 0, 255), qAlpha(p));
        }
    }
}

// RGB(0..1) ↔ HSL（h 度 0..360）。
void rgbToHsl(double r, double g, double b, double* h, double* s, double* l) {
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    *l = (mx + mn) / 2.0;
    if (qFuzzyCompare(mx, mn)) { *h = 0.0; *s = 0.0; return; }
    const double d = mx - mn;
    *s = *l > 0.5 ? d / (2.0 - mx - mn) : d / (mx + mn);
    if (mx == r)      *h = std::fmod((g - b) / d + 6.0, 6.0);
    else if (mx == g) *h = (b - r) / d + 2.0;
    else              *h = (r - g) / d + 4.0;
    *h *= 60.0;
}

double hueToRgb(double p, double q, double t) {
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 1.0 / 2.0) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

void hslToRgb(double h, double s, double l, double* r, double* g, double* b) {
    if (qFuzzyIsNull(s)) { *r = *g = *b = l; return; }
    const double q = l < 0.5 ? l * (1.0 + s) : l + s - l * s;
    const double p = 2.0 * l - q;
    const double hn = h / 360.0;
    *r = hueToRgb(p, q, hn + 1.0 / 3.0);
    *g = hueToRgb(p, q, hn);
    *b = hueToRgb(p, q, hn - 1.0 / 3.0);
}

// 单调 PCHIP(Fritsch–Carlson)求值器——16e 提取:规整(排序/夹取/去重)
// 与插值只有一份,8-bit(256 级)与 16-bit(65536 级)采样共用。
// 不越过控制点、无振铃;重复/近重复 x(<1e-4)去除防区间退化(Codex 中级项)。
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
        if (pts.size() < 2) return;   // identity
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

// ---- 16e:16-bit 空间域(与 8-bit 版逐行同构,quint16 通道 quint32 累加;
// radius≤min(w,h)/48 → 窗口 ≤2r+1,65535×win 远离 2^32 回绕)----
// 注意:模糊结果为 RGB-only 临时图(alpha 恒写 65535)——仅供 USM/降噪读
// RGB 差值,最终 alpha 一律从原像素回写;勿把返回值当完整图使用(Codex
// 16e 建议项:helper 语义显式化防误用)。

QImage boxBlurDeep(const QImage& src, int radius) {
    if (radius < 1 || src.isNull()) return src;
    QImage img = src;
    const int w = img.width(), h = img.height();
    QImage tmp(w, h, QImage::Format_RGBA64);
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < h; ++y) {
            const auto* in = reinterpret_cast<const QRgba64*>(img.constScanLine(y));
            auto* out = reinterpret_cast<QRgba64*>(tmp.scanLine(y));
            quint32 sr = 0, sg = 0, sb = 0;
            const int win = 2 * radius + 1;
            for (int x = -radius; x <= radius; ++x) {
                const QRgba64 px = in[std::clamp(x, 0, w - 1)];
                sr += px.red(); sg += px.green(); sb += px.blue();
            }
            for (int x = 0; x < w; ++x) {
                out[x] = qRgba64(quint16(sr / win), quint16(sg / win),
                                 quint16(sb / win), 65535);
                const QRgba64 add = in[std::clamp(x + radius + 1, 0, w - 1)];
                const QRgba64 sub = in[std::clamp(x - radius, 0, w - 1)];
                sr += add.red()   - sub.red();
                sg += add.green() - sub.green();
                sb += add.blue()  - sub.blue();
            }
        }
        for (int x = 0; x < w; ++x) {
            quint32 sr = 0, sg = 0, sb = 0;
            const int win = 2 * radius + 1;
            for (int y = -radius; y <= radius; ++y) {
                const QRgba64 px = reinterpret_cast<const QRgba64*>(
                    tmp.constScanLine(std::clamp(y, 0, h - 1)))[x];
                sr += px.red(); sg += px.green(); sb += px.blue();
            }
            for (int y = 0; y < h; ++y) {
                reinterpret_cast<QRgba64*>(img.scanLine(y))[x] =
                    qRgba64(quint16(sr / win), quint16(sg / win),
                            quint16(sb / win), 65535);
                const QRgba64 add = reinterpret_cast<const QRgba64*>(
                    tmp.constScanLine(std::clamp(y + radius + 1, 0, h - 1)))[x];
                const QRgba64 sub = reinterpret_cast<const QRgba64*>(
                    tmp.constScanLine(std::clamp(y - radius, 0, h - 1)))[x];
                sr += add.red()   - sub.red();
                sg += add.green() - sub.green();
                sb += add.blue()  - sub.blue();
            }
        }
    }
    return img;
}

void unsharpDeepInPlace(QImage& base, int radius, double amount) {
    if (radius < 1 || qFuzzyIsNull(amount)) return;
    const QImage blurred = boxBlurDeep(base, radius);
    const int w = base.width(), h = base.height();
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(base.scanLine(y));
        const auto* blr = reinterpret_cast<const QRgba64*>(blurred.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgba64 p = row[x], q = blr[x];
            const int r = p.red()   + int(std::lround((int(p.red())   - int(q.red()))   * amount));
            const int g = p.green() + int(std::lround((int(p.green()) - int(q.green())) * amount));
            const int b = p.blue()  + int(std::lround((int(p.blue())  - int(q.blue()))  * amount));
            row[x] = qRgba64(quint16(std::clamp(r, 0, 65535)),
                             quint16(std::clamp(g, 0, 65535)),
                             quint16(std::clamp(b, 0, 65535)), p.alpha());
        }
    }
}

// 16-bit 主管线:与 8-bit apply 逐段同构——65536 级直索引 LUT(单一浮点核
// 采样)、曲线函数组合、HSL 八域/饱和在 0..65535 域逐像素浮点、空间域 deep 版。
QImage applyDeep(const QImage& working, const Params& params) {
    std::vector<quint16> lutR(65536), lutG(65536), lutB(65536);
    buildDeepLut(params, 1.0 + params.temperature / 200.0, lutR.data());
    buildDeepLut(params, 1.0 + params.tint / 200.0,        lutG.data());
    buildDeepLut(params, 1.0 - params.temperature / 200.0, lutB.data());

    if (!params.curveRgb.isEmpty() || !params.curveR.isEmpty()
        || !params.curveG.isEmpty() || !params.curveB.isEmpty()) {
        const CurveSampler main(params.curveRgb);
        // 与 8-bit 组合语义一致:f(v) = chan(main(base(v))),函数组合直接
        // 作用于 65536 级表,无中间表量化。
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

    const bool anyHsl = std::any_of(params.hsl.begin(), params.hsl.end(),
                                    [](const HslShift& s) { return !s.isZero(); });
    const bool resaturate = !qFuzzyCompare(params.saturation, 1.0)
                            || params.vibrance != 0;

    QImage out = working;   // 隐式共享,scanLine 首写 detach
    for (int y = 0; y < out.height(); ++y) {
        auto* line = reinterpret_cast<QRgba64*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const QRgba64 px = line[x];
            double r = lutR[px.red()];
            double g = lutG[px.green()];
            double b = lutB[px.blue()];

            if (anyHsl) {
                double hh, ss, ll;
                double rn = r / 65535.0, gn = g / 65535.0, bn = b / 65535.0;
                rgbToHsl(rn, gn, bn, &hh, &ss, &ll);
                double dH = 0.0, mulS = 1.0, dL = 0.0, wSum = 0.0;
                if (ss >= 0.02)   // 灰像素不归任何色域(与 8-bit 同)
                for (int k = 0; k < 8; ++k) {
                    const HslShift& sft = params.hsl[size_t(k)];
                    if (sft.isZero()) continue;
                    double dist = std::fabs(hh - kHslCenters[size_t(k)]);
                    dist = std::min(dist, 360.0 - dist);
                    const double w = detail::hslDomainWeight(dist);   // 片P5:查表
                    if (w < 1e-3) continue;
                    dH += w * sft.hue / 100.0 * 30.0;
                    mulS += w * sft.saturation / 100.0;
                    dL += w * sft.lightness / 100.0 * 0.25;
                    wSum += w;
                }
                if (wSum > 0.0) {
                    hh = std::fmod(hh + dH + 360.0, 360.0);
                    ss = qBound(0.0, ss * std::max(0.0, mulS), 1.0);
                    ll = qBound(0.0, ll + dL, 1.0);
                    hslToRgb(hh, ss, ll, &rn, &gn, &bn);
                    r = rn * 65535.0; g = gn * 65535.0; b = bn * 65535.0;
                }
            }

            if (resaturate) {
                const double luma = 0.299 * r + 0.587 * g + 0.114 * b;   // Rec.601(同 8-bit)
                double f = params.saturation;
                if (params.vibrance != 0) {
                    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
                    const double satLevel = qBound(0.0, (mx - mn) / 65535.0, 1.0);
                    const double vib = qBound(
                        0.0, 1.0 + params.vibrance / 100.0 * (1.0 - satLevel), 2.0);
                    f = qBound(0.0, f * vib, 4.0);
                }
                r = luma + (r - luma) * f;
                g = luma + (g - luma) * f;
                b = luma + (b - luma) * f;
            }
            line[x] = qRgba64(quint16(qRound(qBound(0.0, r, 65535.0))),
                              quint16(qRound(qBound(0.0, g, 65535.0))),
                              quint16(qRound(qBound(0.0, b, 65535.0))),
                              px.alpha());
        }
    }

    if (params.clarity != 0) {
        const int radius = std::max(2, std::min(out.width(), out.height()) / 48);
        unsharpDeepInPlace(out, radius, params.clarity / 100.0 * 0.55);
    }
    if (params.sharpen > 0)
        unsharpDeepInPlace(out, 1, params.sharpen / 100.0 * 0.8);
    if (params.denoise > 0) {
        const QImage soft = boxBlurDeep(out, 1);
        const double mix = params.denoise / 100.0 * 0.6;
        for (int y = 0; y < out.height(); ++y) {
            auto* row = reinterpret_cast<QRgba64*>(out.scanLine(y));
            const auto* sr = reinterpret_cast<const QRgba64*>(soft.constScanLine(y));
            for (int x = 0; x < out.width(); ++x) {
                const auto lerp = [mix](int a, int b) {
                    return quint16(std::lround(a + (b - a) * mix));
                };
                row[x] = qRgba64(lerp(row[x].red(),   sr[x].red()),
                                 lerp(row[x].green(), sr[x].green()),
                                 lerp(row[x].blue(),  sr[x].blue()),
                                 row[x].alpha());
            }
        }
    }
    return out;
}

}  // namespace

QImage apply(const QImage& src, const Params& params) {
    if (src.isNull()) return {};
    if (params.isIdentity()) return src;

    // 16e 分派:高位深源(RGBA64/RGBX64/Grayscale16 …)统一到 RGBA64 工作
    // 格式走 16-bit 管线;其余走既有 8-bit 路径(代码不动,回归零风险)。
    if (janus::core::isDeepColor(src))
        return applyDeep(janus::core::toWorkingFormat(src), params);

    // 色温/色调以通道增益进入管线：暖 = R 增 B 减，绿 = G 增。
    uchar lutR[256], lutG[256], lutB[256];
    buildLut(params, 1.0 + params.temperature / 200.0, lutR);
    buildLut(params, 1.0 + params.tint / 200.0,        lutG);
    buildLut(params, 1.0 - params.temperature / 200.0, lutB);

    // 曲线 LUT：主曲线后接单通道曲线，与基础 LUT 组合为单趟查表。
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

    const bool anyHsl = std::any_of(params.hsl.begin(), params.hsl.end(),
                                    [](const HslShift& s) { return !s.isZero(); });
    const bool resaturate = !qFuzzyCompare(params.saturation, 1.0)
                            || params.vibrance != 0;

    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const QRgb px = line[x];
            double r = lutR[qRed(px)];
            double g = lutG[qGreen(px)];
            double b = lutB[qBlue(px)];

            if (anyHsl) {
                double hh, ss, ll;
                double rn = r / 255.0, gn = g / 255.0, bn = b / 255.0;
                rgbToHsl(rn, gn, bn, &hh, &ss, &ll);
                double dH = 0.0, mulS = 1.0, dL = 0.0, wSum = 0.0;
                // 无色相像素(灰)不属于任何色域:s≈0 时 h 无定义,
                // 不得归入红域(Codex review 中级项)。
                if (ss >= 0.02)
                for (int k = 0; k < 8; ++k) {
                    const HslShift& sft = params.hsl[size_t(k)];
                    if (sft.isZero()) continue;
                    double dist = std::fabs(hh - kHslCenters[size_t(k)]);
                    dist = std::min(dist, 360.0 - dist);
                    const double w = detail::hslDomainWeight(dist);   // 片P5:查表
                    if (w < 1e-3) continue;
                    dH += w * sft.hue / 100.0 * 30.0;
                    mulS += w * sft.saturation / 100.0;   // -100 → 完全去饱和
                    dL += w * sft.lightness / 100.0 * 0.25;
                    wSum += w;
                }
                if (wSum > 0.0) {
                    hh = std::fmod(hh + dH + 360.0, 360.0);
                    ss = qBound(0.0, ss * std::max(0.0, mulS), 1.0);
                    ll = qBound(0.0, ll + dL, 1.0);
                    hslToRgb(hh, ss, ll, &rn, &gn, &bn);
                    r = rn * 255.0; g = gn * 255.0; b = bn * 255.0;
                }
            }

            if (resaturate) {
                // Rec.601 亮度锚点混合：sat=0 灰化，>1 增饱和。
                const double luma = 0.299 * r + 0.587 * g + 0.114 * b;
                double f = params.saturation;
                if (params.vibrance != 0) {
                    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
                    const double satLevel = qBound(0.0, (mx - mn) / 255.0, 1.0);
                    // vibrance 因子夹 [0,2],总倍率夹 [0,4]:防 sat(≤3)×vib
                    // 组合外推剪切偏色(Codex review 中级项)。
                    const double vib = qBound(
                        0.0, 1.0 + params.vibrance / 100.0 * (1.0 - satLevel), 2.0);
                    f = qBound(0.0, f * vib, 4.0);
                }
                r = luma + (r - luma) * f;
                g = luma + (g - luma) * f;
                b = luma + (b - luma) * f;
            }
            line[x] = qRgba(qRound(qBound(0.0, r, 255.0)),
                            qRound(qBound(0.0, g, 255.0)),
                            qRound(qBound(0.0, b, 255.0)),
                            qAlpha(px));
        }
    }

    // 空间域：清晰度（大半径 USM，负值柔化）/ 锐化 / 降噪。
    if (params.clarity != 0) {
        const int radius = std::max(2, std::min(out.width(), out.height()) / 48);
        unsharpInPlace(out, radius, params.clarity / 100.0 * 0.55);
    }
    if (params.sharpen > 0)
        unsharpInPlace(out, 1, params.sharpen / 100.0 * 0.8);
    if (params.denoise > 0) {
        const QImage soft = boxBlur(out, 1);
        const double mix = params.denoise / 100.0 * 0.6;
        for (int y = 0; y < out.height(); ++y) {
            QRgb* row = reinterpret_cast<QRgb*>(out.scanLine(y));
            const QRgb* sr = reinterpret_cast<const QRgb*>(soft.constScanLine(y));
            for (int x = 0; x < out.width(); ++x) {
                const auto lerp = [mix](int a, int b) {
                    return int(std::lround(a + (b - a) * mix));
                };
                row[x] = qRgba(lerp(qRed(row[x]), qRed(sr[x])),
                               lerp(qGreen(row[x]), qGreen(sr[x])),
                               lerp(qBlue(row[x]), qBlue(sr[x])),
                               qAlpha(row[x]));
            }
        }
    }
    return out;
}

QVector<WbPreset> wbPresets() {
    // 设计 color.js wbPresets 转录（“自定义”不预置数值，由滑杆现值承担）。
    return {
        {QStringLiteral("自动"),   8,   0},
        {QStringLiteral("日光"),  12,   2},
        {QStringLiteral("阴天"),  24,   4},
        {QStringLiteral("钨丝灯"), -42, 6},
        {QStringLiteral("荧光灯"), -18, 18},
        {QStringLiteral("闪光灯"), 16, -2},
    };
}

QVector<BuiltinPreset> builtinPresets() {
    // 设计 color.js PRESETS 转录：exposure→brightness，contrast(±100)→倍率。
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
        {QStringLiteral("自动"), make(12, 10, -28, 22, 0, -6, 16, 20, 6, 8, 0)},
        {QStringLiteral("原始"), Params{}},
        {QStringLiteral("人像"), make(8, 4, -14, 16, 0, 0, -10, 14, 0, 6, 4)},
        {QStringLiteral("风景"), make(6, 18, -22, 14, 0, 0, 28, 32, 10, 2, 0)},
        {QStringLiteral("胶片"), make(4, -8, -10, 28, 0, 0, 6, 8, -6, 10, 6)},
        {QStringLiteral("黑白"), make(6, 22, -16, 18, 0, 0, 24, -100, -100, 0, 0)},
        {QStringLiteral("青橙"), make(6, 16, -18, 20, 0, 0, 14, 24, 8, 14, -6)},
        {QStringLiteral("褪色"), make(10, -18, -6, 34, 0, 22, -6, -14, -18, 6, 4)},
    };
}

void neutralizeFromSample(const QColor& sample, int* tempOut, int* tintOut) {
    // 中性灰假设 R=G=B：以偏差反推补偿增益（引擎 1±v/200 模型的逆）。
    const double r = sample.redF(), g = sample.greenF(), b = sample.blueF();
    const double avg = (r + g + b) / 3.0;
    if (tempOut) {
        // 暖增益作用 R/B 对称：temp/200 ≈ (b - r) / (2·avg)。
        const double t = avg > 0.001 ? (b - r) / (2.0 * avg) * 200.0 : 0.0;
        *tempOut = qBound(-100, qRound(t), 100);
    }
    if (tintOut) {
        const double t = avg > 0.001 ? (avg - g) / avg * 200.0 : 0.0;
        *tintOut = qBound(-100, qRound(t), 100);
    }
}

}  // namespace color_adjust
