#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>

namespace janus::core {

enum class PreviewChannel {
    Rgb = 0,
    Red,
    Green,
    Blue,
    Alpha,
    Luminance,
};

enum class ToneMapMode {
    Aces = 0,
    Reinhard,
    Linear,
};

struct FloatPreviewOptions {
    PreviewChannel channel = PreviewChannel::Rgb;
    float          exposureEv = 0.0f;   // clamped to [-6.0, +6.0]
    ToneMapMode    toneMap = ToneMapMode::Aces;

    bool operator==(const FloatPreviewOptions&) const = default;
};

JANUS_CORE_API bool isFloatImageFormat(QImage::Format format) noexcept;

// Converts a linear floating-point QImage (RGBA32FPx4 / RGBX32FPx4 / RGBA16FPx4 / RGBX16FPx4)
// to an 8-bit display ARGB32 QImage with exposure gain (2^EV), channel inspection,
// HDR-to-SDR tone mapping, and sRGB OETF without mutating or clamping the source image.
JANUS_CORE_API QImage renderFloatPreview(const QImage& floatImage,
                                         const FloatPreviewOptions& options = {});

}  // namespace janus::core
