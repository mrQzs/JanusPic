#include "AnnotationDoc.h"

#include "janus/core/Precision.h"   // 16h:高位深画布中转(设计 D8)

#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QPolygon>
#include <QtMath>

#include <cmath>

namespace annotation {

namespace {

// 步骤序号圆徽直径（设计 26px @ 字号 16 基准，随字号缩放）。
int stepBadgeDiameter(const Item& it) {
    return qMax(18, it.fontPointSize + 10);
}

// Callout 气泡框（图像坐标）：放置点为左上，尺寸按内容与字号估算。
QRect calloutBox(const Item& it) {
    const int fs = qMax(8, it.fontPointSize);
    const int w = qMax(132, int((qMax(it.text.size(), it.text2.size()) + 2)
                                * fs * 0.62));
    const int lineH = fs + 6;
    const int h = 10 + lineH + (it.text2.isEmpty() ? 0 : lineH) + 6;
    return QRect(it.points.value(0), QSize(qMin(w, 260), h));
}

// 对象的命中包围盒（线/箭头按线宽外扩，便于点选）。
QRect boundingRect(const Item& it) {
    if (it.points.isEmpty()) return {};
    if (it.type == Type::Callout) return calloutBox(it);
    if (it.type == Type::StepNumber) {
        const int r = stepBadgeDiameter(it) / 2;
        return QRect(it.points.first() - QPoint(r, r),
                     QSize(2 * r, 2 * r));
    }
    if (it.type == Type::Text) {
        static const QImage s_refImg(1, 1, QImage::Format_RGBA8888);
        QFont f;
        f.setPointSize(qMax(1, it.fontPointSize));
        const QFontMetrics fm(f, &s_refImg);
        const QStringList lines = it.text.isEmpty()
            ? QStringList{QStringLiteral("T")}
            : it.text.split(QLatin1Char('\n'));
        const QPoint anchor = it.points.first();
        const int lineStep = fm.lineSpacing();
        QRect box(anchor.x(), anchor.y() - fm.ascent(), 8, fm.height());
        for (int i = 0; i < lines.size(); ++i) {
            const QString& ln = lines[i];
            const QPoint base(anchor.x(), anchor.y() + i * lineStep);
            const int adv = qMax(8, fm.horizontalAdvance(ln));
            box = box.united(QRect(base.x(), base.y() - fm.ascent(), adv, fm.height()));
            if (!ln.isEmpty())
                box = box.united(fm.boundingRect(ln).translated(base));
        }
        return box.adjusted(-6, -4, 6, 4);
    }
    QRect r(it.points.first(), it.points.first());
    for (const QPoint& p : it.points) r = r.united(QRect(p, p));
    const int pad = qMax(it.lineWidth, 4);
    return r.adjusted(-pad, -pad, pad, pad);
}

// 点到线段距离。
double distToSegment(const QPointF& p, const QPointF& a, const QPointF& b) {
    const QPointF ab = b - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    if (len2 <= 0.0) return std::hypot(p.x() - a.x(), p.y() - a.y());
    double t = ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2;
    t = qBound(0.0, t, 1.0);
    const QPointF proj = a + ab * t;
    return std::hypot(p.x() - proj.x(), p.y() - proj.y());
}

// 形状感知命中：线类按点到线段距离，区域类按其几何区域（Codex review P2）。
bool hitsItem(const Item& it, const QPoint& p) {
    if (it.points.isEmpty()) return false;
    const double tol = qMax(it.lineWidth, 3) / 2.0 + 3.0;   // 线宽一半 + 容差
    const QPointF fp(p);
    switch (it.type) {
    case Type::Line:
    case Type::Arrow:
        if (it.points.size() >= 2)
            return distToSegment(fp, it.points[0], it.points[1]) <= tol;
        return false;
    case Type::Freehand:
        for (int i = 1; i < it.points.size(); ++i)
            if (distToSegment(fp, it.points[i - 1], it.points[i]) <= tol) return true;
        return false;
    case Type::Highlight:
        if (it.highlightStroke || it.points.size() > 2) {
            const double hiTol = qMax(12, it.lineWidth * 4) / 2.0 + 3.0;
            if (it.points.size() == 1)
                return std::hypot(fp.x() - it.points[0].x(), fp.y() - it.points[0].y()) <= hiTol;
            for (int i = 1; i < it.points.size(); ++i)
                if (distToSegment(fp, it.points[i - 1], it.points[i]) <= hiTol) return true;
            return false;
        }
        if (it.points.size() >= 2)
            return QRect(it.points[0], it.points[1]).normalized()
                .adjusted(-tol, -tol, tol, tol).contains(p);
        return false;
    case Type::Blur:
        // 区域型标注：整个矩形区域命中。
        if (it.points.size() >= 2)
            return QRect(it.points[0], it.points[1]).normalized()
                .adjusted(-tol, -tol, tol, tol).contains(p);
        return false;
    case Type::Rect:
        // 填充：区域内命中；描边：仅边框附近命中。
        if (it.points.size() >= 2) {
            const QRect r = QRect(it.points[0], it.points[1]).normalized();
            if (it.fillMode != FillMode::None)
                return r.adjusted(-tol, -tol, tol, tol).contains(p);
            const QRect inner = r.adjusted(tol, tol, -tol, -tol);
            return r.adjusted(-tol, -tol, tol, tol).contains(p) && !inner.contains(p);
        }
        return false;
    case Type::Ellipse:
        if (it.points.size() >= 2) {
            const QRectF r = QRect(it.points[0], it.points[1]).normalized();
            if (r.width() <= 0 || r.height() <= 0) return false;
            const QPointF c = r.center();
            const double rx = r.width() / 2.0, ry = r.height() / 2.0;
            auto inside = [&](double padX, double padY) {
                const double ex = rx + padX, ey = ry + padY;
                if (ex <= 0 || ey <= 0) return false;
                const double nx = (fp.x() - c.x()) / ex, ny = (fp.y() - c.y()) / ey;
                return nx * nx + ny * ny <= 1.0;
            };
            if (it.fillMode != FillMode::None) return inside(tol, tol);
            // 描边：在外椭圆内但不在内椭圆内（仅描边环带，空心中心不命中）。
            return inside(tol, tol) && !inside(-tol, -tol);
        }
        return false;
    case Type::Text:
    case Type::Callout:
    case Type::StepNumber:
        return boundingRect(it).contains(p);
    }
    return false;
}

void drawArrowHead(QPainter& p, const QPoint& from, const QPoint& to, int lineWidth) {
    const double angle = std::atan2(to.y() - from.y(), to.x() - from.x());
    const double len = 6.0 + lineWidth * 2.0;
    const double spread = M_PI / 7.0;
    const QPointF tip(to);
    const QPointF a = tip - QPointF(std::cos(angle - spread) * len, std::sin(angle - spread) * len);
    const QPointF b = tip - QPointF(std::cos(angle + spread) * len, std::sin(angle + spread) * len);
    QPolygonF head; head << tip << a << b;
    p.setBrush(p.pen().color());
    p.drawPolygon(head);
}

// 填充画刷：半透明取本色 40% alpha，实色取本色。
QBrush fillBrush(const Item& it) {
    switch (it.fillMode) {
    case FillMode::None:        return Qt::NoBrush;
    case FillMode::Translucent: {
        QColor c = it.color;
        c.setAlpha(102);
        return QBrush(c);
    }
    case FillMode::Solid:       return QBrush(it.color);
    }
    return Qt::NoBrush;
}

// 遮挡/模糊：区域像素化（8×8 块）+ 细网格（设计 backdrop blur + 9px 网格）。
// 柔化:按强度缩小再平滑放大(缩小时 Qt 做区域平均,放大双线性),全 QImage API、位深无关。
// 不可逆打码另有「马赛克」工具;这里求的是看不清,且可隐藏、可撤下。
void blurRegion(QImage& out, const QRect& regionIn, int strength) {
    const QRect region = regionIn.normalized().intersected(out.rect());
    if (region.width() < 2 || region.height() < 2) return;
    const int factor = qBound(2, strength, 25);
    const QImage small = out.copy(region).scaled(
        qMax(1, region.width() / factor), qMax(1, region.height() / factor),
        Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QPainter p(&out);
    p.drawImage(region.topLeft(), small.scaled(region.size(), Qt::IgnoreAspectRatio,
                                               Qt::SmoothTransformation));
}

void obscureRegion(QImage& out, const Item& it) {
    const QRect region = QRect(it.points[0], it.points[1]).normalized().intersected(out.rect());
    if (it.blurMode == BlurMode::Cover) {
        QPainter(&out).fillRect(region, QColor(0x1c, 0x24, 0x30));   // 设计「墨」
        return;
    }
    if (it.blurMode == BlurMode::Mosaic) {
        if (region.width() < 2 || region.height() < 2) return;
        const int cell = qBound(2, it.blurStrength, 64);
        for (int by = region.top(); by <= region.bottom(); by += cell) {
            const int yEnd = qMin(by + cell - 1, region.bottom());
            for (int bx = region.left(); bx <= region.right(); bx += cell) {
                const int xEnd = qMin(bx + cell - 1, region.right());
                qint64 sr = 0, sg = 0, sb = 0, count = 0;
                for (int y = by; y <= yEnd; ++y) {
                    for (int x = bx; x <= xEnd; ++x) {
                        const QColor c = out.pixelColor(x, y);
                        sr += c.red();
                        sg += c.green();
                        sb += c.blue();
                        ++count;
                    }
                }
                if (count <= 0) continue;
                const int ar = int(sr / count), ag = int(sg / count), ab = int(sb / count);
                for (int y = by; y <= yEnd; ++y) {
                    for (int x = bx; x <= xEnd; ++x) {
                        QColor dst = out.pixelColor(x, y);
                        dst.setRgb(ar, ag, ab, dst.alpha());
                        out.setPixelColor(x, y, dst);
                    }
                }
            }
        }
        return;
    }
    blurRegion(out, region, it.blurStrength);
}

QPainterPath buildSmoothFreehandPath(const QVector<QPoint>& pts) {
    QPainterPath path;
    if (pts.isEmpty()) return path;
    path.moveTo(QPointF(pts.first()));
    if (pts.size() == 1) {
        path.lineTo(QPointF(pts.first()) + QPointF(0.01, 0.0));
        return path;
    }
    if (pts.size() == 2) {
        path.lineTo(QPointF(pts[1]));
        return path;
    }
    const int n = int(pts.size());
    for (int i = 0; i < n - 1; ++i) {
        const QPointF p0(pts[qMax(0, i - 1)]);
        const QPointF p1(pts[i]);
        const QPointF p2(pts[i + 1]);
        const QPointF p3(pts[qMin(n - 1, i + 2)]);
        path.cubicTo(p1 + (p2 - p0) / 6.0, p2 - (p3 - p1) / 6.0, p2);
    }
    return path;
}

void drawItem(QPainter& p, const Item& it) {
    if (it.points.isEmpty()) return;
    p.setOpacity(qBound(0.0, it.opacity, 1.0));
    QPen pen(it.color);
    pen.setWidth(qMax(1, it.lineWidth));
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    p.setBrush(fillBrush(it));

    switch (it.type) {
    case Type::Line:
        if (it.points.size() >= 2) p.drawLine(it.points[0], it.points[1]);
        break;
    case Type::Arrow:
        if (it.points.size() >= 2) {
            p.drawLine(it.points[0], it.points[1]);
            if (it.arrowCap != ArrowCap::None)
                drawArrowHead(p, it.points[0], it.points[1], it.lineWidth);
            if (it.arrowCap == ArrowCap::Both)
                drawArrowHead(p, it.points[1], it.points[0], it.lineWidth);
        }
        break;
    case Type::Rect:
        if (it.points.size() >= 2)
            p.drawRect(QRect(it.points[0], it.points[1]).normalized());
        break;
    case Type::Ellipse:
        if (it.points.size() >= 2)
            p.drawEllipse(QRect(it.points[0], it.points[1]).normalized());
        break;
    case Type::Freehand: {
        p.setBrush(Qt::NoBrush);
        if (it.smooth && it.points.size() >= 3) {
            p.drawPath(buildSmoothFreehandPath(it.points));
        } else {
            QPainterPath path(it.points.first());
            for (int i = 1; i < it.points.size(); ++i) path.lineTo(it.points[i]);
            p.drawPath(path);
        }
        break;
    }
    case Type::Text: {
        QFont f = p.font();
        f.setPointSize(qMax(1, it.fontPointSize));
        p.setFont(f);
        if (it.text.contains(QLatin1Char('\n'))) {
            const QFontMetrics fm = p.fontMetrics();
            const QStringList lines = it.text.split(QLatin1Char('\n'));
            if (it.textBackplate) {
                const QRect plate = boundingRect(it);
                p.save();
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(24, 28, 36, 158));
                p.drawRoundedRect(plate, 4, 4);
                p.restore();
                p.setPen(pen);
            }
            const QPoint basePt = it.points.first();
            const int step = fm.lineSpacing();
            for (int i = 0; i < lines.size(); ++i)
                p.drawText(QPoint(basePt.x(), basePt.y() + i * step), lines[i]);
            break;
        }
        if (it.textBackplate) {
            // 文字底色板：深色胶囊衬底保证可读性（设计默认勾选）。
            const QFontMetrics fm = p.fontMetrics();
            const QRect tr = fm.boundingRect(it.text);
            QRect plate = tr.translated(it.points.first());
            plate.adjust(-6, -3, 6, 3);
            p.save();
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(24, 28, 36, 158));
            p.drawRoundedRect(plate, 4, 4);
            p.restore();
            p.setPen(pen);
        }
        p.drawText(it.points.first(), it.text);
        break;
    }
    case Type::Highlight:
        // 高亮马克笔：正片叠底半透明矩形或路径描边。
        if (it.highlightStroke || it.points.size() > 2) {
            p.save();
            p.setCompositionMode(QPainter::CompositionMode_Multiply);
            p.setOpacity(qBound(0.0, it.opacity, 1.0) * 0.5);
            QPen hiPen(it.color, qMax(12, it.lineWidth * 4), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(hiPen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(it.smooth ? buildSmoothFreehandPath(it.points) : [&] {
                QPainterPath path(it.points.first());
                for (int i = 1; i < it.points.size(); ++i) path.lineTo(it.points[i]);
                return path;
            }());
            p.restore();
        } else if (it.points.size() >= 2) {
            p.save();
            p.setCompositionMode(QPainter::CompositionMode_Multiply);
            p.setOpacity(qBound(0.0, it.opacity, 1.0) * 0.5);
            p.setPen(Qt::NoPen);
            p.setBrush(it.color);
            p.drawRect(QRect(it.points[0], it.points[1]).normalized());
            p.restore();
        }
        break;
    case Type::Callout: {
        // 气泡：白底圆角框 + 本色描边 + 标题/描述 + 指向尾巴三角。
        const QRect box = calloutBox(it);
        const QPoint tail = it.points.value(1, box.center() + QPoint(0, box.height()));
        QPainterPath path;
        path.addRoundedRect(box, 6, 6);
        // 尾巴三角：从框底边中点向 tail。
        const QPoint anchor(box.center().x(), box.bottom());
        QPolygonF tri;
        tri << QPointF(anchor.x() - 7, box.bottom())
            << QPointF(anchor.x() + 7, box.bottom())
            << QPointF(tail);
        path.addPolygon(tri);
        p.setPen(QPen(it.color, qMax(1, it.lineWidth)));
        p.setBrush(QColor(255, 255, 255, 242));
        p.drawPath(path.simplified());
        QFont f = p.font();
        f.setPointSize(qMax(8, it.fontPointSize));
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(30, 35, 48));
        const int lineH = qMax(8, it.fontPointSize) + 6;
        p.drawText(QRect(box.left() + 8, box.top() + 4, box.width() - 16, lineH),
                   Qt::AlignLeft | Qt::AlignVCenter, it.text);
        if (!it.text2.isEmpty()) {
            f.setBold(false);
            p.setFont(f);
            p.setPen(QColor(96, 104, 118));
            p.drawText(QRect(box.left() + 8, box.top() + 4 + lineH,
                             box.width() - 16, lineH),
                       Qt::AlignLeft | Qt::AlignVCenter, it.text2);
        }
        break;
    }
    case Type::StepNumber: {
        // 步骤序号：本色圆徽 + 内白环 + 白字。
        const int d = stepBadgeDiameter(it);
        const QRect circle(it.points.first() - QPoint(d / 2, d / 2), QSize(d, d));
        p.setPen(Qt::NoPen);
        p.setBrush(it.color);
        p.drawEllipse(circle);
        p.setPen(QPen(QColor(255, 255, 255, 210), 1));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(circle.adjusted(2, 2, -2, -2));
        QFont f = p.font();
        f.setPointSize(qMax(8, d * 14 / 26));
        f.setBold(true);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(circle, Qt::AlignCenter, QString::number(it.number));
        break;
    }
    case Type::Blur:
        break;   // 像素化需底图，flatten 内特殊处理
    }
}

}  // namespace

int Document::add(const Item& item) {
    const int id = m_nextId++;
    m_entries.append({id, item});   // 末尾 = 最顶层
    return id;
}

bool Document::remove(int id) {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == id) { m_entries.removeAt(i); return true; }
    }
    return false;
}

bool Document::move(int id, const QPoint& delta) {
    for (auto& e : m_entries) {
        if (e.id == id) {
            for (QPoint& pt : e.item.points) pt += delta;
            return true;
        }
    }
    return false;
}

const Item* Document::item(int id) const {
    for (const auto& e : m_entries)
        if (e.id == id) return &e.item;
    return nullptr;
}

Item* Document::mutableItem(int id) {
    for (auto& e : m_entries)
        if (e.id == id) return &e.item;
    return nullptr;
}

int Document::count() const noexcept { return int(m_entries.size()); }

bool Document::setVisible(int id, bool on) {
    if (Item* it = mutableItem(id)) { it->visible = on; return true; }
    return false;
}

int Document::maxStepNumber() const {
    int maxN = 0;
    for (const auto& e : m_entries)
        if (e.item.type == Type::StepNumber) maxN = qMax(maxN, e.item.number);
    return maxN;
}

int Document::hitTest(const QPoint& p) const {
    // 自顶向下（末尾最顶）首个可见形状命中者。
    for (int i = m_entries.size() - 1; i >= 0; --i) {
        if (!m_entries[i].item.visible) continue;
        if (hitsItem(m_entries[i].item, p)) return m_entries[i].id;
    }
    return -1;
}

bool Document::raiseToTop(int id) {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == id) {
            m_entries.append(m_entries.takeAt(i));
            return true;
        }
    }
    return false;
}

QList<int> Document::idsByZ() const {
    QList<int> ids;
    for (const auto& e : m_entries) ids << e.id;
    return ids;
}

QImage Document::flatten(const QImage& base) const {
    if (base.isNull()) return {};
    if (m_entries.isEmpty()) return base;   // 无标注时原样返回（含原格式）
    // 16h(设计 D8):高位深底图经 RGBA64_Premultiplied 画布中转(QPainter
    // 64-bit 快路径,矢量元素合成 16-bit 域;blurRegion 全 QImage API,
    // 位深无关),出口转回非预乘;8-bit 路径不变。保真边界:不透明像素
    // 预乘往返位级无损;半透明像素 unpremul 舍入随 1/alpha 放大,不承诺
    // 位级保真(照片底图通常全不透明)。
    const qreal origDpr = base.devicePixelRatio();
    const int origDpmX = base.dotsPerMeterX();
    const int origDpmY = base.dotsPerMeterY();
    const bool deep = janus::core::isDeepColor(base);
    QImage out = base.convertToFormat(deep ? QImage::Format_RGBA64_Premultiplied
                                           : QImage::Format_ARGB32);
    // Document coordinates and font metrics are physical pixels [0..width()-1, 0..height()-1]
    // at default QImage DPI; reset working buffer DPR to 1.0 and default dotsPerMeter so
    // QPainter and blurRegion() do not double-scale on HiDPI or custom-pHYs base images.
    out.setDevicePixelRatio(1.0);
    const QImage defaultDpiProbe(1, 1, QImage::Format_ARGB32);
    out.setDotsPerMeterX(defaultDpiProbe.dotsPerMeterX());
    out.setDotsPerMeterY(defaultDpiProbe.dotsPerMeterY());
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, false);   // 像素级断言需关抗锯齿
    for (const auto& e : m_entries) {                 // 自底向上
        if (!e.item.visible) continue;                // 图层眼睛
        if (e.item.type == Type::Blur) {
            // 遮挡/模糊直接改写底图区域（需已合成的像素）。
            if (e.item.points.size() >= 2) {
                p.end();
                obscureRegion(out, e.item);
                p.begin(&out);
                p.setRenderHint(QPainter::Antialiasing, false);
            }
            continue;
        }
        p.save();
        drawItem(p, e.item);
        p.restore();
    }
    p.end();
    QImage result = deep ? out.convertToFormat(QImage::Format_RGBA64) : out;
    if (origDpmX > 0)
        result.setDotsPerMeterX(origDpmX);
    if (origDpmY > 0)
        result.setDotsPerMeterY(origDpmY);
    if (std::isfinite(origDpr) && origDpr > 0.0)
        result.setDevicePixelRatio(origDpr);
    return result;
}

}  // namespace annotation
