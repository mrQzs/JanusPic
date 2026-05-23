#include "ImageView.h"

#include "AerialOverlay.h"

#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>
#include <QTransform>
#include <QWheelEvent>

#include <algorithm>

namespace janus::ui {

ImageView::ImageView(QWidget* parent) : QGraphicsView(parent) {
    m_scene = new QGraphicsScene(this);
    m_item  = m_scene->addPixmap(QPixmap());
    setScene(m_scene);

    setRenderHint(QPainter::SmoothPixmapTransform, true);
    setRenderHint(QPainter::Antialiasing, true);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setAlignment(Qt::AlignCenter);
    setBackgroundBrush(QColor(32, 32, 32));
    setFrameShape(QFrame::NoFrame);

    m_placeholder = new QLabel(viewport());
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setStyleSheet(QStringLiteral("color:#888; background:transparent; font-size:15px;"));
    m_placeholder->hide();

    m_overlay = new AerialOverlay(viewport());
    m_overlay->hide();
    connect(m_overlay, &AerialOverlay::centerRequested, this,
            [this](QPointF imagePos) {
                centerOn(imagePos);   // 触发 scrollContentsBy → updateOverlay
            });
}

ImageView::~ImageView() = default;

void ImageView::setImage(const QImage& img) {
    if (m_placeholder) m_placeholder->hide();
    m_item->setPixmap(QPixmap::fromImage(img));
    m_scene->setSceneRect(m_item->boundingRect());

    if (!img.isNull()) {
        const QImage thumb = img.scaled(
            kOverlayMaxEdge, kOverlayMaxEdge,
            Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (m_overlay) m_overlay->setImageData(thumb, img.size());
    } else if (m_overlay) {
        m_overlay->setImageData(QImage(), QSize());
    }

    const QSize vp = viewport()->size();
    if (!img.isNull() && (img.width() > vp.width() || img.height() > vp.height()))
        fitToWindow();
    else
        actualSize();

    updateOverlay();
}

void ImageView::clearImage() {
    if (m_placeholder) m_placeholder->hide();
    m_item->setPixmap(QPixmap());
    m_scene->setSceneRect(QRectF());
    if (m_overlay) m_overlay->setImageData(QImage(), QSize());
    updateOverlay();
}

void ImageView::setPlaceholder(const QString& text) {
    clearImage();
    if (!m_placeholder) return;
    m_placeholder->setText(text);
    m_placeholder->setGeometry(viewport()->rect());
    m_placeholder->show();
    m_placeholder->raise();
}

void ImageView::setOverlayEnabled(bool on) {
    if (m_overlayEnabled == on) return;
    m_overlayEnabled = on;
    updateOverlay();
}

QSize ImageView::imageSize() const noexcept {
    return m_item ? m_item->pixmap().size() : QSize();
}

qreal ImageView::zoom() const noexcept { return m_scale; }

QPointF ImageView::center() const noexcept {
    return mapToScene(viewport()->rect().center());
}

void ImageView::setCenter(QPointF pt) { centerOn(pt); }

void ImageView::setAbsoluteScale(qreal s) {
    s = std::clamp(s, kMin, kMax);
    const auto saved = transformationAnchor();
    setTransformationAnchor(QGraphicsView::AnchorViewCenter);
    QTransform t; t.scale(s, s);
    setTransform(t);
    setTransformationAnchor(saved);
    m_scale = s;
    emit zoomChanged(m_scale);
    updateOverlay();
}

void ImageView::zoomBy(qreal factor) { setAbsoluteScale(m_scale * factor); }

void ImageView::refit() {
    if (!m_item || m_item->pixmap().isNull()) return;
    fitInView(m_item, Qt::KeepAspectRatio);
    m_scale = transform().m11();
    emit zoomChanged(m_scale);
    updateOverlay();
}

void ImageView::fitToWindow() { m_mode = Mode::Fit;    refit(); }
void ImageView::actualSize()  { m_mode = Mode::Actual; setAbsoluteScale(1.0); }
void ImageView::zoomIn()      { m_mode = Mode::Free;   zoomBy(kStep); }
void ImageView::zoomOut()     { m_mode = Mode::Free;   zoomBy(1.0 / kStep); }

void ImageView::setZoom(qreal factor) { m_mode = Mode::Free; setAbsoluteScale(factor); }

void ImageView::wheelEvent(QWheelEvent* e) {
    if (!m_item || m_item->pixmap().isNull()) { QGraphicsView::wheelEvent(e); return; }
    const int dy = e->angleDelta().y();
    if (dy == 0) { QGraphicsView::wheelEvent(e); return; }

    qreal factor = dy > 0 ? kStep : 1.0 / kStep;
    const qreal target = std::clamp(m_scale * factor, kMin, kMax);
    factor = target / m_scale;                 // 钳制后的实际增量
    if (qFuzzyCompare(factor, qreal(1.0))) { e->accept(); return; }

    m_mode = Mode::Free;
    scale(factor, factor);                     // 相对缩放 + AnchorUnderMouse => 指针锚定
    m_scale = transform().m11();
    emit zoomChanged(m_scale);
    e->accept();
    updateOverlay();
}

void ImageView::resizeEvent(QResizeEvent* e) {
    QGraphicsView::resizeEvent(e);
    if (m_mode == Mode::Fit) refit();
    if (m_placeholder && m_placeholder->isVisible())
        m_placeholder->setGeometry(viewport()->rect());
    positionOverlay();
    updateOverlay();
}

void ImageView::scrollContentsBy(int dx, int dy) {
    QGraphicsView::scrollContentsBy(dx, dy);
    updateOverlay();
}

void ImageView::positionOverlay() {
    if (!m_overlay) return;
    const QRect vp = viewport()->rect();
    const QSize sz = m_overlay->size();
    if (sz.isEmpty()) return;
    m_overlay->move(vp.right()  - sz.width()  - kOverlayMargin + 1,
                    vp.bottom() - sz.height() - kOverlayMargin + 1);
}

void ImageView::updateOverlay() {
    if (!m_overlay) return;

    if (!m_overlayEnabled || !m_item || m_item->pixmap().isNull() ||
        !m_overlay->hasPreview()) {
        m_overlay->hide();
        return;
    }

    const QRectF imageRect(QPointF(0.0, 0.0), QSizeF(m_item->pixmap().size()));
    const QRectF visibleScene = mapToScene(viewport()->rect()).boundingRect();

    if (visibleScene.contains(imageRect)) {   // 全图可见 → 隐藏
        m_overlay->hide();
        return;
    }

    const QRectF visibleInImage = visibleScene.intersected(imageRect);
    m_overlay->setVisibleRectInImage(visibleInImage);
    positionOverlay();
    m_overlay->show();
    m_overlay->raise();
}

}  // namespace janus::ui