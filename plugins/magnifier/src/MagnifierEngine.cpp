#include "MagnifierEngine.h"

#include <cmath>

namespace magnifier {

QImage renderPatch(const QImage& src, const QPoint& center, double zoom,
                   int outSize, Shape shape) {
    if (src.isNull() || zoom < 1.0 || outSize < 1) return {};

    const QImage in = src.convertToFormat(QImage::Format_ARGB32);
    QImage out(outSize, outSize, QImage::Format_ARGB32);
    out.fill(Qt::transparent);

    const double half = outSize / 2.0;
    const double rOut = outSize / 2.0;   // 内切圆半径
    const double r2 = rOut * rOut;

    for (int oy = 0; oy < outSize; ++oy) {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(oy));
        const double ofy = oy + 0.5 - half;
        for (int ox = 0; ox < outSize; ++ox) {
            const double ofx = ox + 0.5 - half;
            if (shape == Shape::Circle && (ofx * ofx + ofy * ofy) > r2)
                continue;   // 圆外保持透明
            // 输出像素反算源坐标：放大 zoom 倍 = 源步长为 1/zoom。
            const int sx = int(std::floor(center.x() + ofx / zoom));
            const int sy = int(std::floor(center.y() + ofy / zoom));
            if (sx < 0 || sy < 0 || sx >= in.width() || sy >= in.height())
                continue;   // 源外保持透明
            line[ox] = in.pixel(sx, sy);   // 含源 alpha；不透明源像素 → 不透明输出
        }
    }
    return out;
}

}  // namespace magnifier
