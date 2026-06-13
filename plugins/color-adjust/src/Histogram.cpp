#include "Histogram.h"

#include <algorithm>

namespace color_adjust {

uint32_t Histogram::peak() const noexcept {
    const uint32_t pr = *std::max_element(r.begin(), r.end());
    const uint32_t pg = *std::max_element(g.begin(), g.end());
    const uint32_t pb = *std::max_element(b.begin(), b.end());
    return std::max({pr, pg, pb});
}

Histogram computeHistogram(const QImage& src) {
    Histogram h;
    if (src.isNull()) return h;

    const QImage img = src.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < img.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = line[x];
            const int r = qRed(px), g = qGreen(px), b = qBlue(px);
            ++h.r[r];
            ++h.g[g];
            ++h.b[b];
            // Rec.601 亮度（与调色饱和度锚点一致）。
            const int luma = qRound(0.299 * r + 0.587 * g + 0.114 * b);
            ++h.luma[std::clamp(luma, 0, 255)];
            ++h.total;
        }
    }
    return h;
}

}  // namespace color_adjust
