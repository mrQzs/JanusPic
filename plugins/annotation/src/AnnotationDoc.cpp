#include "AnnotationDoc.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygon>
#include <QtMath>

#include <cmath>

namespace annotation {

namespace {

// 对象的命中包围盒（线/箭头按线宽外扩，便于点选）。
QRect boundingRect(const Item& it) {
    if (it.points.isEmpty()) return {};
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

// 形状感知命中：线类按点到线段距离，矩形/椭圆/文字按其几何区域（Codex review P2）。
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
    case Type::Rect:
        // 填充：区域内命中；描边：仅边框附近命中。
        if (it.points.size() >= 2) {
            const QRect r = QRect(it.points[0], it.points[1]).normalized();
            if (it.filled) return r.adjusted(-tol, -tol, tol, tol).contains(p);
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
            if (it.filled) return inside(tol, tol);          // 填充：区域内命中
            // 描边：在外椭圆内但不在内椭圆内（仅描边环带，空心中心不命中）。
            return inside(tol, tol) && !inside(-tol, -tol);
        }
        return false;
    case Type::Text:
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

void drawItem(QPainter& p, const Item& it) {
    if (it.points.isEmpty()) return;
    p.setOpacity(qBound(0.0, it.opacity, 1.0));
    QPen pen(it.color);
    pen.setWidth(qMax(1, it.lineWidth));
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    p.setBrush(it.filled ? QBrush(it.color) : Qt::NoBrush);

    switch (it.type) {
    case Type::Line:
        if (it.points.size() >= 2) p.drawLine(it.points[0], it.points[1]);
        break;
    case Type::Arrow:
        if (it.points.size() >= 2) {
            p.drawLine(it.points[0], it.points[1]);
            drawArrowHead(p, it.points[0], it.points[1], it.lineWidth);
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
        p.drawText(it.points.first(), it.text);
        break;
    }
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

int Document::count() const noexcept { return int(m_entries.size()); }

int Document::hitTest(const QPoint& p) const {
    // 自顶向下（末尾最顶）首个形状命中者。
    for (int i = m_entries.size() - 1; i >= 0; --i)
        if (hitsItem(m_entries[i].item, p)) return m_entries[i].id;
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
    QImage out = base.convertToFormat(QImage::Format_ARGB32);
    if (m_entries.isEmpty()) return base;   // 无标注时原样返回（含原格式）
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, false);   // 像素级断言需关抗锯齿
    for (const auto& e : m_entries) {                 // 自底向上
        p.save();
        drawItem(p, e.item);
        p.restore();
    }
    p.end();
    return out;
}

}  // namespace annotation
