#include "ImageHistogram.h"

#include <QImage>
#include <QPainter>
#include <QRect>

#include <algorithm>

namespace janus::ui {

quint32 RgbHistogram::peak() const noexcept {
    quint32 m = 0;
    for (int i = 0; i < 256; ++i) {
        m = std::max(m, r[i]);
        m = std::max(m, g[i]);
        m = std::max(m, b[i]);
    }
    return m;
}

namespace {

void accumulate(RgbHistogram& h, const QImage& src) {
    const QImage img = (src.format() == QImage::Format_ARGB32)
                           ? src : src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int hh = img.height();
    for (int y = 0; y < hh; ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p = line[x];
            ++h.r[qRed(p)];
            ++h.g[qGreen(p)];
            ++h.b[qBlue(p)];
        }
    }
    h.total += quint32(w) * quint32(hh);
}

}  // namespace

RgbHistogram computeRgbHistogram(const QImage& src) {
    RgbHistogram h;
    if (!src.isNull()) accumulate(h, src);
    return h;
}

std::optional<RgbHistogram> computeRgbHistogramTiled(
    QSize fullSize,
    const std::function<QImage(const QRect&, const std::atomic_bool*)>& readRegion,
    const std::atomic_bool* cancel,
    const std::function<void(int)>& progress) {
    constexpr int kTile = 512;
    if (fullSize.isEmpty() || !readRegion) return std::nullopt;
    const int cols = (fullSize.width() + kTile - 1) / kTile;
    const int rows = (fullSize.height() + kTile - 1) / kTile;
    const qint64 tiles = qint64(cols) * rows;
    RgbHistogram h;
    qint64 done = 0;
    int reported = -1;
    for (int ty = 0; ty < rows; ++ty) {
        for (int tx = 0; tx < cols; ++tx) {
            if (cancel && cancel->load(std::memory_order_relaxed)) return std::nullopt;
            const QRect tile = QRect(tx * kTile, ty * kTile, kTile, kTile)
                                   .intersected(QRect(QPoint(0, 0), fullSize));
            const QImage pixels = readRegion(tile, cancel);
            if (pixels.isNull()) return std::nullopt;
            accumulate(h, pixels);
            const int percent = int(++done * 100 / tiles);
            if (progress && percent != reported) progress(reported = percent);
        }
    }
    return h;
}

HistogramView::HistogramView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("histogramView"));
}

void HistogramView::setImage(const QImage& img) {
    setHistogram(computeRgbHistogram(img));
}

void HistogramView::setHistogram(const RgbHistogram& hist) {
    m_hist = hist;
    update();
}

void HistogramView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    // 故意恒暗、不随主题：下方通道用 CompositionMode_Plus 加色叠绘，
    // 必须深底才能显现（浅底会冲到全白）。同专业修图软件直方图惯例。
    p.fillRect(rect(), QColor(0x16, 0x18, 0x1c));
    const quint32 pk = m_hist.peak();
    if (pk == 0) return;
    const int w = width();
    const int hh = height();
    auto drawChannel = [&](const std::array<quint32, 256>& bins, const QColor& col) {
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        for (int i = 0; i < 256; ++i) {
            const int bh = int(qreal(bins[i]) / pk * hh);
            if (bh <= 0) continue;
            const int x  = i * w / 256;
            const int x2 = (i + 1) * w / 256;
            p.drawRect(QRect(x, hh - bh, std::max(1, x2 - x), bh));
        }
    };
    p.setCompositionMode(QPainter::CompositionMode_Plus);   // 加色叠绘
    drawChannel(m_hist.r, QColor(220, 60, 60));
    drawChannel(m_hist.g, QColor(60, 200, 90));
    drawChannel(m_hist.b, QColor(70, 110, 230));
}

}  // namespace janus::ui
