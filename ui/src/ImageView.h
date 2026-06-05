#pragma once

#include "janus/core/IPyramidViewer.h"

#include <QGraphicsView>

class QColor;
class QGraphicsScene;
class QGraphicsPixmapItem;
class QImage;
class QLabel;
class QMouseEvent;
class QMovie;
class QPoint;
class QResizeEvent;
class QWheelEvent;

namespace janus::ui {

class AerialOverlay;

// 看图画布：QGraphicsView + 单个 pixmap item。滚轮指针锚定缩放、拖拽平移。
class ImageView final : public QGraphicsView, public janus::core::IPyramidViewer {
    Q_OBJECT
public:
    explicit ImageView(QWidget* parent = nullptr);
    ~ImageView() override;

    void setImage(const QImage& img);   // 替换当前图，按默认模式（大于视口->适应，否则 1:1）
    void setMovie(QMovie* movie);       // 接管动画 GIF/WebP，nullptr 等同 clearImage()
    QImage currentSourceImage() const noexcept { return m_source; }   // 当前帧（含动画当前帧）
    void clearImage();
    void setPlaceholder(const QString& text);   // 显示居中提示（如”加载中…”），清空当前图

    // 鸟瞰图浮层：默认启用；不可见时不画，但仍生成缩略数据（按规格 §6 简化）。
    void setOverlayEnabled(bool on);
    bool overlayEnabled() const noexcept { return m_overlayEnabled; }

    // IPyramidViewer
    QSize   imageSize() const noexcept override;
    qreal   zoom()      const noexcept override;
    void    setZoom(qreal factor)       override;
    QPointF center()    const noexcept  override;
    void    setCenter(QPointF pt)       override;

    // 显示级朝向（旋转/翻转）：作用于显示，不改源图像。
    int  rotation()  const noexcept { return m_rotation; }   // 0/90/180/270
    bool flippedH()  const noexcept { return m_flipH; }
    bool flippedV()  const noexcept { return m_flipV; }
    void setOrientation(int rotation, bool flipH, bool flipV);   // 会话恢复用

public slots:
    void fitToWindow();   // 模式 -> Fit
    void actualSize();    // 模式 -> Actual（1:1）
    void zoomIn();        // 模式 -> Free
    void zoomOut();
    void rotateLeft();        // 逆时针 90°
    void rotateRight();       // 顺时针 90°
    void flipHorizontal();    // 水平翻转
    void flipVertical();      // 垂直翻转
    void resetOrientation();  // 复位为 0°、未翻转

    // P05 颜色拾取器：激活后光标变十字，移动时实时发出像素颜色，点击时发出 colorPicked。
    void setColorPickerMode(bool on);
    bool colorPickerMode() const noexcept { return m_pickerMode; }

signals:
    void zoomChanged(qreal factor);
    // 鼠标在图像上移动/悬停时持续发出（取色模式激活时）
    void colorHovered(QColor color, QPoint imagePos);
    // 鼠标左键点击时发出（取色模式激活时）
    void colorPicked(QColor color, QPoint imagePos);

protected:
    void mouseMoveEvent(QMouseEvent* e)    override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e)        override;
    void resizeEvent(QResizeEvent* e)      override;
    void scrollContentsBy(int dx, int dy)  override;

private:
    enum class Mode { Fit, Actual, Free };
    void setAbsoluteScale(qreal s);   // 围绕视图中心，钳制到 [kMin,kMax]
    void zoomBy(qreal factor);        // 围绕视图中心相对缩放
    void refit();                     // fitInView + 同步 m_scale
    void updateOverlay();             // 显隐规则 + 同步可见矩形
    void positionOverlay();           // 摆到视口右下角
    void stopMovie();                             // 停止并销毁 m_movie（idempotent）
    void setDisplayImage(const QImage& shown);   // 装载已是显示态的图（含 overlay 缩略数据）
    void applyOrientation();          // 由 m_source 经旋转/翻转算出显示图并重载
    bool pickHitTest(const QPointF& viewportPos, QColor& outColor, QPoint& outImgPos) const;

    QGraphicsScene*      m_scene           = nullptr;
    QGraphicsPixmapItem* m_item            = nullptr;
    QLabel*              m_placeholder     = nullptr;
    AerialOverlay*       m_overlay         = nullptr;
    QMovie*              m_movie           = nullptr;  // non-null while playing animation
    bool                 m_pickerMode      = false;
    bool                 m_overlayEnabled  = true;
    Mode                 m_mode            = Mode::Fit;
    qreal                m_scale           = 1.0;
    QImage               m_source;                 // 原始图像（朝向变换的输入）
    int                  m_rotation        = 0;    // 0/90/180/270，顺时针
    bool                 m_flipH           = false;
    bool                 m_flipV           = false;

    static constexpr qreal kMin  = 0.02;
    static constexpr qreal kMax  = 64.0;
    static constexpr qreal kStep = 1.25;
    static constexpr int   kOverlayMaxEdge = 180;
    static constexpr int   kOverlayMargin  = 12;
};

}  // namespace janus::ui
