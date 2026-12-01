#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

// F26: Game texture DDS (legacy DX9 + DX10) decoder supporting BC1–BC5
// (DXT1/DXT2/DXT3/DXT4/DXT5/ATI1/ATI2/BC4/BC5), uncompressed RGBA/BGRA/RGB/L8,
// 16-bit RGBA64, and HDR RGBA16F/RGBA32F float surfaces with DecodePolicy guards.
class JANUS_CORE_API DdsImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magicHeader,
                          const QString&     filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 20; }
    QString     name() const override { return QStringLiteral("DdsImageSource"); }
};

}  // namespace janus::core
