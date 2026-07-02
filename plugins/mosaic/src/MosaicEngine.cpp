#include "MosaicEngine.h"

#include <algorithm>
#include <cmath>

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

void solidFill(QImage& img, const QRect& r, const QColor& color) {
    const QRgb fill = color.rgb();
    for (int y = r.top(); y <= r.bottom(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x)
            line[x] = qRgba(qRed(fill), qGreen(fill), qBlue(fill), qAlpha(line[x]));
    }
}

// 磨砂:每像素从邻域随机位置取样(坐标哈希确定性,可测),毛玻璃颗粒感。
void frost(QImage& img, const QRect& r, int radius) {
    const QImage snapshot = img;
    const int win = 2 * radius + 1;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x) {
            quint32 n = quint32(x) * 374761393u + quint32(y) * 668265263u;
            n = (n ^ (n >> 13)) * 1274126177u;
            const int dx = int(n % quint32(win)) - radius;
            const int dy = int((n >> 8) % quint32(win)) - radius;
            // 反射边界:越界采样折回区域内,避免 clamp 把大量样本
            // 折叠到边界行/列形成条纹(Codex review 中级项)。
            auto reflect = [](int v, int lo, int hi) {
                if (v < lo) v = lo + (lo - v);
                if (v > hi) v = hi - (v - hi);
                return std::clamp(v, lo, hi);
            };
            const int sx = reflect(x + dx, r.left(), r.right());
            const int sy = reflect(y + dy, r.top(), r.bottom());
            const QRgb px = reinterpret_cast<const QRgb*>(
                snapshot.constScanLine(sy))[sx];
            line[x] = qRgba(qRed(px), qGreen(px), qBlue(px), qAlpha(line[x]));
        }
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
    case Style::SolidColor:   solidFill(out, r, Qt::black); break;
    case Style::Frost:        frost(out, r, s);        break;
    }
    return out;
}

QImage applyRegionSpec(const QImage& src, const RegionSpec& spec) {
    if (src.isNull()) return {};
    QImage base = src.convertToFormat(QImage::Format_ARGB32);
    const QRect r = spec.rect.intersected(base.rect());
    if (r.isEmpty()) return base;

    // 1) 整矩形效果图(在拷贝上跑既有管线;纯色用规格色)。
    QImage effect = base;
    const int s = std::clamp(spec.strength, 1, std::max(r.width(), r.height()));
    switch (spec.style) {
    case Style::PixelBlock:   pixelBlock(effect, r, s);   break;
    case Style::GaussianBlur: gaussianBlur(effect, r, s); break;
    case Style::BlackBlock:   blackBlock(effect, r);      break;
    case Style::SolidColor:   solidFill(effect, r, spec.solidColor); break;
    case Style::Frost:        frost(effect, r, s);        break;
    }
    if (spec.shape == Shape::Rect && spec.feather <= 0) return effect;

    // 2) 形状/羽化遮罩混合:w=1 全效果,w=0 保留原图。
    const double fe = std::max(0, spec.feather);
    const double cx = r.left() + r.width() / 2.0;
    const double cy = r.top() + r.height() / 2.0;
    const double ax = r.width() / 2.0, ay = r.height() / 2.0;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        QRgb* dst = reinterpret_cast<QRgb*>(base.scanLine(y));
        const QRgb* eff = reinterpret_cast<const QRgb*>(effect.constScanLine(y));
        for (int x = r.left(); x <= r.right(); ++x) {
            double w = 1.0;
            if (spec.shape == Shape::Ellipse) {
                const double dx = x - cx, dy = y - cy;
                const double nx = dx / std::max(1.0, ax);
                const double ny = dy / std::max(1.0, ay);
                const double d = std::sqrt(nx * nx + ny * ny);   // 0 中心,1 边界
                if (d >= 1.0) {
                    w = 0.0;
                } else if (fe > 0.0) {
                    // 像素空间羽化:径向到边界距离 rB-rp = rp(1/d-1),
                    // 长短轴一致地按像素计宽(Codex review 中级项)。
                    const double rp = std::sqrt(dx * dx + dy * dy);
                    if (rp < 1e-6) {
                        w = 1.0;
                    } else {
                        const double toEdge = rp * (1.0 / d - 1.0);
                        w = std::clamp(toEdge / fe, 0.0, 1.0);
                    }
                }
            } else if (fe > 0.0) {
                const int edge = std::min({x - r.left(), r.right() - x,
                                           y - r.top(), r.bottom() - y});
                w = std::clamp(edge / fe, 0.0, 1.0);
            }
            if (w >= 1.0) { dst[x] = eff[x]; continue; }
            if (w <= 0.0) continue;
            const QRgb a = dst[x], b = eff[x];
            dst[x] = qRgba(int(qRed(a) + (qRed(b) - qRed(a)) * w),
                           int(qGreen(a) + (qGreen(b) - qGreen(a)) * w),
                           int(qBlue(a) + (qBlue(b) - qBlue(a)) * w),
                           qAlpha(a));
        }
    }
    return base;
}

}  // namespace mosaic
