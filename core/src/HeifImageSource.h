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
// R1/T4.2:像素上限纯函数——decodePrimary 在 heif_decode_image(大分配点)
// 之前以容器声明尺寸调用;与 TIFF kMaxDeepPixels 同口径(128MP≈1GiB@RGBA64)。
// 手工构造巨幅头的 HEIC 此前可绕过 Qt 分配限直达 libheif 大分配。
inline constexpr qint64 kMaxHeifPixels = 134'217'728;
inline constexpr bool heifWithinPixelLimit(qint64 w, qint64 h) {
    return w > 0 && h > 0 && w <= 1'000'000 && h <= 1'000'000 &&
           w * h <= kMaxHeifPixels;
}

class HeifImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 20; }
    QString     name() const override { return QStringLiteral("HeifImageSource"); }
};

}  // namespace janus::core
