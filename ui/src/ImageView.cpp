#include "ImageView.h"

#include "AerialOverlay.h"

#include <QColor>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QImage>
#include <QLabel>
#include <QMouseEvent>
#include <QMovie>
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

void ImageView::setDisplayImage(const QImage& shown) {
    if (m_placeholder) m_placeholder->hide();
    m_item->setPixmap(QPixmap::fromImage(shown));
    m_scene->setSceneRect(m_item->boundingRect());

    if (!shown.isNull()) {
        const QImage thumb = shown.scaled(
            kOverlayMaxEdge, kOverlayMaxEdge,
            Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (m_overlay) m_overlay->setImageData(thumb, shown.size());
    } else if (m_overlay) {
        m_overlay->setImageData(QImage(), QSize());
    }
}

void ImageView::setImage(const QImage& img) {
    stopMovie();
    m_source   = img;
    m_rotation = 0;
    m_flipH    = false;
    m_flipV    = false;
    setDisplayImage(img);   // 新图复位朝向，显示图即源图

    const QSize vp = viewport()->size();
    if (!img.isNull() && (img.width() > vp.width() || img.height() > vp.height()))
        fitToWindow();
    else
        actualSize();

    updateOverlay();
}

void ImageView::setMovie(QMovie* movie) {
    stopMovie();
    if (!movie) { clearImage(); return; }

    m_movie = movie;
    m_movie->setParent(this);

    // Reset orientation like setImage() does
    m_rotation = 0;
    m_flipH    = false;
    m_flipV    = false;

    if (m_placeholder) m_placeholder->hide();

    // Each decoded frame: update m_source and re-apply orientation transform
    connect(m_movie, &QMovie::frameChanged, this, [this](int) {
        const QImage frame = m_movie->currentImage();
        if (!frame.isNull()) { m_source = frame; applyOrientation(); }
    });

    // Prime the first frame so the view is non-empty before start()
    m_movie->jumpToFrame(0);
    const QImage first = m_movie->currentImage();
    if (!first.isNull()) {
        m_source = first;
        setDisplayImage(first);
        const QSize vp = viewport()->size();
        if (first.width() > vp.width() || first.height() > vp.height())
            fitToWindow();
        else
            actualSize();
        updateOverlay();
    }

    m_movie->start();
}

void ImageView::setColorPickerMode(bool on) {
    m_pickerMode = on;
    if (on) {
        setCursor(Qt::CrossCursor);
        setDragMode(QGraphicsView::NoDrag);
        setMouseTracking(true);
        viewport()->setMouseTracking(true);
    } else {
        unsetCursor();
        setDragMode(QGraphicsView::ScrollHandDrag);
        setMouseTracking(false);
        viewport()->setMouseTracking(false);
    }
}

// 将显示图像素坐标逆变换回 m_source 像素坐标（rotation/flipH/flipV 为正向变换参数）。
static QPoint viewportToSource(int rotation, bool flipH, bool flipV,
                                const QSize& displaySize, const QPoint& srcPixel)
{
    // srcPixel 已是显示图（transformed）坐标；变换是正交的，逆变换也是正交的。
    int x = srcPixel.x();
    int y = srcPixel.y();
    const int W = displaySize.width();
    const int H = displaySize.height();

    // 先逆翻转
    if (flipH) x = W - 1 - x;
    if (flipV) y = H - 1 - y;
    // 再逆旋转（旋转和翻转的顺序与 applyOrientation 一致：先旋转再翻转）
    int sx = x, sy = y;
    switch (rotation) {
        case 90:  sx = y;         sy = W - 1 - x; break;   // 逆时针90 = 顺时针270
        case 180: sx = W - 1 - x; sy = H - 1 - y; break;
        case 270: sx = H - 1 - y; sy = x;          break;
        default: break;
    }
    return {sx, sy};
}

void ImageView::mouseMoveEvent(QMouseEvent* e) {
    if (m_pickerMode && !m_source.isNull()) {
        // 从视口坐标 -> 场景坐标 -> 像素坐标（显示图）
        const QPointF scene = mapToScene(e->pos());
        const QPoint  disp(qRound(scene.x()), qRound(scene.y()));
        // 显示图尺寸 = m_item->pixmap().size()
        const QSize   dispSz = m_item ? m_item->pixmap().size() : QSize();
        if (!dispSz.isEmpty() && QRect(QPoint(0,0), dispSz).contains(disp)) {
            const QPoint src = viewportToSource(
                m_rotation, m_flipH, m_flipV, dispSz, disp);
            if (m_source.rect().contains(src)) {
                emit colorHovered(m_source.pixelColor(src), src);
            }
        }
    }
    QGraphicsView::mouseMoveEvent(e);
}

void ImageView::mouseReleaseEvent(QMouseEvent* e) {
    if (m_pickerMode && e->button() == Qt::LeftButton && !m_source.isNull()) {
        const QPointF scene = mapToScene(e->pos());
        const QPoint  disp(qRound(scene.x()), qRound(scene.y()));
        const QSize   dispSz = m_item ? m_item->pixmap().size() : QSize();
        if (!dispSz.isEmpty() && QRect(QPoint(0,0), dispSz).contains(disp)) {
            const QPoint src = viewportToSource(
                m_rotation, m_flipH, m_flipV, dispSz, disp);
            if (m_source.rect().contains(src)) {
                emit colorPicked(m_source.pixelColor(src), src);
            }
        }
    }
    QGraphicsView::mouseReleaseEvent(e);
}

void ImageView::applyOrientation() {
    if (m_source.isNull()) { setDisplayImage(QImage()); updateOverlay(); return; }

    QTransform t;
    if (m_rotation != 0) t.rotate(m_rotation);   // 先旋转
    if (m_flipH)         t.scale(-1.0, 1.0);      // 再翻转
    if (m_flipV)         t.scale(1.0, -1.0);

    const QImage shown = t.isIdentity()
        ? m_source
        : m_source.transformed(t, Qt::FastTransformation);   // 正交变换无插值
    setDisplayImage(shown);

    if (m_mode == Mode::Fit) refit();
    else                     setAbsoluteScale(m_scale);
    updateOverlay();
}

void ImageView::setOrientation(int rotation, bool flipH, bool flipV) {
    m_rotation = (((rotation / 90) % 4) + 4) % 4 * 90;   // 规整到 0/90/180/270
    m_flipH    = flipH;
    m_flipV    = flipV;
    applyOrientation();
}

void ImageView::rotateLeft()     { m_rotation = (m_rotation + 270) % 360; applyOrientation(); }
void ImageView::rotateRight()    { m_rotation = (m_rotation + 90)  % 360; applyOrientation(); }
void ImageView::flipHorizontal() { m_flipH = !m_flipH;                    applyOrientation(); }
void ImageView::flipVertical()   { m_flipV = !m_flipV;                    applyOrientation(); }
void ImageView::resetOrientation() {
    m_rotation = 0; m_flipH = false; m_flipV = false;
    applyOrientation();
}

void ImageView::stopMovie() {
    if (!m_movie) return;
    m_movie->stop();
    delete m_movie;
    m_movie = nullptr;
}

void ImageView::clearImage() {
    stopMovie();
    if (m_placeholder) m_placeholder->hide();
    m_source   = QImage();
    m_rotation = 0;
    m_flipH    = false;
    m_flipV    = false;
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