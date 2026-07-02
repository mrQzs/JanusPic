#include "PrintLayout.h"

#include <cmath>

namespace janus::ui {

QRectF computePrintTarget(QSizeF imageSize, QRectF pageRect) {
    if (imageSize.isEmpty() || pageRect.isEmpty()) return {};
    const QSizeF scaled = imageSize.scaled(pageRect.size(), Qt::KeepAspectRatio);
    QRectF target(QPointF(0, 0), scaled);
    target.moveCenter(pageRect.center());
    return target;
}

namespace print_layout {

QSize nupGrid(int count, bool landscapePaper) {
    QSize grid;   // (cols, rows) 纵向纸
    switch (count) {
    case 2:  grid = QSize(2, 1); break;
    case 4:  grid = QSize(2, 2); break;
    case 6:  grid = QSize(3, 2); break;
    case 9:  grid = QSize(3, 3); break;
    case 16: grid = QSize(4, 4); break;
    default: grid = QSize(2, 2); break;
    }
    return landscapePaper ? grid.transposed() : grid;
}

int contactSheetRows(double printableHeightMm, double printableWidthMm,
                     int columns, double gapMm) {
    if (columns < 1 || printableHeightMm <= 0.0 || printableWidthMm <= 0.0)
        return 1;
    const double cellW =
        (printableWidthMm - gapMm * (columns - 1)) / double(columns);
    if (cellW <= 0.0) return 1;
    const double cellH = cellW / 1.5;   // 图像单元按 3:2
    const int rows = int(std::floor((printableHeightMm + gapMm)
                                    / (cellH + gapMm)));
    return std::max(1, rows);
}

QVector<QRectF> cellRects(const QRectF& printableMm, int rows, int cols,
                          double gapMm) {
    QVector<QRectF> cells;
    if (rows < 1 || cols < 1 || printableMm.isEmpty()) return cells;
    const double cellW = (printableMm.width() - gapMm * (cols - 1)) / cols;
    const double cellH = (printableMm.height() - gapMm * (rows - 1)) / rows;
    if (cellW <= 0.0 || cellH <= 0.0) return cells;
    cells.reserve(rows * cols);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            cells.push_back(QRectF(printableMm.left() + c * (cellW + gapMm),
                                   printableMm.top() + r * (cellH + gapMm),
                                   cellW, cellH));
        }
    }
    return cells;
}

int pageCount(int totalImages, int cellsPerPage) {
    if (totalImages <= 0 || cellsPerPage <= 0) return 0;
    return (totalImages + cellsPerPage - 1) / cellsPerPage;
}

QRectF placeInCell(const QRectF& cellMm, QSize imagePx, ScaleMode mode,
                   double dpi, double customPercent, bool center,
                   bool rotateToFit, bool* rotated) {
    if (rotated) *rotated = false;
    if (cellMm.isEmpty() || imagePx.isEmpty()) return {};

    QSizeF shown(imagePx);
    // 旋转以适应：图与格横竖不合时按互换后的宽高摆放。
    const bool cellLandscape = cellMm.width() >= cellMm.height();
    const bool imgLandscape  = imagePx.width() >= imagePx.height();
    if (rotateToFit && cellLandscape != imgLandscape) {
        shown.transpose();
        if (rotated) *rotated = true;
    }

    QSizeF target;
    switch (mode) {
    case ScaleMode::Fit:
        target = shown.scaled(cellMm.size(), Qt::KeepAspectRatio);
        break;
    case ScaleMode::Fill:
        target = shown.scaled(cellMm.size(), Qt::KeepAspectRatioByExpanding);
        break;
    case ScaleMode::Actual: {
        // 物理尺寸：px / dpi × 25.4 = mm。
        const double safeDpi = dpi > 1.0 ? dpi : 300.0;
        target = QSizeF(shown.width() / safeDpi * 25.4,
                        shown.height() / safeDpi * 25.4);
        break;
    }
    case ScaleMode::Custom: {
        const QSizeF fit = shown.scaled(cellMm.size(), Qt::KeepAspectRatio);
        target = fit * (customPercent / 100.0);
        break;
    }
    }
    if (target.isEmpty()) return {};
    QRectF out(QPointF(0, 0), target);
    if (center)
        out.moveCenter(cellMm.center());
    else
        out.moveTopLeft(cellMm.topLeft());
    return out;
}

int estimateSeconds(int pages, LayoutMode mode) {
    const int perPage = (mode == LayoutMode::ContactSheet) ? 22 : 30;
    return std::max(0, pages) * perPage;
}

}  // namespace print_layout

}  // namespace janus::ui
