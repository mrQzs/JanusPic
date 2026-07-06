#include "MosaicEngine.h"

#include "janus/core/Precision.h"   // 16g:位深分派 + 混合行级统一

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <vector>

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
// 片17:滑动窗口 O(1)/像素(原朴素 O(radius)/像素,6.3MP 区域 radius=24 实测
// 4.2s,docs/perf/2026-07-06-baseline.md 头号痛点)。纯等价变换,语义不变:
// 窗口 = [i-radius, i+radius] ∩ region,越界样本跳过 ⇒ 计数 n 随边界动态收缩
// (非 color-adjust 的钳制式恒定 2r+1 窗口——那会改变区域边缘输出);alpha
// 保留原像素。进/出窗样本按是否落在 region 内条件加减维护 sum/n,整数和与
// 求和顺序无关,输出与朴素版逐位一致(MosaicEngineTest::blurMatchesNaiveOracle*)。
void boxBlurPass(const QImage& srcRegion, QImage& dst, const QRect& r, int radius) {
    const int left = r.left(), right = r.right();
    const int top = r.top(), bottom = r.bottom();
    // 水平:逐行滑窗。
    QImage tmp = srcRegion;
    for (int y = top; y <= bottom; ++y) {
        const QRgb* in = reinterpret_cast<const QRgb*>(srcRegion.constScanLine(y));
        QRgb* out = reinterpret_cast<QRgb*>(tmp.scanLine(y));
        quint64 sr = 0, sg = 0, sb = 0;
        int n = 0;
        for (int xx = left; xx <= std::min(right, left + radius); ++xx) {
            sr += qRed(in[xx]); sg += qGreen(in[xx]); sb += qBlue(in[xx]); ++n;
        }
        for (int x = left; x <= right; ++x) {
            out[x] = qRgba(int(sr / n), int(sg / n), int(sb / n), qAlpha(in[x]));
            const int add = x + radius + 1;
            if (add <= right) {
                sr += qRed(in[add]); sg += qGreen(in[add]); sb += qBlue(in[add]); ++n;
            }
            const int sub = x - radius;
            if (sub >= left) {
                sr -= qRed(in[sub]); sg -= qGreen(in[sub]); sb -= qBlue(in[sub]); --n;
            }
        }
    }
    // 垂直:列累加数组 + 行式扫描(逐列走 scanLine 会跨行跳读,大图上缓存
    // 不友好);窗口只受 top/bottom 钳制,n 与列无关,标量维护即可。
    const int w = right - left + 1;
    std::vector<quint64> colR(size_t(w), 0), colG(size_t(w), 0), colB(size_t(w), 0);
    int n = 0;
    for (int yy = top; yy <= std::min(bottom, top + radius); ++yy) {
        const QRgb* in = reinterpret_cast<const QRgb*>(tmp.constScanLine(yy));
        for (int i = 0; i < w; ++i) {
            colR[i] += qRed(in[left + i]);
            colG[i] += qGreen(in[left + i]);
            colB[i] += qBlue(in[left + i]);
        }
        ++n;
    }
    for (int y = top; y <= bottom; ++y) {
        QRgb* out = reinterpret_cast<QRgb*>(dst.scanLine(y));
        const QRgb* keep = reinterpret_cast<const QRgb*>(tmp.constScanLine(y));
        for (int i = 0; i < w; ++i)
            out[left + i] = qRgba(int(colR[i] / n), int(colG[i] / n),
                                  int(colB[i] / n), qAlpha(keep[left + i]));
        const int add = y + radius + 1;
        if (add <= bottom) {
            const QRgb* in = reinterpret_cast<const QRgb*>(tmp.constScanLine(add));
            for (int i = 0; i < w; ++i) {
                colR[i] += qRed(in[left + i]);
                colG[i] += qGreen(in[left + i]);
                colB[i] += qBlue(in[left + i]);
            }
            ++n;
        }
        const int sub = y - radius;
        if (sub >= top) {
            const QRgb* in = reinterpret_cast<const QRgb*>(tmp.constScanLine(sub));
            for (int i = 0; i < w; ++i) {
                colR[i] -= qRed(in[left + i]);
                colG[i] -= qGreen(in[left + i]);
                colB[i] -= qBlue(in[left + i]);
            }
            --n;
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

// ---- 16g:五方式 16-bit 同构版(QRgba64;遮挡语义下逻辑与 8-bit 逐行
// 一致,模糊/均值在 16-bit 域执行消 8-bit 台阶;alpha 一律保留原像素)----

void pixelBlockDeep(QImage& img, const QRect& r, int cell) {
    for (int by = r.top(); by <= r.bottom(); by += cell) {
        for (int bx = r.left(); bx <= r.right(); bx += cell) {
            const int x1 = std::min(bx + cell - 1, r.right());
            const int y1 = std::min(by + cell - 1, r.bottom());
            quint64 sr = 0, sg = 0, sb = 0;
            int n = 0;
            for (int y = by; y <= y1; ++y) {
                const auto* line = reinterpret_cast<const QRgba64*>(img.constScanLine(y));
                for (int x = bx; x <= x1; ++x) {
                    sr += line[x].red(); sg += line[x].green(); sb += line[x].blue(); ++n;
                }
            }
            if (n == 0) continue;
            const quint16 ar = quint16(sr / n), ag = quint16(sg / n), ab = quint16(sb / n);
            for (int y = by; y <= y1; ++y) {
                auto* line = reinterpret_cast<QRgba64*>(img.scanLine(y));
                for (int x = bx; x <= x1; ++x)
                    line[x] = qRgba64(ar, ag, ab, line[x].alpha());
            }
        }
    }
}

void blackBlockDeep(QImage& img, const QRect& r) {
    for (int y = r.top(); y <= r.bottom(); ++y) {
        auto* line = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x)
            line[x] = qRgba64(0, 0, 0, line[x].alpha());
    }
}

// 片17:与 8-bit 版逐行同构的滑动窗口化(语义同上:动态 n + alpha 保留)。
void boxBlurPassDeep(const QImage& srcRegion, QImage& dst, const QRect& r, int radius) {
    const int left = r.left(), right = r.right();
    const int top = r.top(), bottom = r.bottom();
    QImage tmp = srcRegion;
    for (int y = top; y <= bottom; ++y) {
        const auto* in = reinterpret_cast<const QRgba64*>(srcRegion.constScanLine(y));
        auto* out = reinterpret_cast<QRgba64*>(tmp.scanLine(y));
        quint64 sr = 0, sg = 0, sb = 0;
        int n = 0;
        for (int xx = left; xx <= std::min(right, left + radius); ++xx) {
            sr += in[xx].red(); sg += in[xx].green(); sb += in[xx].blue(); ++n;
        }
        for (int x = left; x <= right; ++x) {
            out[x] = qRgba64(quint16(sr / n), quint16(sg / n), quint16(sb / n),
                             in[x].alpha());
            const int add = x + radius + 1;
            if (add <= right) {
                sr += in[add].red(); sg += in[add].green(); sb += in[add].blue(); ++n;
            }
            const int sub = x - radius;
            if (sub >= left) {
                sr -= in[sub].red(); sg -= in[sub].green(); sb -= in[sub].blue(); --n;
            }
        }
    }
    const int w = right - left + 1;
    std::vector<quint64> colR(size_t(w), 0), colG(size_t(w), 0), colB(size_t(w), 0);
    int n = 0;
    for (int yy = top; yy <= std::min(bottom, top + radius); ++yy) {
        const auto* in = reinterpret_cast<const QRgba64*>(tmp.constScanLine(yy));
        for (int i = 0; i < w; ++i) {
            colR[i] += in[left + i].red();
            colG[i] += in[left + i].green();
            colB[i] += in[left + i].blue();
        }
        ++n;
    }
    for (int y = top; y <= bottom; ++y) {
        auto* out = reinterpret_cast<QRgba64*>(dst.scanLine(y));
        const auto* keep = reinterpret_cast<const QRgba64*>(tmp.constScanLine(y));
        for (int i = 0; i < w; ++i)
            out[left + i] = qRgba64(quint16(colR[i] / n), quint16(colG[i] / n),
                                    quint16(colB[i] / n), keep[left + i].alpha());
        const int add = y + radius + 1;
        if (add <= bottom) {
            const auto* in = reinterpret_cast<const QRgba64*>(tmp.constScanLine(add));
            for (int i = 0; i < w; ++i) {
                colR[i] += in[left + i].red();
                colG[i] += in[left + i].green();
                colB[i] += in[left + i].blue();
            }
            ++n;
        }
        const int sub = y - radius;
        if (sub >= top) {
            const auto* in = reinterpret_cast<const QRgba64*>(tmp.constScanLine(sub));
            for (int i = 0; i < w; ++i) {
                colR[i] -= in[left + i].red();
                colG[i] -= in[left + i].green();
                colB[i] -= in[left + i].blue();
            }
            --n;
        }
    }
}

void gaussianBlurDeep(QImage& img, const QRect& r, int radius) {
    for (int pass = 0; pass < 3; ++pass) {
        const QImage snapshot = img;
        boxBlurPassDeep(snapshot, img, r, radius);
    }
}

void solidFillDeep(QImage& img, const QRect& r, const QColor& color) {
    const QRgba64 fill = QRgba64::fromRgba64(quint16(color.red() * 257),
                                             quint16(color.green() * 257),
                                             quint16(color.blue() * 257), 0);
    for (int y = r.top(); y <= r.bottom(); ++y) {
        auto* line = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x)
            line[x] = qRgba64(fill.red(), fill.green(), fill.blue(), line[x].alpha());
    }
}

void frostDeep(QImage& img, const QRect& r, int radius) {
    const QImage snapshot = img;
    const int win = 2 * radius + 1;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        auto* line = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x) {
            quint32 n = quint32(x) * 374761393u + quint32(y) * 668265263u;
            n = (n ^ (n >> 13)) * 1274126177u;
            const int dx = int(n % quint32(win)) - radius;
            const int dy = int((n >> 8) % quint32(win)) - radius;
            auto reflect = [](int v, int lo, int hi) {
                if (v < lo) v = lo + (lo - v);
                if (v > hi) v = hi - (v - hi);
                return std::clamp(v, lo, hi);
            };
            const int sx = reflect(x + dx, r.left(), r.right());
            const int sy = reflect(y + dy, r.top(), r.bottom());
            const QRgba64 px = reinterpret_cast<const QRgba64*>(
                snapshot.constScanLine(sy))[sx];
            line[x] = qRgba64(px.red(), px.green(), px.blue(), line[x].alpha());
        }
    }
}

// 位深分派:img 已是工作格式(ARGB32 或 RGBA64)。
void applyStyle(QImage& img, const QRect& r, Style style, int s, const QColor& solid) {
    const bool deep = janus::core::isDeepColor(img);
    switch (style) {
    case Style::PixelBlock:   deep ? pixelBlockDeep(img, r, s)   : pixelBlock(img, r, s);   break;
    case Style::GaussianBlur: deep ? gaussianBlurDeep(img, r, s) : gaussianBlur(img, r, s); break;
    case Style::BlackBlock:   deep ? blackBlockDeep(img, r)      : blackBlock(img, r);      break;
    case Style::SolidColor:   deep ? solidFillDeep(img, r, solid): solidFill(img, r, solid);break;
    case Style::Frost:        deep ? frostDeep(img, r, s)        : frost(img, r, s);        break;
    }
}

// 进入引擎的统一工作格式(设计 D1/D3)。
QImage toEngineFormat(const QImage& src) {
    return janus::core::isDeepColor(src)
        ? janus::core::toWorkingFormat(src)
        : src.convertToFormat(QImage::Format_ARGB32);
}

}  // namespace

QImage applyRegion(const QImage& src, const QRect& rect, Style style, int strength) {
    if (src.isNull()) return {};
    QImage out = toEngineFormat(src);
    const QRect r = rect.intersected(out.rect());
    if (r.isEmpty()) return out;

    // 钳制到区域尺寸：上界封顶防止 bx+cell-1 溢出 / 模糊半径令迭代爆炸
    // （Codex review P2）。cell 超过区域即整区一格，radius 超过即覆盖全区。
    const int s = std::clamp(strength, 1, std::max(r.width(), r.height()));
    applyStyle(out, r, style, s, Qt::black);   // 写路径经 scanLine 触发 CoW,不改源
    return out;
}

namespace {

// C3:灰度 mask 盒滤波(3 趟近似高斯),feather 半径向外柔化笔画边缘。
void blurMask(QImage& mask, int radius) {
    if (radius <= 0 || mask.isNull()) return;
    const int w = mask.width(), h = mask.height();
    QVector<quint16> tmp(w * h);
    for (int pass = 0; pass < 3; ++pass) {
        // 水平
        for (int y = 0; y < h; ++y) {
            const uchar* line = mask.constScanLine(y);
            quint32 acc = 0;
            const int win = radius * 2 + 1;
            for (int x = -radius; x <= radius; ++x)
                acc += line[std::clamp(x, 0, w - 1)];
            for (int x = 0; x < w; ++x) {
                tmp[y * w + x] = quint16(acc / win);
                const int add = std::clamp(x + radius + 1, 0, w - 1);
                const int sub = std::clamp(x - radius, 0, w - 1);
                acc += line[add] - line[sub];
            }
        }
        // 垂直
        for (int x = 0; x < w; ++x) {
            quint32 acc = 0;
            const int win = radius * 2 + 1;
            for (int y = -radius; y <= radius; ++y)
                acc += tmp[std::clamp(y, 0, h - 1) * w + x];
            for (int y = 0; y < h; ++y) {
                mask.scanLine(y)[x] = uchar(acc / win);
                const int add = std::clamp(y + radius + 1, 0, h - 1);
                const int sub = std::clamp(y - radius, 0, h - 1);
                acc += tmp[add * w + x] - tmp[sub * w + x];
            }
        }
    }
}

// C3:Brush 笔画光栅化为灰度 mask(相对 r 原点),圆帽圆接;单点画圆斑。
QImage rasterizeStroke(const QVector<QPointF>& stroke, int radius,
                       const QRect& r) {
    // QPainter 不支持在 Grayscale8 上绘制(engine==0):先画 ARGB32
    // 黑底白笔,再转灰度供混合。
    QImage canvas(r.size(), QImage::Format_ARGB32);
    canvas.fill(Qt::black);
    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(-r.topLeft());
    if (stroke.size() == 1) {
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        p.drawEllipse(stroke.first(), qreal(radius), qreal(radius));
    } else {
        QPen pen(Qt::white, radius * 2.0, Qt::SolidLine, Qt::RoundCap,
                 Qt::RoundJoin);
        p.setPen(pen);
        QPainterPath path(stroke.first());
        for (int i = 1; i < stroke.size(); ++i) path.lineTo(stroke.at(i));
        p.drawPath(path);
    }
    p.end();
    return canvas.convertToFormat(QImage::Format_Grayscale8);
}

}  // namespace

namespace {

// 16g:mask/权重混合行级统一(8/16 一条路径)——羽化过渡带是渐变生成器,
// 高位深帧在 16-bit 域混合消台阶。weightAt(x) 返回 [0,1]。
template <typename WeightFn>
void blendRegionRows(QImage& base, const QImage& effect, const QRect& r,
                     WeightFn weightAt) {
    const int w = base.width();
    std::vector<float> rowA(size_t(w) * 4), rowB(size_t(w) * 4);
    for (int y = r.top(); y <= r.bottom(); ++y) {
        janus::core::readNormalizedRow(base, y, rowA.data());
        janus::core::readNormalizedRow(effect, y, rowB.data());
        bool changed = false;
        for (int x = r.left(); x <= r.right(); ++x) {
            const double wgt = weightAt(x, y);
            if (wgt <= 0.0) continue;
            float* a = rowA.data() + size_t(x) * 4;
            const float* b = rowB.data() + size_t(x) * 4;
            for (int c = 0; c < 3; ++c)   // alpha 保留原像素
                a[c] = float(a[c] + (b[c] - a[c]) * wgt);
            changed = true;
        }
        if (changed) janus::core::writeNormalizedRow(base, y, rowA.data());
    }
}

}  // namespace

QImage applyRegionSpec(const QImage& src, const RegionSpec& spec) {
    if (src.isNull()) return {};
    QImage base = toEngineFormat(src);

    // ---- C3 Brush:笔画包围盒外扩为效果区,mask(光栅化+羽化模糊)加权混合 ----
    if (spec.shape == Shape::Brush) {
        if (spec.stroke.isEmpty()) return base;
        const int radius = std::max(1, spec.brushRadius);
        // 手动 min/max 求包围盒:QRectF::united 会忽略 null(零尺寸)
        // 矩形,点矩形并不进去。
        qreal minX = spec.stroke.first().x(), maxX = minX;
        qreal minY = spec.stroke.first().y(), maxY = minY;
        for (const QPointF& pt : spec.stroke) {
            minX = std::min(minX, pt.x()); maxX = std::max(maxX, pt.x());
            minY = std::min(minY, pt.y()); maxY = std::max(maxY, pt.y());
        }
        const QRectF bb(QPointF(minX, minY), QPointF(maxX, maxY));
        const int pad = radius + std::max(0, spec.feather) + 2;
        const QRect r = bb.toAlignedRect()
                            .adjusted(-pad, -pad, pad, pad)
                            .intersected(base.rect());
        if (r.isEmpty()) return base;

        QImage effect = base;
        const int s = std::clamp(spec.strength, 1,
                                 std::max(r.width(), r.height()));
        applyStyle(effect, r, spec.style, s, spec.solidColor);

        QImage mask = rasterizeStroke(spec.stroke, radius, r);
        if (spec.feather > 0) {
            // 模糊副本与原 mask 逐像素取 max:核心保持全遮蔽(模糊会
            // 侵蚀窄笔画中心),边缘获得向外的柔化渐变。
            QImage soft = mask;
            blurMask(soft, spec.feather);
            for (int y = 0; y < mask.height(); ++y) {
                uchar* dst = mask.scanLine(y);
                const uchar* sl = soft.constScanLine(y);
                for (int x = 0; x < mask.width(); ++x)
                    dst[x] = std::max(dst[x], sl[x]);
            }
        }
        blendRegionRows(base, effect, r, [&mask, &r](int x, int y) {
            return mask.constScanLine(y - r.top())[x - r.left()] / 255.0;
        });
        return base;
    }

    const QRect r = spec.rect.intersected(base.rect());
    if (r.isEmpty()) return base;

    // 1) 整矩形效果图(在拷贝上跑既有管线;纯色用规格色)。
    QImage effect = base;
    const int s = std::clamp(spec.strength, 1, std::max(r.width(), r.height()));
    applyStyle(effect, r, spec.style, s, spec.solidColor);
    if (spec.shape == Shape::Rect && spec.feather <= 0) return effect;

    // 2) 形状/羽化遮罩混合:w=1 全效果,w=0 保留原图(行级统一,8/16 同路)。
    const double fe = std::max(0, spec.feather);
    const double cx = r.left() + r.width() / 2.0;
    const double cy = r.top() + r.height() / 2.0;
    const double ax = r.width() / 2.0, ay = r.height() / 2.0;
    const Shape shape = spec.shape;
    blendRegionRows(base, effect, r, [&](int x, int y) {
        double w = 1.0;
        if (shape == Shape::Ellipse) {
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
        return w;
    });
    return base;
}

}  // namespace mosaic
