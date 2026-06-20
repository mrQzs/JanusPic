#include "PrintLayout.h"

namespace janus::ui {

QRectF computePrintTarget(QSizeF imageSize, QRectF pageRect) {
    if (imageSize.isEmpty() || pageRect.isEmpty()) return {};
    const QSizeF scaled = imageSize.scaled(pageRect.size(), Qt::KeepAspectRatio);
    QRectF target(QPointF(0, 0), scaled);
    target.moveCenter(pageRect.center());
    return target;
}

}  // namespace janus::ui
