#include "RedEyeEngine.h"

#include <QColor>

#include <algorithm>
#include <cmath>

namespace redeye {

bool isRedEyePixel(int r, int g, int b) {
    // HSV：红相（±20°）+ 高饱和（≥0.4）+ 中高明度（≥0.3）。
    int h, s, v;
    QColor(r, g, b).getHsv(&h, &s, &v);
    if (h < 0) return false;                       // 无色相（灰/白/黑）
    const bool redHue = (h <= 20 || h >= 340);
    return redHue && s >= 102 && v >= 77;          // 0.4*255≈102，0.3*255≈77
}

QImage correct(const QImage& src, const QPoint& center, int radius, double strength) {
    if (src.isNull() || radius < 1) return src;
    const double s = std::clamp(strength, 0.0, 1.0);

    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    const qint64 r2 = qint64(radius) * radius;
    const int x0 = std::max(0, center.x() - radius);
    const int y0 = std::max(0, center.y() - radius);
    const int x1 = std::min(out.width() - 1, center.x() + radius);
    const int y1 = std::min(out.height() - 1, center.y() + radius);

    bool changed = false;
    for (int y = y0; y <= y1; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        const qint64 dy = qint64(y) - center.y();
        for (int x = x0; x <= x1; ++x) {
            const qint64 dx = qint64(x) - center.x();
            if (dx * dx + dy * dy > r2) continue;          // 圆外
            const QRgb px = line[x];
            const int r = qRed(px), g = qGreen(px), b = qBlue(px);
            if (!isRedEyePixel(r, g, b)) continue;          // 仅修正红眼红

            // 去红：把 R 拉到 G/B 的中性灰级；按强度与原 R 混合。
            const int neutral = (g + b) / 2;
            const int newR = std::clamp(int(std::lround(r * (1.0 - s) + neutral * s)), 0, 255);
            if (newR != r) { line[x] = qRgba(newR, g, b, qAlpha(px)); changed = true; }
        }
    }
    // 无任何像素改动：返回原图（保持格式），避免上层把格式转换误判为编辑。
    if (!changed) return src;
    return out;
}

}  // namespace redeye
