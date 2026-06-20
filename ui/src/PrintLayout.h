#pragma once

#include <QRectF>
#include <QSizeF>

namespace janus::ui {

// 把 imageSize 按比例（KeepAspectRatio）缩放塞入 pageRect 并居中。
// imageSize 或 pageRect 为空 → 返回空 QRectF()。
QRectF computePrintTarget(QSizeF imageSize, QRectF pageRect);

}  // namespace janus::ui
