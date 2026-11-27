#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

// B3-T2 / R30: OpenEXR v2 floating-point image source.
// Supports single-part scanline and tiled EXR (HALF / FLOAT / UINT channels)
// with NONE, RLE, ZIPS, and ZIP compression. Outputs QImage::Format_RGBA32FPx4
// in linear floating-point without silently clamping HDR values > 1.0.
class JANUS_CORE_API ExrImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magicHeader,
                          const QString&     filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 18; }
    QString     name() const override { return QStringLiteral("ExrImageSource"); }
};

}  // namespace janus::core
