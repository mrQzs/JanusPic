#pragma once

#include "janus/core/janus_core_export.h"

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
