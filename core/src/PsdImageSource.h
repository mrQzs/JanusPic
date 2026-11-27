#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

// B3-T2 / R30: Read-only PSD (v1) & PSB (v2) merged composite preview source.
// Reads the flattened composite image section with strict working-set memory
// checks; explicitly rejects files saved without Maximize Compatibility
// (VersionInfo 0x0421 hasRealMergedData == 0) instead of faking layer renders.
class JANUS_CORE_API PsdImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magicHeader,
                          const QString&     filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 18; }
    QString     name() const override { return QStringLiteral("PsdImageSource"); }
};

}  // namespace janus::core
