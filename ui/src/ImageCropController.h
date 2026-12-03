#pragma once

#include <QGraphicsView>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

#include <functional>

class QWidget;

namespace janus::ui {

class CropOverlay;

class ImageCropController {
public:
    struct CropHint {
        QString action;
        QString hint;
        QPixmap icon;
        int style = 0;
    };

    bool isActive() const noexcept { return m_active; }
    bool isDragging() const noexcept { return m_dragging; }
    QGraphicsView::DragMode dragModeBackup() const noexcept { return m_dragModeBackup; }

    void setHint(const QString& action, const QString& hint, const QPixmap& icon, int style);
    void begin(QWidget* viewport, QGraphicsView::DragMode currentDragMode, double aspectRatio);
    void finish(QWidget* viewport);
    void beginDrag(QWidget* viewport, const QPoint& pos);
    void updateDrag(const QPoint& pos, const std::function<QSize(const QRect&)>& bandToSourceSize);

    QRect currentBand(const QPoint& pos) const;
    static QRect bandToSourceRect(const QRect& band, const QSize& displaySize,
                                  const QSize& sourceSize,
                                  const std::function<QPointF(const QPoint&)>& mapToSceneFn,
                                  const std::function<QPoint(const QPoint&)>& displayToSourceFn);

private:
    CropOverlay* m_overlay = nullptr;
    CropHint m_hint;
    bool m_active = false;
    bool m_dragging = false;
    double m_aspect = 0.0;
    QPoint m_origin;
    QGraphicsView::DragMode m_dragModeBackup = QGraphicsView::NoDrag;
};

}  // namespace janus::ui
