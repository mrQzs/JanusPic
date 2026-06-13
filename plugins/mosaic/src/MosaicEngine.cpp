#include "MosaicEngine.h"

#include <algorithm>

namespace mosaic {

namespace {

// 像素块马赛克：把 region 切成 cell×cell 网格，每格填该格均值色。
void pixelBlock(QImage& img, const QRect& r, int cell) {
    for (int by = r.top(); by <= r.bottom(); by += cell) {
        for (int bx = r.left(); bx <= r.right(); bx += cell) {
            const int x1 = std::min(bx + cell - 1, r.right());
            const int y1 = std::min(by + cell - 1, r.bottom());
            quint64 sr = 0, sg = 0, sb = 0;
            int n = 0;
            for (int y = by; y <= y1; ++y) {
                const QRgb* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                for (int x = bx; x <= x1; ++x) {
                    sr += qRed(line[x]); sg += qGreen(line[x]); sb += qBlue(line[x]); ++n;
                }
            }
            if (n == 0) continue;
            const int ar = int(sr / n), ag = int(sg / n), ab = int(sb / n);
            for (int y = by; y <= y1; ++y) {
                QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
                for (int x = bx; x <= x1; ++x)
                    line[x] = qRgba(ar, ag, ab, qAlpha(line[x]));
            }
        }
    }
}

void blackBlock(QImage& img, const QRect& r) {
    for (int y = r.top(); y <= r.bottom(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x)
            line[x] = qRgba(0, 0, 0, qAlpha(line[x]));
    }
}

// 单趟水平+垂直箱式模糊（半径 radius），只在 region 内读写、边界钳制到 region。
void boxBlurPass(const QImage& srcRegion, QImage& dst, const QRect& r, int radius) {
    // 水平
    QImage tmp = srcRegion;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        const QRgb* in = reinterpret_cast<const QRgb*>(srcRegion.constScanLine(y));
        QRgb* out = reinterpret_cast<QRgb*>(tmp.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x) {
            quint64 sr = 0, sg = 0, sb = 0; int n = 0;
            for (int dx = -radius; dx <= radius; ++dx) {
                const int xx = x + dx;
                if (xx < r.left() || xx > r.right()) continue;
                sr += qRed(in[xx]); sg += qGreen(in[xx]); sb += qBlue(in[xx]); ++n;
            }
            out[x] = qRgba(int(sr / n), int(sg / n), int(sb / n), qAlpha(in[x]));
        }
    }
    // 垂直
    for (int x = r.left(); x <= r.right(); ++x) {
        for (int y = r.top(); y <= r.bottom(); ++y) {
            quint64 sr = 0, sg = 0, sb = 0; int n = 0;
            for (int dy = -radius; dy <= radius; ++dy) {
                const int yy = y + dy;
                if (yy < r.top() || yy > r.bottom()) continue;
                const QRgb* in = reinterpret_cast<const QRgb*>(tmp.constScanLine(yy));
                sr += qRed(in[x]); sg += qGreen(in[x]); sb += qBlue(in[x]); ++n;
            }
            QRgb* out = reinterpret_cast<QRgb*>(dst.scanLine(y));
            const QRgb* keep = reinterpret_cast<const QRgb*>(tmp.constScanLine(y));
            out[x] = qRgba(int(sr / n), int(sg / n), int(sb / n), qAlpha(keep[x]));
        }
    }
}

// 3 趟箱式模糊 ≈ 高斯（中心极限定理）。
void gaussianBlur(QImage& img, const QRect& r, int radius) {
    for (int pass = 0; pass < 3; ++pass) {
        const QImage snapshot = img;
        boxBlurPass(snapshot, img, r, radius);
    }
}

}  // namespace

QImage applyRegion(const QImage& src, const QRect& rect, Style style, int strength) {
    if (src.isNull()) return {};
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    const QRect r = rect.intersected(out.rect());
    if (r.isEmpty()) return out;

    // 钳制到区域尺寸：上界封顶防止 bx+cell-1 溢出 / 模糊半径令迭代爆炸
    // （Codex review P2）。cell 超过区域即整区一格，radius 超过即覆盖全区。
    const int s = std::clamp(strength, 1, std::max(r.width(), r.height()));
    switch (style) {
    case Style::PixelBlock:   pixelBlock(out, r, s);   break;
    case Style::GaussianBlur: gaussianBlur(out, r, s); break;
    case Style::BlackBlock:   blackBlock(out, r);      break;
    }
    return out;
}

}  // namespace mosaic
