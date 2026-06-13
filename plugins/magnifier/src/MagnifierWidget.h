#pragma once

#include "MagnifierEngine.h"

#include <QImage>
#include <QWidget>

// P21 放大镜浮窗：无边框置顶小窗，渲染 MagnifierEngine 补丁跟随鼠标。
// 直径固定，圆/方与倍率可设；setParams 重算补丁并重绘。
class MagnifierWidget final : public QWidget {
    Q_OBJECT
public:
    explicit MagnifierWidget(QWidget* parent = nullptr);

    // 设置内容：源图、聚焦的源图坐标、倍率、形状。直径由 widget 尺寸决定。
    void setParams(const QImage& src, const QPoint& centerInImage,
                   double zoom, magnifier::Shape shape);

    const QImage& patch() const noexcept { return m_patch; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QImage           m_patch;
    magnifier::Shape m_shape = magnifier::Shape::Circle;
};
