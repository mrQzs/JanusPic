#pragma once

#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QVector>

namespace janus::ui {

// 把 imageSize 按比例（KeepAspectRatio）缩放塞入 pageRect 并居中。
// imageSize 或 pageRect 为空 → 返回空 QRectF()。
QRectF computePrintTarget(QSizeF imageSize, QRectF pageRect);

// P23 打印工作台版式几何（纯函数，mm 坐标；渲染与打印共用）。
namespace print_layout {

enum class LayoutMode { Single, NUp, ContactSheet };
enum class ScaleMode  { Fit, Fill, Actual, Custom };

// 多版网格（设计稿 NUP_GRID，返回 QSize(cols, rows)）：
// 纵向纸 2→1 行 2 列 / 4→2×2 / 6→2 行 3 列 / 9→3×3 / 16→4×4；
// 横向纸行列互换；非表内取值回退 2×2。
QSize nupGrid(int count, bool landscapePaper);

// 联系表行数：可打印区高度内按 3:2 单元 + 间距能排下的行数（下限 1）。
int contactSheetRows(double printableHeightMm, double printableWidthMm,
                     int columns, double gapMm);

// 把可打印区按 rows×cols + 间距切成单元矩形（行主序）。
QVector<QRectF> cellRects(const QRectF& printableMm, int rows, int cols,
                          double gapMm);

// 总页数：ceil(total/cellsPerPage)；非法输入返回 0。
int pageCount(int totalImages, int cellsPerPage);

// 单元内摆放图像。mode=Actual 用 dpi 换算物理尺寸；Custom 为 Fit 的
// customPercent%；Fill 返回按扩展铺满的矩形（可溢出单元，调用方剪裁）。
// rotateToFit 且图与格横竖不合时旋转（*rotated=true），返回旋转后
// 显示外接矩形，渲染方按 90° 旋转绘制。center=false 时靠左上。
QRectF placeInCell(const QRectF& cellMm, QSize imagePx, ScaleMode mode,
                   double dpi, double customPercent, bool center,
                   bool rotateToFit, bool* rotated);

// 预计耗时秒数（设计稿：联系表 22s/页，其余照片纸 30s/页）。
int estimateSeconds(int pages, LayoutMode mode);

}  // namespace print_layout

}  // namespace janus::ui
