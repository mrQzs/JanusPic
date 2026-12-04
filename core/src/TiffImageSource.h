#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

class JANUS_CORE_API TiffImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 20; }
    QString     name() const override { return QStringLiteral("TiffImageSource"); }
};

}  // namespace janus::core
