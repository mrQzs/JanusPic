#include "CurveEditor.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace color_adjust {

namespace {
constexpr int kPad = 8;        // 画布内边距
constexpr int kHitRadius = 8;  // 控制点命中半径（像素）
}

CurveEditor::CurveEditor(QWidget* parent) : QWidget(parent) {
    const int edge = fontMetrics().height() * 10;
    setMinimumSize(edge, edge * 3 / 4);
    reset();
}

void CurveEditor::ensureEndpoints() {
    std::sort(m_points.begin(), m_points.end(),
              [](const QPointF& a, const QPointF& b) { return a.x() < b.x(); });
    if (m_points.isEmpty() || m_points.first().x() > 0.0001)
        m_points.prepend(QPointF(0.0, m_points.isEmpty() ? 0.0
                                                         : m_points.first().y()));
    if (m_points.last().x() < 0.9999)
        m_points.append(QPointF(1.0, m_points.last().y()));
    m_points.first().setX(0.0);
    m_points.last().setX(1.0);
}

void CurveEditor::setPoints(const CurvePoints& points) {
    m_points = points;
    if (m_points.size() < 2)
        m_points = {QPointF(0, 0), QPointF(1, 1)};
    ensureEndpoints();
    update();
}

void CurveEditor::reset() {
    m_points = {QPointF(0, 0), QPointF(1, 1)};
    update();
    emit curveChanged(m_points);
}

void CurveEditor::setCurveColor(const QColor& color) {
    m_color = color;
    update();
}

QPointF CurveEditor::widgetToNorm(const QPoint& pos) const {
    const double w = width() - 2 * kPad, h = height() - 2 * kPad;
    return QPointF(qBound(0.0, (pos.x() - kPad) / qMax(1.0, w), 1.0),
                   qBound(0.0, 1.0 - (pos.y() - kPad) / qMax(1.0, h), 1.0));
}

QPoint CurveEditor::normToWidget(const QPointF& pt) const {
    const double w = width() - 2 * kPad, h = height() - 2 * kPad;
    return QPoint(kPad + int(std::lround(pt.x() * w)),
                  kPad + int(std::lround((1.0 - pt.y()) * h)));
}

int CurveEditor::hitPoint(const QPoint& pos) const {
    for (int i = 0; i < m_points.size(); ++i) {
        const QPoint p = normToWidget(m_points[i]);
        if ((p - pos).manhattanLength() <= kHitRadius) return i;
    }
    return -1;
}

void CurveEditor::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    m_dragIndex = hitPoint(e->pos());
    if (m_dragIndex == -1) {
        // 空白处单击加点。
        const QPointF np = widgetToNorm(e->pos());
        int insert = int(m_points.size());
        for (int i = 0; i < m_points.size(); ++i) {
            if (np.x() < m_points[i].x()) { insert = i; break; }
        }
        m_points.insert(insert, np);
        m_dragIndex = insert;
        update();
        emit curveChanged(m_points);
    }
    e->accept();
}

void CurveEditor::mouseMoveEvent(QMouseEvent* e) {
    if (m_dragIndex < 0) return;
    QPointF np = widgetToNorm(e->pos());
    // 端点锁 x；中间点 x 被邻点夹住（保持单调可解）。
    if (m_dragIndex == 0) np.setX(0.0);
    else if (m_dragIndex == m_points.size() - 1) np.setX(1.0);
    else {
        const double lo = m_points[m_dragIndex - 1].x() + 0.01;
        const double hi = m_points[m_dragIndex + 1].x() - 0.01;
        np.setX(qBound(lo, np.x(), hi));
    }
    m_points[m_dragIndex] = np;
    update();
    emit curveChanged(m_points);
    e->accept();
}

void CurveEditor::mouseReleaseEvent(QMouseEvent* e) {
    m_dragIndex = -1;
    e->accept();
}

void CurveEditor::mouseDoubleClickEvent(QMouseEvent* e) {
    const int idx = hitPoint(e->pos());
    // 双击删点（端点不可删）。
    if (idx > 0 && idx < m_points.size() - 1) {
        m_points.removeAt(idx);
        update();
        emit curveChanged(m_points);
    }
    e->accept();
}

void CurveEditor::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRect area = rect().adjusted(kPad, kPad, -kPad, -kPad);
    p.fillRect(rect(), QColor(0x14, 0x17, 0x1e));
    // 四分格。
    p.setPen(QColor(255, 255, 255, 22));
    for (int i = 1; i < 4; ++i) {
        const int x = area.left() + area.width() * i / 4;
        const int y = area.top() + area.height() * i / 4;
        p.drawLine(x, area.top(), x, area.bottom());
        p.drawLine(area.left(), y, area.right(), y);
    }
    // 对角参考线。
    p.setPen(QColor(255, 255, 255, 34));
    p.drawLine(area.bottomLeft(), area.topRight());

    // 曲线（引擎同源 PCHIP 采样）。
    uchar lut[256];
    sampleCurve(m_points, lut);
    QPainterPath path;
    for (int i = 0; i < 256; ++i) {
        const QPoint pt = normToWidget(QPointF(i / 255.0, lut[i] / 255.0));
        if (i == 0) path.moveTo(pt);
        else path.lineTo(pt);
    }
    p.setPen(QPen(m_color, 2));
    p.drawPath(path);

    // 控制点。
    for (const QPointF& pt : m_points) {
        const QPoint c = normToWidget(pt);
        p.setBrush(m_color);
        p.setPen(QPen(QColor(20, 24, 30), 1.5));
        p.drawEllipse(c, 4, 4);
    }
}

}  // namespace color_adjust
