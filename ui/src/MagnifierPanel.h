#pragma once

#include <QImage>
#include <QPoint>
#include <QWidget>

class QPaintEvent;

namespace janus::ui {

// 片G1(F04/P22)画中画放大面板:常驻画布一角的小窗,放大显示鼠标所在区域的细节
// (修图审片用)。仿 AerialOverlay——viewport 子控件,自身只做采样绘制 + 准星,不感知主
// 视图;ImageView 负责显隐、喂显示帧/聚焦点、定位。点击穿透(不拦鼠标,保证悬停追踪不断)。
// 放大用 QPainter 反向采样(源区 → 面板整幅,最近邻),与 P21 放大镜同一「逆向采样」思路。
class MagnifierPanel final : public QWidget {
    Q_OBJECT
public:
    explicit MagnifierPanel(QWidget* parent = nullptr);

    // 显示帧(已应用旋转/翻转、降 8 的显示像素,与 ImageView::mapToScene 同坐标空间)。
    // 空图 → 不可绘制态。
    void setSource(const QImage& shown);
    // 聚焦的显示像素坐标(面板中心对应此像素);越界由采样自然裁剪。
    void setFocusPoint(QPoint centerInImage);
    void setZoom(int factor);                    // 放大倍数，钳 [2,16]，默认 3
    int  zoom() const noexcept { return m_zoom; }
    bool hasSource() const noexcept { return !m_shown.isNull(); }
    QPoint focusPointForTest() const noexcept { return m_center; }   // 片G1 聚焦点回读

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QImage m_shown;              // 采样源(显示帧)
    QPoint m_center{0, 0};       // 聚焦显示像素
    int    m_zoom = 3;
};

}  // namespace janus::ui
