#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

// Default fallback image source backed by QImageReader / QMovie. Handles the
// formats Qt supports out of the box (PNG/JPG/BMP/GIF/WebP via the standard
// Qt imageformats plugins). Plugins ship higher-priority sources for TIFF /
// RAW / HEIC / etc.
class QtImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 0; }
    QString     name() const override { return QStringLiteral("QtImageSource"); }
};

}  // namespace janus::core
