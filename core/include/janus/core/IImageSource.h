#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/core/DecodePolicy.h"

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

#include <memory>

namespace janus::core {

class JANUS_CORE_API IImageStream {
public:
    virtual ~IImageStream() = default;

    virtual QSize   size() const noexcept   = 0;
    virtual int     frameCount() const noexcept { return 1; }
    virtual QImage  readFrame(int index = 0) = 0;

    // R1/T2.3(接口版本 2,ABI:janus-plugin-2.0):按目标尺寸解码——默认
    // 实现「全解后缩」保证所有实现语义可用;源可覆写为原生降采样(Qt 源经
    // setScaledSize 直达 libjpeg DCT 1/8..1/2)。target 空/不小于原图时等价
    // readFrame。**尾插虚函数对旧头编译的外部源插件不二进制兼容**——由
    // 插件 ABI 字符串 bump 拒载防护(设计 R1 §6.2;备选 IScaledImageStream
    // + dynamic_cast 记录在案)。
    virtual QImage  readFrameScaled(int index, const QSize& targetSize) {
        // 默认路径必须先全解。缩略图不应为了几十像素的输出分配
        // 近 1GiB 中间帧；超 256MiB 的源安全失败，支持 codec 级缩放的
        // 实现(Qt/WIC)会覆写本函数，不受该回退上限影响。
        const QSize fullSize = size();
        if (!targetSize.isEmpty() && fullSize.isValid() &&
            (fullSize.width() > targetSize.width() ||
             fullSize.height() > targetSize.height()) &&
            !fitsDecodeWorkingSet(fullSize, 8, 0, kMaxThumbnailFallbackBytes))
            return {};
        QImage full = readFrame(index);
        if (full.isNull() || targetSize.isEmpty() ||
            (full.width() <= targetSize.width() && full.height() <= targetSize.height()))
            return full;
        return full.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
};

// Optional mixin (ABI-safe for external IImageStream plugins): lets a stream
// report an actionable failure reason (e.g. unmaximized PSD or unsupported EXR
// compression) directly to DocumentSession instead of generic "decode failed".
class JANUS_CORE_API IDiagnosticImageStream {
public:
    virtual ~IDiagnosticImageStream() = default;
    virtual QString lastError() const = 0;
};

class JANUS_CORE_API IImageSource {
public:
    virtual ~IImageSource() = default;

    virtual bool canHandle(const QByteArray& magicHeader,
                           const QString&     filePath) const = 0;
    virtual std::unique_ptr<IImageStream> open(const QString& filePath) = 0;
    virtual QStringList supportedExtensions() const = 0;
    virtual int         priority() const { return 0; }
    virtual QString     name() const = 0;
};

class JANUS_CORE_API IImageSourceRegistry {
public:
    virtual ~IImageSourceRegistry() = default;

    virtual void                          registerSource(std::shared_ptr<IImageSource> src) = 0;
    virtual std::unique_ptr<IImageStream> open(const QString& filePath) = 0;
    virtual QStringList                   supportedExtensions() const = 0;
    virtual QStringList                   sourceNames() const = 0;
};

}  // namespace janus::core
