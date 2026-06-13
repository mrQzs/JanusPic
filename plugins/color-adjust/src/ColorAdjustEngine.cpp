#include "ColorAdjustEngine.h"

#include <QtMath>

#include <cmath>

namespace color_adjust {

bool Params::isIdentity() const noexcept {
    return brightness == 0 && temperature == 0 && tint == 0
           && shadows == 0 && highlights == 0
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
        v += p.brightness / 100.0 * 0.5;
        v = (v - 0.5) * p.contrast + 0.5;
        v = qBound(0.0, v, 1.0);
        v = std::pow(v, 1.0 / p.gamma);
        lut[i] = static_cast<uchar>(qRound(qBound(0.0, v, 1.0) * 255.0));
    }
}

}  // namespace

QImage apply(const QImage& src, const Params& params) {
    if (src.isNull()) return {};
    if (params.isIdentity()) return src;

    // 色温/色调以通道增益进入管线：暖 = R 增 B 减，绿 = G 增。
    uchar lutR[256], lutG[256], lutB[256];
    buildLut(params, 1.0 + params.temperature / 200.0, lutR);
    buildLut(params, 1.0 + params.tint / 200.0,        lutG);
    buildLut(params, 1.0 - params.temperature / 200.0, lutB);

    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    const bool resaturate = !qFuzzyCompare(params.saturation, 1.0);
    for (int y = 0; y < out.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const QRgb px = line[x];
            double r = lutR[qRed(px)];
            double g = lutG[qGreen(px)];
            double b = lutB[qBlue(px)];
            if (resaturate) {
                // Rec.601 亮度锚点混合：sat=0 灰化，>1 增饱和。
                const double luma = 0.299 * r + 0.587 * g + 0.114 * b;
                r = luma + (r - luma) * params.saturation;
                g = luma + (g - luma) * params.saturation;
                b = luma + (b - luma) * params.saturation;
            }
            line[x] = qRgba(qRound(qBound(0.0, r, 255.0)),
                            qRound(qBound(0.0, g, 255.0)),
                            qRound(qBound(0.0, b, 255.0)),
                            qAlpha(px));
        }
    }
    return out;
}

}  // namespace color_adjust
