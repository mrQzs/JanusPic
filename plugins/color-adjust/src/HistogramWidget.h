#pragma once

#include "Histogram.h"

#include <QWidget>

// P13 切片 3：分通道直方图显示控件。叠加 R/G/B 三通道（加色混合），
// 按 peak 归一化高度。setImage 重算并重绘。
class HistogramWidget final : public QWidget {
    Q_OBJECT
public:
    explicit HistogramWidget(QWidget* parent = nullptr);

    void setImage(const QImage& img);   // 重算直方图并刷新
    const color_adjust::Histogram& histogram() const noexcept { return m_hist; }

    QSize sizeHint() const override { return QSize(256, 120); }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    color_adjust::Histogram m_hist;
};
