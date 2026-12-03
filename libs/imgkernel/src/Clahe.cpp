#include "janus/imgkernel/Clahe.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace janus::imgkernel {

namespace {

// ---- sRGB(D65) ↔ Lab,float 精确公式 ----

double srgbToLinear(double c) {
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double linearToSrgb(double c) {
    return c <= 0.0031308 ? c * 12.92
                          : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

constexpr double kXn = 0.95047, kYn = 1.0, kZn = 1.08883;   // D65 白点

double fLab(double t) {
    constexpr double eps = 216.0 / 24389.0;
    constexpr double kap = 24389.0 / 27.0;
    return t > eps ? std::cbrt(t) : (kap * t + 16.0) / 116.0;
}

double fLabInv(double f) {
    const double f3 = f * f * f;
    constexpr double eps = 216.0 / 24389.0;
    constexpr double kap = 24389.0 / 27.0;
    return f3 > eps ? f3 : (116.0 * f - 16.0) / kap;
}

struct Lab { double L, a, b; };

Lab rgbToLab(int r8, int g8, int b8) {
    const double r = srgbToLinear(r8 / 255.0);
    const double g = srgbToLinear(g8 / 255.0);
    const double b = srgbToLinear(b8 / 255.0);
    const double x = 0.4124564 * r + 0.3575761 * g + 0.1804375 * b;
    const double y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
    const double z = 0.0193339 * r + 0.1191920 * g + 0.9503041 * b;
    const double fx = fLab(x / kXn), fy = fLab(y / kYn), fz = fLab(z / kZn);
    return {116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

void labToRgb(const Lab& lab, int& r8, int& g8, int& b8) {
    const double fy = (lab.L + 16.0) / 116.0;
    const double fx = fy + lab.a / 500.0;
    const double fz = fy - lab.b / 200.0;
    const double x = fLabInv(fx) * kXn;
    const double y = fLabInv(fy) * kYn;
    const double z = fLabInv(fz) * kZn;
    const double r = 3.2404542 * x - 1.5371385 * y - 0.4985314 * z;
    const double g = -0.9692660 * x + 1.8760108 * y + 0.0415560 * z;
    const double b = 0.0556434 * x - 0.2040259 * y + 1.0572252 * z;
    const auto to8 = [](double c) {
        return std::clamp(int(std::lround(linearToSrgb(c) * 255.0)), 0, 255);
    };
    r8 = to8(r);
    g8 = to8(g);
    b8 = to8(b);
}

// REFLECT_101 索引(cv copyMakeBorder 同语义):-1→1,size→size-2。
int reflect101(int i, int size) {
    if (size == 1) return 0;
    while (i < 0 || i >= size) {
        if (i < 0) i = -i;
        if (i >= size) i = 2 * size - 2 - i;
    }
    return i;
}

}  // namespace

QImage claheLab(const QImage& argb32, double clipLimit, const QSize& tiles) {
    if (argb32.isNull() || argb32.format() != QImage::Format_ARGB32 ||
        !std::isfinite(clipLimit) || clipLimit <= 0.0 ||
        tiles.width() < 1 || tiles.height() < 1)
        return {};
    const int w = argb32.width(), h = argb32.height();
    const int tx = tiles.width(), ty = tiles.height();

    // 1) 全图 Lab;L 量化到 [0,255](cv 的 8U Lab L 同标度)。
    std::vector<Lab> lab(size_t(w) * h);
    std::vector<quint8> lq(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(argb32.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const Lab v = rgbToLab(qRed(line[x]), qGreen(line[x]), qBlue(line[x]));
            lab[size_t(y) * w + x] = v;
            lq[size_t(y) * w + x] =
                quint8(std::clamp(int(std::lround(v.L * 255.0 / 100.0)), 0, 255));
        }
    }

    // 2) REFLECT_101 扩到整 tile 的等效网格(不实际扩图,直方图按反射
    //    索引取样)。tile 尺寸向上取整,扩展量 = tileW*tx - w。
    const int tileW = (w + tx - 1) / tx;
    const int tileH = (h + ty - 1) / ty;
    const int tileArea = tileW * tileH;
    const double rawClip = clipLimit * tileArea / 256.0;
    const int clip = rawClip >= tileArea ? tileArea : std::max(1, int(rawClip));

    // 3) 每 tile:直方图 → clip 均匀回填 → CDF LUT。
    std::vector<quint8> lut(size_t(tx) * ty * 256);
    for (int tyi = 0; tyi < ty; ++tyi) {
        for (int txi = 0; txi < tx; ++txi) {
            int hist[256] = {};
            for (int yy = 0; yy < tileH; ++yy) {
                const int sy = reflect101(tyi * tileH + yy, h);
                for (int xx = 0; xx < tileW; ++xx) {
                    const int sx = reflect101(txi * tileW + xx, w);
                    hist[lq[size_t(sy) * w + sx]]++;
                }
            }
            // clip + 均匀回填(余数从 bin0 顺序发,cv redistribution 同思路)
            int excess = 0;
            for (int i = 0; i < 256; ++i) {
                if (hist[i] > clip) {
                    excess += hist[i] - clip;
                    hist[i] = clip;
                }
            }
            const int batch = excess / 256;
            int rem = excess % 256;
            for (int i = 0; i < 256; ++i) hist[i] += batch;
            for (int i = 0; i < 256 && rem > 0; ++i, --rem) hist[i]++;
            // CDF → LUT
            quint8* tlut = lut.data() + (size_t(tyi) * tx + txi) * 256;
            int cdf = 0;
            const double scale = 255.0 / tileArea;
            for (int i = 0; i < 256; ++i) {
                cdf += hist[i];
                tlut[i] = quint8(std::clamp(int(std::lround(cdf * scale)), 0, 255));
            }
        }
    }

    // 4) 像素级:tile 网格双线性混合 4 邻 LUT;坐标 x/tileW−0.5(cv
    //    CLAHE_Interpolation_Body 同款 txf = x·inv_tw − 0.5,片6+7 复核
    //    中1:首版 (x+0.5) 像素中心口径偏半 tile 单位);边缘 clamp tile
    //    索引(cv 权重在 clamp 前取 frac,边界两口径同退化单 tile)。
    QImage out(w, h, QImage::Format_ARGB32);
    if (out.isNull()) return {};
    for (int y = 0; y < h; ++y) {
        const QRgb* sline = reinterpret_cast<const QRgb*>(argb32.constScanLine(y));
        QRgb* oline = reinterpret_cast<QRgb*>(out.scanLine(y));
        const double fy = double(y) / tileH - 0.5;
        const int ty0 = std::clamp(int(std::floor(fy)), 0, ty - 1);
        const int ty1 = std::clamp(ty0 + 1, 0, ty - 1);
        const double wy1 = std::clamp(fy - ty0, 0.0, 1.0);
        for (int x = 0; x < w; ++x) {
            const double fx = double(x) / tileW - 0.5;
            const int tx0 = std::clamp(int(std::floor(fx)), 0, tx - 1);
            const int tx1 = std::clamp(tx0 + 1, 0, tx - 1);
            const double wx1 = std::clamp(fx - tx0, 0.0, 1.0);
            const int q = lq[size_t(y) * w + x];
            const double v00 = lut[(size_t(ty0) * tx + tx0) * 256 + q];
            const double v01 = lut[(size_t(ty0) * tx + tx1) * 256 + q];
            const double v10 = lut[(size_t(ty1) * tx + tx0) * 256 + q];
            const double v11 = lut[(size_t(ty1) * tx + tx1) * 256 + q];
            const double top = v00 * (1.0 - wx1) + v01 * wx1;
            const double bot = v10 * (1.0 - wx1) + v11 * wx1;
            const double newL = (top * (1.0 - wy1) + bot * wy1) * 100.0 / 255.0;

            Lab v = lab[size_t(y) * w + x];
            v.L = newL;
            int r8, g8, b8;
            labToRgb(v, r8, g8, b8);
            oline[x] = qRgba(r8, g8, b8, qAlpha(sline[x]));   // alpha 原样
        }
    }
    return out;
}

}  // namespace janus::imgkernel
