#include "janus/core/ImageAttributes.h"

#include <QColorSpace>

namespace janus::core {

void copyImageAttributes(const QImage& source, QImage& target) {
    target.setColorSpace(source.colorSpace());
    target.setDotsPerMeterX(source.dotsPerMeterX());
    target.setDotsPerMeterY(source.dotsPerMeterY());
    target.setDevicePixelRatio(source.devicePixelRatio());
    for (const auto& key : source.textKeys()) target.setText(key, source.text(key));
}

} // namespace janus::core
