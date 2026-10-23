#include "InpaintCanvas.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace inpaint {

InpaintCanvas::InpaintCanvas(const QImage& source, QWidget* parent)
    : QWidget(parent), m_source(source), m_mask(source.size()) {
    setObjectName(QStringLiteral("inpaintCanvas"));
    setMinimumSize(360, 300);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    updateCursor();
}

QTransform InpaintCanvas::imageTransform() const {
    QTransform transform;
    transform.translate(m_offset.x(), m_offset.y());
    transform.scale(m_zoom, m_zoom);
    return transform;
}

QPointF InpaintCanvas::imageToWidget(QPointF point) const { return imageTransform().map(point); }
QPointF InpaintCanvas::widgetToImage(QPointF point) const { return imageTransform().inverted().map(point); }

void InpaintCanvas::setBrushDiameter(int diameter) { m_diameter = std::clamp(diameter, 1, 2048); update(); }
void InpaintCanvas::setErase(bool erase) { m_erase = erase; updateCursor(); update(); }
void InpaintCanvas::setEditingEnabled(bool enabled) { m_editingEnabled = enabled; updateCursor(); update(); }
void InpaintCanvas::setView(View view) { m_view = view; updateCursor(); update(); }
void InpaintCanvas::setResult(const QImage& result) {
    m_result = result;
    update();
}

void InpaintCanvas::fitImage() {
    if (m_source.isNull()) return;
    m_fit = true;
    m_zoom = std::min(qreal(std::max(1, width() - 32)) / m_source.width(),
                      qreal(std::max(1, height() - 32)) / m_source.height());
    m_offset = QPointF((width() - m_source.width() * m_zoom) / 2,
                       (height() - m_source.height() * m_zoom) / 2);
    emit zoomChanged(m_zoom);
    update();
}

void InpaintCanvas::actualSize() {
    setZoom(1, QPointF(width() / 2., height() / 2.));
}

void InpaintCanvas::setZoom(qreal zoom, QPointF anchor) {
    if (m_source.isNull() || m_mask.drawing() || !std::isfinite(zoom)) return;
    const QPointF fixed = widgetToImage(anchor);
    m_fit = false;
    m_zoom = std::clamp(zoom, qreal(0.01), qreal(16));
    m_offset = anchor - fixed * m_zoom;
    emit zoomChanged(m_zoom);
    update();
}

void InpaintCanvas::undo() {
    if (!m_editingEnabled || !m_mask.canUndo()) return;
    emit maskAboutToChange();
    m_mask.undo();
    emit maskChanged();
    update();
}

void InpaintCanvas::redo() {
    if (!m_editingEnabled || !m_mask.canRedo()) return;
    emit maskAboutToChange();
    m_mask.redo();
    emit maskChanged();
    update();
}

void InpaintCanvas::clearMask() {
    if (!m_editingEnabled || m_mask.drawing() || !m_mask.hasSelection()) return;
    emit maskAboutToChange();
    m_mask.clear();
    emit maskChanged();
    update();
}

void InpaintCanvas::setStageColor(const QColor& color) {
    m_stage = color;
    update();
}

void InpaintCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), m_stage.isValid() ? m_stage : palette().color(QPalette::Dark));
    if (m_source.isNull()) return;
    const QRectF target = imageTransform().mapRect(QRectF(m_source.rect()));
    painter.save();
    painter.setClipRect(target);
    const QRect visible = target.toAlignedRect().intersected(rect());
    for (int y = visible.top(); y <= visible.bottom(); y += 12)
        for (int x = visible.left(); x <= visible.right(); x += 12)
            painter.fillRect(QRect(x, y, 12, 12), ((x / 12 + y / 12) % 2)
                ? palette().color(QPalette::AlternateBase) : palette().color(QPalette::Base));
    painter.setTransform(imageTransform());
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 1);
    const QImage& displayed = m_view == View::Result && !m_result.isNull() ? m_result : m_source;
    painter.drawImage(QRectF(m_source.rect()), displayed, QRectF(displayed.rect()));
    if (m_view == View::Mask && !m_mask.image().isNull()) {
        const auto& mask = m_mask.image();
        // Indexed color provides a translucent overlay without allocating a
        // source-sized RGBA copy on every brush move.
        QImage overlay(mask.constBits(), mask.width(), mask.height(), mask.bytesPerLine(), QImage::Format_Indexed8);
        static const QList<QRgb> colors = [] {
            QList<QRgb> table;
            table.reserve(256);
            for (int i = 0; i < 256; ++i) table.push_back(qRgba(245, 65, 75, i * 145 / 255));
            return table;
        }();
        overlay.setColorTable(colors);
        painter.drawImage(QPointF(0, 0), overlay);
    }
    painter.restore();
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(target);
    if (m_pointerInside && m_editingEnabled && m_view == View::Mask && !m_space && !m_panning) {
        const qreal radius = m_diameter * m_zoom / 2;
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(Qt::black, 3));
        painter.drawEllipse(m_cursor, radius, radius);
        painter.setPen(QPen(m_erase ? QColor(255, 225, 120) : QColor(Qt::white), 1));
        painter.drawEllipse(m_cursor, radius, radius);
    }
}

void InpaintCanvas::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (m_mask.drawing()) finishInteraction();
    if (m_fit) fitImage();
}

bool InpaintCanvas::event(QEvent* event) {
    switch (event->type()) {
    case QEvent::FocusOut:
    case QEvent::WindowDeactivate:
    case QEvent::Hide:
    case QEvent::UngrabMouse:
        finishInteraction();
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

void InpaintCanvas::finishInteraction() {
    m_space = false;
    m_panning = false;
    if (m_mask.drawing()) {
        m_mask.endStroke(widgetToImage(m_lastPointer));
        emit maskChanged();
    }
    updateCursor();
    update();
}

void InpaintCanvas::mousePressEvent(QMouseEvent* event) {
    setFocus(Qt::MouseFocusReason);
    m_cursor = event->position();
    m_lastPointer = event->position();
    m_pointerInside = true;
    if (!m_mask.drawing() && (event->button() == Qt::MiddleButton
                            || (event->button() == Qt::LeftButton && m_space))) {
        m_panning = true;
        m_fit = false;
        updateCursor();
        event->accept();
        return;
    }
    const QPointF point = widgetToImage(event->position());
    if (event->button() == Qt::LeftButton && m_editingEnabled && m_view == View::Mask
        && QRectF(m_source.rect()).contains(point)) {
        emit maskAboutToChange();
        m_mask.beginStroke(point, m_diameter, m_erase);
        update();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void InpaintCanvas::mouseMoveEvent(QMouseEvent* event) {
    m_cursor = event->position();
    m_pointerInside = rect().contains(event->position().toPoint());
    if (m_panning) {
        m_offset += event->position() - m_lastPointer;
    } else if (m_mask.drawing()) {
        m_mask.extendStroke(widgetToImage(event->position()));
    }
    m_lastPointer = event->position();
    update();
}

void InpaintCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (m_panning && (event->button() == Qt::MiddleButton || event->button() == Qt::LeftButton)) {
        m_offset += event->position() - m_lastPointer;
        m_panning = false;
        updateCursor();
    } else if (event->button() == Qt::LeftButton && m_mask.drawing()) {
        m_mask.endStroke(widgetToImage(event->position()));
        emit maskChanged();
    }
    update();
}

void InpaintCanvas::wheelEvent(QWheelEvent* event) {
    const qreal steps = !event->pixelDelta().isNull()
        ? event->pixelDelta().y() / 120. : event->angleDelta().y() / 120.;
    setZoom(m_zoom * std::pow(1.2, steps), event->position());
    event->accept();
}

void InpaintCanvas::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_space = true;
        updateCursor();
        event->accept();
    } else QWidget::keyPressEvent(event);
}

void InpaintCanvas::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_space = false;
        updateCursor();
        event->accept();
    } else QWidget::keyReleaseEvent(event);
}

void InpaintCanvas::leaveEvent(QEvent* event) {
    m_pointerInside = false;
    update();
    QWidget::leaveEvent(event);
}

void InpaintCanvas::updateCursor() {
    setCursor(m_panning ? Qt::ClosedHandCursor : m_space ? Qt::OpenHandCursor
        : m_editingEnabled && m_view == View::Mask ? Qt::CrossCursor : Qt::ArrowCursor);
}

} // namespace inpaint
