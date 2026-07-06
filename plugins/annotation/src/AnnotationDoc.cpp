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
    QRect r(it.points.first(), it.points.first());
    for (const QPoint& p : it.points) r = r.united(QRect(p, p));
    const int pad = qMax(it.lineWidth, it.type == Type::Text ? it.fontPointSize : 4);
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
void pixelateRegion(QImage& out, const QRect& regionIn) {
    const QRect region = regionIn.normalized().intersected(out.rect());
    if (region.width() < 2 || region.height() < 2) return;
    const QImage patch = out.copy(region);
    const int block = qMax(6, qMin(region.width(), region.height()) / 14);
    const QImage small = patch.scaled(
        qMax(1, region.width() / block), qMax(1, region.height() / block),
        Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const QImage mosaic = small.scaled(region.size(), Qt::IgnoreAspectRatio,
                                       Qt::FastTransformation);
    QPainter p(&out);
    p.drawImage(region.topLeft(), mosaic);
    // 9px 网格质感 + 内描边。
    p.setPen(QColor(255, 255, 255, 26));
    for (int x = region.left() + 9; x < region.right(); x += 9)
        p.drawLine(x, region.top(), x, region.bottom());
    for (int y = region.top() + 9; y < region.bottom(); y += 9)
        p.drawLine(region.left(), y, region.right(), y);
    p.setPen(QColor(0, 0, 0, 46));
    p.drawRect(region.adjusted(0, 0, -1, -1));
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
        QPainterPath path(it.points.first());
        for (int i = 1; i < it.points.size(); ++i) path.lineTo(it.points[i]);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        break;
    }
    case Type::Text: {
        QFont f = p.font();
        f.setPointSize(qMax(1, it.fontPointSize));
        p.setFont(f);
        if (it.textBackplate) {
            // 文字底色板：深色胶囊衬底保证可读性（设计默认勾选）。
            const QFontMetrics fm(f);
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
        // 高亮马克笔：正片叠底半透明矩形（设计 multiply + opacity .5）。
        if (it.points.size() >= 2) {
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
    // 64-bit 快路径,矢量元素合成 16-bit 域;pixelateRegion 全 QImage API,
    // 位深无关),出口转回非预乘;8-bit 路径不变。保真边界:不透明像素
    // 预乘往返位级无损;半透明像素 unpremul 舍入随 1/alpha 放大,不承诺
    // 位级保真(照片底图通常全不透明)。
    const bool deep = janus::core::isDeepColor(base);
    QImage out = base.convertToFormat(deep ? QImage::Format_RGBA64_Premultiplied
                                           : QImage::Format_ARGB32);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, false);   // 像素级断言需关抗锯齿
    for (const auto& e : m_entries) {                 // 自底向上
        if (!e.item.visible) continue;                // 图层眼睛
        if (e.item.type == Type::Blur) {
            // 遮挡/模糊直接改写底图区域（需已合成的像素）。
            if (e.item.points.size() >= 2) {
                p.end();
                pixelateRegion(out, QRect(e.item.points[0], e.item.points[1]));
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
    return deep ? out.convertToFormat(QImage::Format_RGBA64) : out;
}

}  // namespace annotation
