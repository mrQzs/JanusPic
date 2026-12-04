#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

// Default fallback image source backed by QImageReader / QMovie. Handles the
// formats Qt supports out of the box (PNG/JPG/BMP/GIF/WebP via the standard
// Qt imageformats plugins). Plugins ship higher-priority sources for TIFF /
// RAW / HEIC / etc.
class JANUS_CORE_API QtImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 0; }
    QString     name() const override { return QStringLiteral("QtImageSource"); }

    // R1/T4.2:显式分配上限(MB,默认 512)——不再依赖 Qt 默认 allocation
    // limit 的版本可变值;超限 read() 失败→open 返回 nullptr 走回退语义。
    static void setAllocationLimitMbForTest(int mb);
};

}  // namespace janus::core
