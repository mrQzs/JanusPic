#include "LensCorrection.h"

#include <QColorSpace>
#include <QtConcurrentMap>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace lens {

namespace {

constexpr double kFullFrameDiagonalMm = 43.266615305567875;   // hypot(36, 24)

struct Geometry {
    double cx = 0, cy = 0;
    double hugin = 1;   // 每像素多少 Hugin 单位(畸变、色差)
    double pa = 1;      // 每像素多少 pa 单位(暗角)
    double zoom = 1;
};

Geometry geometryFor(const Profile& p, double crop, QSize size) {
    Geometry g;
    g.cx = (size.width() - 1) / 2.0;
    g.cy = (size.height() - 1) / 2.0;
    const double mmPerPx = kFullFrameDiagonalMm / std::max(crop, 0.1) / std::hypot(size.width(), size.height());
    const double calibDiagonal = kFullFrameDiagonalMm / p.calibCrop;
    const double halfShort = calibDiagonal / std::sqrt(1.0 + p.calibAspect * p.calibAspect) / 2.0;
    g.hugin = mmPerPx / halfShort;
    g.pa = mmPerPx / (calibDiagonal / 2.0);
    return g;
}

// rd / ru(lensfun 的模型把未畸变半径映射到畸变半径)。
double distortionFactor(const Profile& p, double ru) {
    const double* k = p.distortion;
    const double r2 = ru * ru;
    switch (p.distortionModel) {
    case DistortionModel::Poly3:  return 1.0 - k[0] + k[0] * r2;
    case DistortionModel::Poly5:  return 1.0 + k[0] * r2 + k[1] * r2 * r2;
    case DistortionModel::PTLens: return k[0] * r2 * ru + k[1] * r2 + k[2] * ru + 1.0 - k[0] - k[1] - k[2];
    case DistortionModel::None:   break;
    }
    return 1.0;
}

double tcaFactor(const Profile& p, double r, bool red) {
    const double* t = p.tca;
    if (p.tcaModel == TcaModel::Linear) return red ? t[0] : t[1];
    if (p.tcaModel == TcaModel::Poly3)
        return red ? t[4] * r * r + t[2] * r + t[0] : t[5] * r * r + t[3] * r + t[1];
    return 1.0;
}

QPointF distorted(const Profile& p, const Geometry& g, bool distortion, double x, double y) {
    const double dx = (x - g.cx) / g.zoom, dy = (y - g.cy) / g.zoom;
    const double s = distortion ? distortionFactor(p, std::hypot(dx, dy) * g.hugin) : 1.0;
    return {g.cx + dx * s, g.cy + dy * s};
}

float srgbToLinear(float v) {
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}
float linearToSrgb(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

struct Argb32 {
    using Pixel = QRgb;
    static constexpr float kMax = 255.0f;
    static void read(Pixel px, float* c) { c[0] = qRed(px); c[1] = qGreen(px); c[2] = qBlue(px); c[3] = qAlpha(px); }
    static Pixel write(const float* c) {
        const auto q = [](float v) { return int(std::lround(std::clamp(v, 0.0f, kMax))); };
        return qRgba(q(c[0]), q(c[1]), q(c[2]), q(c[3]));
    }
};
struct Rgba64 {
    using Pixel = QRgba64;
    static constexpr float kMax = 65535.0f;
    static void read(Pixel px, float* c) { c[0] = px.red(); c[1] = px.green(); c[2] = px.blue(); c[3] = px.alpha(); }
    static Pixel write(const float* c) {
        const auto q = [](float v) { return quint16(std::lround(std::clamp(v, 0.0f, kMax))); };
        return QRgba64::fromRgba64(q(c[0]), q(c[1]), q(c[2]), q(c[3]));
    }
};

template <typename F>
void bilinear(const QImage& img, double x, double y, float* out) {
    const int w = img.width(), h = img.height();
    x = std::clamp(x, 0.0, double(w - 1));
    y = std::clamp(y, 0.0, double(h - 1));
    const int x0 = int(x), y0 = int(y);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float fx = float(x - x0), fy = float(y - y0);
    const auto* r0 = reinterpret_cast<const typename F::Pixel*>(img.constScanLine(y0));
    const auto* r1 = reinterpret_cast<const typename F::Pixel*>(img.constScanLine(y1));
    float a[4], b[4], c[4], d[4];
    F::read(r0[x0], a);
    F::read(r0[x1], b);
    F::read(r1[x0], c);
    F::read(r1[x1], d);
    for (int i = 0; i < 4; ++i)
        out[i] = (a[i] * (1 - fx) + b[i] * fx) * (1 - fy) + (c[i] * (1 - fx) + d[i] * fx) * fy;
}

template <typename F>
QImage run(const QImage& src, const Profile& p, const Settings& s, const std::atomic_bool* cancel) {
    Geometry g = geometryFor(p, s.crop, src.size());
    const bool distortion = s.distortion && p.hasDistortion();
    const bool tca = s.tca && p.hasTca();
    double vig[3] = {0, 0, 0};
    if (s.vignetting && p.hasVignetting) std::copy(std::begin(p.vignetting), std::end(p.vignetting), vig);
    else if (s.vignetting && s.manualVignette > 0) vig[0] = -0.6 * std::clamp(s.manualVignette, 0.0, 1.0);
    const bool vignetting = vig[0] != 0 || vig[1] != 0 || vig[2] != 0;
    g.zoom = distortion ? autoScale(p, s, src.size()) : 1.0;

    // 暗角在线性光下乘:编码值 → 线性、线性 → 编码值都查表(只在开了暗角时建)。
    constexpr int kLinearSteps = 65535;
    std::vector<float> toLinear, toEncoded;
    if (vignetting) {
        const int n = int(F::kMax) + 1;
        toLinear.resize(size_t(n));
        for (int i = 0; i < n; ++i) toLinear[size_t(i)] = srgbToLinear(i / F::kMax);
        toEncoded.resize(kLinearSteps + 1);
        for (int i = 0; i <= kLinearSteps; ++i) toEncoded[size_t(i)] = linearToSrgb(float(i) / kLinearSteps) * F::kMax;
    }

    QImage out(src.size(), src.format());
    out.setColorSpace(src.colorSpace());
    out.setDotsPerMeterX(src.dotsPerMeterX());
    out.setDotsPerMeterY(src.dotsPerMeterY());
    std::vector<int> rows(size_t(src.height()));
    std::iota(rows.begin(), rows.end(), 0);
    std::atomic_bool stopped{false};
    QtConcurrent::blockingMap(rows, [&](int y) {
        if (stopped.load(std::memory_order_relaxed)) return;
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            stopped.store(true);
            return;
        }
        auto* line = reinterpret_cast<typename F::Pixel*>(out.scanLine(y));
        float c[4], tmp[4];
        for (int x = 0; x < src.width(); ++x) {
            const QPointF gpt = distorted(p, g, distortion, x, y);
            bilinear<F>(src, gpt.x(), gpt.y(), c);
            if (tca) {
                const double gx = gpt.x() - g.cx, gy = gpt.y() - g.cy;
                const double r = std::hypot(gx, gy) * g.hugin;
                const double fr = tcaFactor(p, r, true), fb = tcaFactor(p, r, false);
                bilinear<F>(src, g.cx + gx * fr, g.cy + gy * fr, tmp);
                c[0] = tmp[0];
                bilinear<F>(src, g.cx + gx * fb, g.cy + gy * fb, tmp);
                c[2] = tmp[2];
            }
            if (vignetting) {
                const double r = std::hypot(gpt.x() - g.cx, gpt.y() - g.cy) * g.pa;
                const double r2 = r * r;
                const double v = 1.0 + vig[0] * r2 + vig[1] * r2 * r2 + vig[2] * r2 * r2 * r2;
                const float gain = v > 0.05 ? float(1.0 / v) : 20.0f;
                for (int i = 0; i < 3; ++i) {
                    const int idx = std::clamp(int(std::lround(c[i])), 0, int(F::kMax));
                    const float lin = std::min(toLinear[size_t(idx)] * gain, 1.0f);
                    c[i] = toEncoded[size_t(std::lround(lin * kLinearSteps))];
                }
            }
            line[x] = F::write(c);
        }
    });
    if (stopped.load()) return {};
    return out;
}

}  // namespace

double autoScale(const Profile& p, const Settings& s, QSize size) {
    if (!s.distortion || !p.hasDistortion() || size.isEmpty()) return 1.0;
    Geometry g = geometryFor(p, s.crop, size);
    const double w = size.width(), h = size.height();
    std::vector<QPointF> border;
    constexpr int kSteps = 32;
    for (int i = 0; i <= kSteps; ++i) {
        const double t = double(i) / kSteps;
        border.push_back({t * (w - 1), 0});
        border.push_back({t * (w - 1), h - 1});
        border.push_back({0, t * (h - 1)});
        border.push_back({w - 1, t * (h - 1)});
    }
    const auto inside = [&](double zoom) {
        g.zoom = zoom;
        for (const QPointF& b : border) {
            const QPointF src = distorted(p, g, true, b.x(), b.y());
            if (src.x() < -0.5 || src.y() < -0.5 || src.x() > w - 0.5 || src.y() > h - 0.5) return false;
        }
        return true;
    };
    double lo = 0.25, hi = 4.0;
    if (!inside(hi)) return 1.0;   // 参数异常:不缩放
    for (int i = 0; i < 40; ++i) {
        const double mid = (lo + hi) / 2;
        (inside(mid) ? hi : lo) = mid;
    }
    return hi;
}

QImage correct(const QImage& source, const Profile& profile, const Settings& settings,
               const std::atomic_bool* cancel) {
    if (source.isNull()) return {};
    if (source.format() == QImage::Format_RGBA64) return run<Rgba64>(source, profile, settings, cancel);
    if (source.depth() > 32) return run<Rgba64>(source.convertToFormat(QImage::Format_RGBA64), profile, settings, cancel);
    const QImage argb = source.format() == QImage::Format_ARGB32 ? source
                                                                 : source.convertToFormat(QImage::Format_ARGB32);
    return run<Argb32>(argb, profile, settings, cancel);
}

}  // namespace lens
