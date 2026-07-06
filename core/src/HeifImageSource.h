#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

// 片H1:HEIC/HEIF 解码源(libheif + 静态编入的 libde265 HEVC 后端)。
// - iPhone 照片默认格式,主流看图器标配,本源补齐该缺口(仅解码,不承诺
//   编码——构建未带 x265)。
// - >8bit 源(10/12bit HDR HEIC、16bit 无压缩 HEIF)直通 RGBA64 高位深
//   容器(A1 16-bit 管线),8bit 源走 ARGB32/RGBA 现状路径。
// - Windows 中文路径:经 QFile 读入内存后 heif_context_read_from_memory
//   解析(libheif 的 from_file 走 ANSI fopen,非 UTF-8 安全)。
class HeifImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 20; }
    QString     name() const override { return QStringLiteral("HeifImageSource"); }
};

}  // namespace janus::core
