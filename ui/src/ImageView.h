#pragma once

#include "janus/core/IPyramidViewer.h"

#include <QGraphicsView>

class QGraphicsScene;
class QGraphicsPixmapItem;
class QImage;
class QLabel;
class QResizeEvent;
class QWheelEvent;

namespace janus::ui {

// 看图画布：QGraphicsView + 单个 pixmap item。滚轮指针锚定缩放、拖拽平移。
class ImageView final : public QGraphicsView, public janus::core::IPyramidViewer {
    Q_OBJECT
public:
    explicit ImageView(QWidget* parent = nullptr);
    ~ImageView() override;

    void setImage(const QImage& img);   // 替换当前图，按默认模式（大于视口->适应，否则 1:1）
    void clearImage();
    void setPlaceholder(const QString& text);   // 显示居中提示（如“加载中…”），清空当前图

    // IPyramidViewer
    QSize   imageSize() const noexcept override;
    qreal   zoom()      const noexcept override;
    void    setZoom(qreal factor)       override;
    QPointF center()    const noexcept  override;
    void    setCenter(QPointF pt)       override;

public slots:
    void fitToWindow();   // 模式 -> Fit
    void actualSize();    // 模式 -> Actual（1:1）
    void zoomIn();        // 模式 -> Free
    void zoomOut();

signals:
    void zoomChanged(qreal factor);

protected:
    void wheelEvent(QWheelEvent* e)   override;
    void resizeEvent(QResizeEvent* e) override;

private:
    enum class Mode { Fit, Actual, Free };
    void setAbsoluteScale(qreal s);   // 围绕视图中心，钳制到 [kMin,kMax]
    void zoomBy(qreal factor);        // 围绕视图中心相对缩放
    void refit();                     // fitInView + 同步 m_scale

    QGraphicsScene*      m_scene       = nullptr;
    QGraphicsPixmapItem* m_item        = nullptr;
    QLabel*              m_placeholder = nullptr;
    Mode                 m_mode        = Mode::Fit;
    qreal                m_scale       = 1.0;

    static constexpr qreal kMin  = 0.02;
    static constexpr qreal kMax  = 64.0;
    static constexpr qreal kStep = 1.25;
};

}  // namespace janus::ui
