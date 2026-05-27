#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

class OpenCvImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return -10; }
    QString     name() const override { return QStringLiteral("OpenCvImageSource"); }
};

}  // namespace janus::core
