#include "AerialOverlay.h"

#include "janus/core/OklchColor.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPen>

namespace janus::ui {

AerialOverlay::AerialOverlay(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
}

void AerialOverlay::setImageData(const QImage& preview, QSize imageSize) {
    m_preview   = preview;
    m_imageSize = imageSize;
    if (m_preview.isNull() || m_imageSize.isEmpty()) {
        m_visibleInImage = QRectF();
        resize(0, 0);
    } else {
        resize(m_preview.size());
    }
    update();
}

void AerialOverlay::setVisibleRectInImage(const QRectF& rectInImage) {
    if (m_visibleInImage == rectInImage) return;
    m_visibleInImage = rectInImage;
    update();
}

QPointF AerialOverlay::overlayToImage(QPoint local) const {
    if (m_preview.isNull() || m_imageSize.isEmpty() ||
        m_preview.width() <= 0 || m_preview.height() <= 0) {
        return QPointF(0.0, 0.0);
    }
    const qreal sx = qreal(m_imageSize.width())  / qreal(m_preview.width());
    const qreal sy = qreal(m_imageSize.height()) / qreal(m_preview.height());
    return QPointF(qreal(local.x()) * sx, qreal(local.y()) * sy);
}

void AerialOverlay::paintEvent(QPaintEvent*) {
    if (!hasPreview()) return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRect r = rect();
    p.fillRect(r, QColor(0, 0, 0, 140));
    p.drawImage(r.topLeft(), m_preview);

    // 1px 浅边框区分浮层范围
    p.setPen(QPen(QColor(255, 255, 255, 60), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r.adjusted(0, 0, -1, -1));

    if (!m_visibleInImage.isEmpty() && !m_imageSize.isEmpty()) {
        const qreal sx = qreal(m_preview.width())  / qreal(m_imageSize.width());
        const qreal sy = qreal(m_preview.height()) / qreal(m_imageSize.height());
        QRectF mapped(m_visibleInImage.x() * sx,
                      m_visibleInImage.y() * sy,
                      m_visibleInImage.width()  * sx,
                      m_visibleInImage.height() * sy);
        mapped = mapped.intersected(QRectF(r));
        if (!mapped.isEmpty()) {
            // 可视框用品牌青（tokens.css --janus-cyan，跨主题恒定语义锚点）。
            const QColor cyan = core::oklchToSrgb(0.66, 0.115, 220.0);
            QColor line = cyan; line.setAlpha(230);
            QColor fill = cyan; fill.setAlpha(40);
            p.setPen(QPen(line, 2));
            p.setBrush(fill);
            p.drawRect(mapped);
        }
    }
}

void AerialOverlay::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !hasPreview()) {
        QWidget::mousePressEvent(e);
        return;
    }
    emit centerRequested(overlayToImage(e->pos()));
    e->accept();
}

void AerialOverlay::mouseMoveEvent(QMouseEvent* e) {
    if (!(e->buttons() & Qt::LeftButton) || !hasPreview()) {
        QWidget::mouseMoveEvent(e);
        return;
    }
    emit centerRequested(overlayToImage(e->pos()));
    e->accept();
}

}  // namespace janus::ui
