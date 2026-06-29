#include "AnnotationCanvas.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>

#include <algorithm>
#include <cmath>

namespace annotation {

namespace {
Type toolToType(AnnotationCanvas::Tool t) {
    switch (t) {
        case AnnotationCanvas::Tool::Ellipse:  return Type::Ellipse;
        case AnnotationCanvas::Tool::Arrow:    return Type::Arrow;
        case AnnotationCanvas::Tool::Line:     return Type::Line;
        case AnnotationCanvas::Tool::Freehand: return Type::Freehand;
        default:                               return Type::Rect;
    }
}
}  // namespace

AnnotationCanvas::AnnotationCanvas(Document* doc, QWidget* parent)
    : QWidget(parent), m_doc(doc) {
    setObjectName(QStringLiteral("annotationCanvas"));
    setMinimumSize(360, 300);
    setMouseTracking(true);
}

void AnnotationCanvas::setBase(const QImage& base) { m_base = base; update(); }

QRect AnnotationCanvas::displayRect() const {
    const QSize o = m_base.size();
    if (o.isEmpty()) return QRect();
    const int aw = width() - 2 * kMargin, ah = height() - 2 * kMargin;
    if (aw <= 0 || ah <= 0) return QRect();
    const double s = std::min(double(aw) / o.width(), double(ah) / o.height());
    const int w = int(std::lround(o.width() * s)), h = int(std::lround(o.height() * s));
    return QRect((width() - w) / 2, (height() - h) / 2, w, h);
}

QPoint AnnotationCanvas::widgetToImage(QPoint pos) const {
    const QRect dr = displayRect();
    if (dr.isEmpty() || m_base.isNull()) return QPoint();
    const double s = double(dr.width()) / m_base.width();
    int x = int(std::lround((pos.x() - dr.x()) / s));
    int y = int(std::lround((pos.y() - dr.y()) / s));
    x = std::clamp(x, 0, m_base.width()  - 1);
    y = std::clamp(y, 0, m_base.height() - 1);
    return QPoint(x, y);
}

static QPoint imageToWidget(QPoint img, const QRect& dr, const QImage& base) {
    if (dr.isEmpty() || base.isNull()) return dr.topLeft();
    const double s = double(dr.width()) / base.width();
    return QPoint(dr.x() + int(std::lround(img.x() * s)),
                  dr.y() + int(std::lround(img.y() * s)));
}

Item AnnotationCanvas::makeItem(const QVector<QPoint>& pts) const {
    Item it;
    it.type = toolToType(m_tool);
    it.points = pts;
    it.color = m_color;
    it.lineWidth = m_width;
    it.opacity = 1.0;
    it.filled = (it.type == Type::Rect || it.type == Type::Ellipse) ? m_filled : false;
    return it;
}

void AnnotationCanvas::commitDrag(QPoint end) {
    QVector<QPoint> pts;
    if (m_tool == Tool::Freehand) {
        // 补上释放点：释放前可能没有最后一次 move 事件，否则终点丢失/短笔被弃（Codex review P2）。
        if (m_path.isEmpty() || m_path.last() != end) m_path.push_back(end);
        pts = m_path;
        if (pts.size() < 2) { m_path.clear(); update(); return; }
    } else {
        if (m_startImg == end) { update(); return; }   // 零尺寸丢弃
        pts = {m_startImg, end};
    }
    if (m_doc) {
        m_doc->add(makeItem(pts));
        emit documentChanged();
    }
    m_path.clear();
    update();
}

void AnnotationCanvas::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !m_doc || m_base.isNull()) return;
    const QPoint img = widgetToImage(e->pos());
    if (m_tool == Tool::Select) {
        const int id = m_doc->hitTest(img);
        m_selected = id;
        emit selectionChanged(id);
        if (id != -1) {
            m_moving = true;
            m_lastImg = img;
            m_doc->raiseToTop(id);
            emit documentChanged();
        }
        update();
        return;
    }
    if (m_tool == Tool::Text) {
        emit textRequested(img);   // 文字定位点击，宿主取文本后回调 addText
        return;
    }
    m_dragging = true;
    m_startImg = m_curImg = img;
    m_path.clear();
    m_path.push_back(img);
    update();
}

void AnnotationCanvas::mouseMoveEvent(QMouseEvent* e) {
    if (!m_doc) return;
    if (m_moving && m_selected != -1) {
        const QPoint img = widgetToImage(e->pos());
        m_doc->move(m_selected, img - m_lastImg);
        m_lastImg = img;
        emit documentChanged();
        update();
    } else if (m_dragging) {
        m_curImg = widgetToImage(e->pos());
        if (m_tool == Tool::Freehand) m_path.push_back(m_curImg);
        update();
    }
}

void AnnotationCanvas::mouseReleaseEvent(QMouseEvent* e) {
    if (m_moving) { m_moving = false; return; }
    if (m_dragging) {
        m_dragging = false;
        commitDrag(widgetToImage(e->pos()));
    }
}

bool AnnotationCanvas::deleteSelected() {
    if (m_selected == -1 || !m_doc) return false;
    if (!m_doc->remove(m_selected)) return false;
    m_selected = -1;
    emit selectionChanged(-1);
    emit documentChanged();
    update();
    return true;
}

void AnnotationCanvas::clearSelection() {
    m_selected = -1;
    emit selectionChanged(-1);
    update();
}

void AnnotationCanvas::selectId(int id) {
    m_selected = (m_doc && m_doc->item(id)) ? id : -1;
    emit selectionChanged(m_selected);
    update();
}

void AnnotationCanvas::addText(QPoint imagePoint, const QString& text, int fontPointSize) {
    if (!m_doc || text.isEmpty()) return;
    Item it;
    it.type = Type::Text;
    it.text = text;
    it.color = m_color;
    it.fontPointSize = fontPointSize > 1 ? fontPointSize : 16;
    it.points = {imagePoint};
    m_doc->add(it);
    emit documentChanged();
    update();
}

void AnnotationCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Window).darker(115));
    const QRect dr = displayRect();
    if (m_base.isNull() || dr.isEmpty() || !m_doc) return;

    // 底图 + 全部标注（扁平化，所见即所得）。
    p.drawImage(dr, m_doc->flatten(m_base));

    // 选中对象高亮包围框。
    if (m_selected != -1) {
        if (const Item* it = m_doc->item(m_selected); it && !it->points.isEmpty()) {
            QRect bb(it->points.first(), it->points.first());
            for (const QPoint& pt : it->points) bb = bb.united(QRect(pt, pt));
            const QPoint a = imageToWidget(bb.topLeft(), dr, m_base);
            const QPoint b = imageToWidget(bb.bottomRight(), dr, m_base);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(120, 200, 230), 1.2, Qt::DashLine));
            p.drawRect(QRect(a, b).adjusted(-3, -3, 3, 3));
        }
    }

    // 正在绘制的预览。
    if (m_dragging) {
        p.setPen(QPen(m_color, m_width));
        p.setBrush(m_filled ? QBrush(m_color) : QBrush(Qt::NoBrush));
        const QPoint a = imageToWidget(m_startImg, dr, m_base);
        const QPoint b = imageToWidget(m_curImg, dr, m_base);
        switch (m_tool) {
            case Tool::Rect:    p.drawRect(QRect(a, b).normalized()); break;
            case Tool::Ellipse: p.drawEllipse(QRect(a, b).normalized()); break;
            case Tool::Line:
            case Tool::Arrow:   p.drawLine(a, b); break;
            case Tool::Freehand: {
                p.setBrush(Qt::NoBrush);
                for (int i = 1; i < m_path.size(); ++i)
                    p.drawLine(imageToWidget(m_path[i - 1], dr, m_base),
                               imageToWidget(m_path[i], dr, m_base));
                break;
            }
            default: break;
        }
    }
}

}  // namespace annotation
