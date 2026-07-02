#include "ColorAdjustEngine.h"

#include <QtMath>

#include <algorithm>
#include <cmath>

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

namespace {

// 头文件文档中的标量管线，烘焙为单通道 256 级 LUT。
void buildLut(const Params& p, double gain, uchar* lut) {
    for (int i = 0; i < 256; ++i) {
        double v = i / 255.0 * gain;
        v += p.shadows / 100.0 * (1.0 - v) * (1.0 - v) * 0.5;
        v += p.highlights / 100.0 * v * v * 0.5;
        v += p.whites / 100.0 * v * v * v * 0.25;
        v += p.blacks / 100.0 * (1.0 - v) * (1.0 - v) * (1.0 - v) * 0.25;
        v += p.brightness / 100.0 * 0.5;
        v = (v - 0.5) * p.contrast + 0.5;
        v = qBound(0.0, v, 1.0);
        v = std::pow(v, 1.0 / p.gamma);
        lut[i] = static_cast<uchar>(qRound(qBound(0.0, v, 1.0) * 255.0));
    }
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

}  // namespace

void sampleCurve(const CurvePoints& pointsIn, uchar* lut) {
    // 规整：按 x 排序、夹取 0..1；<2 点恒等。
    CurvePoints pts = pointsIn;
    // 夹取 0..1 并去除重复/近重复 x(<1e-4):重复 x 会让 PCHIP 区间退化
    // 产生巨幅插值(Codex review 中级项)。
    for (QPointF& pt : pts) {
        pt.setX(qBound(0.0, pt.x(), 1.0));
        pt.setY(qBound(0.0, pt.y(), 1.0));
    }
    std::sort(pts.begin(), pts.end(),
              [](const QPointF& a, const QPointF& b) { return a.x() < b.x(); });
    for (int i = int(pts.size()) - 1; i > 0; --i) {
        if (pts[i].x() - pts[i - 1].x() < 1e-4) pts.removeAt(i);
    }
    if (pts.size() < 2) { identityLut(lut); return; }
    const int n = int(pts.size());

    // 单调 PCHIP（Fritsch–Carlson）：不越过控制点、无振铃。
    QVector<double> h(n - 1), delta(n - 1), m(n);
    for (int i = 0; i < n - 1; ++i) {
        h[i] = std::max(1e-6, pts[i + 1].x() - pts[i].x());
        delta[i] = (pts[i + 1].y() - pts[i].y()) / h[i];
    }
    m[0] = delta[0];
    m[n - 1] = delta[n - 2];
    for (int i = 1; i < n - 1; ++i) {
        if (delta[i - 1] * delta[i] <= 0.0) m[i] = 0.0;
        else {
            const double w1 = 2.0 * h[i] + h[i - 1];
            const double w2 = h[i] + 2.0 * h[i - 1];
            m[i] = (w1 + w2) / (w1 / delta[i - 1] + w2 / delta[i]);
        }
    }
    for (int i = 0; i < 256; ++i) {
        const double x = i / 255.0;
        double y;
        if (x <= pts.first().x())      y = pts.first().y();
        else if (x >= pts.last().x())  y = pts.last().y();
        else {
            int k = 0;
            while (k < n - 2 && x > pts[k + 1].x()) ++k;
            const double t = (x - pts[k].x()) / h[k];
            const double t2 = t * t, t3 = t2 * t;
            y = pts[k].y() * (2 * t3 - 3 * t2 + 1)
              + m[k] * h[k] * (t3 - 2 * t2 + t)
              + pts[k + 1].y() * (-2 * t3 + 3 * t2)
              + m[k + 1] * h[k] * (t3 - t2);
        }
        lut[i] = static_cast<uchar>(qRound(qBound(0.0, y, 1.0) * 255.0));
    }
}

QImage apply(const QImage& src, const Params& params) {
    if (src.isNull()) return {};
    if (params.isIdentity()) return src;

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
                    const double w = std::exp(-(dist * dist) / (2.0 * 30.0 * 30.0));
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
