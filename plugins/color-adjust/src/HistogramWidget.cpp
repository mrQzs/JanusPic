#include "HistogramWidget.h"

#include <QPainter>
#include <QPaintEvent>

HistogramWidget::HistogramWidget(QWidget* parent) : QWidget(parent) {
    setMinimumSize(256, 80);
}

void HistogramWidget::setImage(const QImage& img) {
    m_hist = color_adjust::computeHistogram(img);
    update();
}

void HistogramWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    // 故意恒暗、不随主题：下方通道用 CompositionMode_Plus 加色叠绘，
    // 必须深底才能显现（浅底会冲到全白）。同专业修图软件直方图惯例。
    p.fillRect(rect(), QColor(24, 24, 24));

    const uint32_t peak = m_hist.peak();
    if (peak == 0) return;

    const double w = width();
    const double h = height();
    // 三通道加色叠加（Plus 混合），按 peak 归一化柱高。
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    const std::array<std::pair<const std::array<uint32_t, 256>*, QColor>, 3> channels{{
        {&m_hist.r, QColor(220, 60, 60)},
        {&m_hist.g, QColor(60, 200, 60)},
        {&m_hist.b, QColor(80, 120, 230)},
    }};
    for (const auto& [bins, color] : channels) {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        for (int i = 0; i < 256; ++i) {
            const uint32_t c = (*bins)[i];
            if (c == 0) continue;
            const double barH = double(c) / peak * h;
            const double x = double(i) / 256.0 * w;
            p.drawRect(QRectF(x, h - barH, w / 256.0 + 0.5, barH));
        }
    }
}
