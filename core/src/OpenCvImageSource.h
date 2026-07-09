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

    // R1/T4.2:输入字节上限(默认 512MB,readAll 之前拦截)——像素上限
    // (OPENCV_IO_MAX_IMAGE_PIXELS,注册点设置)管不住编码文件本身过大。
    static void setMaxInputBytesForTest(qint64 bytes);
};

}  // namespace janus::core
