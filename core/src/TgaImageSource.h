#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

// F26: Full-featured Truevision TGA (v1/v2) decoder supporting uncompressed and
// RLE-compressed truecolor (15/16/24/32-bit), grayscale (8/16-bit), and
// colormapped (8/16-bit) textures with strict DecodePolicy working-set guards.
class JANUS_CORE_API TgaImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magicHeader,
                          const QString&     filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 20; }
    QString     name() const override { return QStringLiteral("TgaImageSource"); }
};

}  // namespace janus::core
