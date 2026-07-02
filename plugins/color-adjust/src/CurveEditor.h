#pragma once

#include "ColorAdjustEngine.h"

#include <QWidget>

// P13 色调曲线编辑器：拖点 / 空白处单击加点 / 双击删点（端点除外）。
// 坐标归一化 0..1（左下暗右上亮），曲线经引擎 sampleCurve 渲染（同一
// PCHIP 实现，所见即所得）。
namespace color_adjust {

class CurveEditor final : public QWidget {
    Q_OBJECT
public:
    explicit CurveEditor(QWidget* parent = nullptr);

    void setPoints(const CurvePoints& points);   // 空 = 恒等对角线
    CurvePoints points() const { return m_points; }
    void reset();                                // 恢复恒等

    // 曲线着色（当前通道提示：RGB 白 / R / G / B）。
    void setCurveColor(const QColor& color);

signals:
    void curveChanged(const color_adjust::CurvePoints& points);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;

private:
    QPointF widgetToNorm(const QPoint& pos) const;
    QPoint  normToWidget(const QPointF& pt) const;
    int     hitPoint(const QPoint& pos) const;   // 命中控制点索引，未中 -1
    void    ensureEndpoints();

    CurvePoints m_points;      // 含端点，x 升序
    int         m_dragIndex = -1;
    QColor      m_color = Qt::white;
};

}  // namespace color_adjust
