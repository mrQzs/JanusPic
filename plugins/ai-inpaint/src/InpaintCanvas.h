#pragma once

#include "InpaintMask.h"

#include <QTransform>
#include <QWidget>

namespace inpaint {

class InpaintCanvas final : public QWidget {
    Q_OBJECT
public:
    enum class View { Mask, Original, Result };
    explicit InpaintCanvas(const QImage& source, QWidget* parent = nullptr);
    const InpaintMask& mask() const { return m_mask; }
    QTransform imageTransform() const;
    QPointF imageToWidget(QPointF point) const;
    QPointF widgetToImage(QPointF point) const;
    qreal zoom() const { return m_zoom; }
    void setBrushDiameter(int diameter);
    void setErase(bool erase);
    void setEditingEnabled(bool enabled);
    void setView(View view);
    void setStageColor(const QColor& color);   // B7-03 舞台底色(主题令牌)
    void setResult(const QImage& result);
    void fitImage();
    void actualSize();
    void setZoom(qreal zoom, QPointF anchor);
    void undo();
    void redo();
    void clearMask();

signals:
    void maskAboutToChange();
    void maskChanged();
    void zoomChanged(qreal zoom);

protected:
    bool event(QEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void keyReleaseEvent(QKeyEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    void updateCursor();
    void finishInteraction();
    QImage m_source;
    QImage m_result;
    InpaintMask m_mask;
    QPointF m_offset;
    QPointF m_lastPointer;
    QPointF m_cursor;
    qreal m_zoom = 1;
    int m_diameter = 30;
    View m_view = View::Mask;
    QColor m_stage;
    bool m_fit = true;
    bool m_erase = false;
    bool m_editingEnabled = true;
    bool m_space = false;
    bool m_panning = false;
    bool m_pointerInside = false;
};

} // namespace inpaint
