#pragma once

#include "janus/core/DecodePolicy.h"
#include "janus/core/IImageSource.h"

namespace janus::core {

// 片H1:HEIC/HEIF 解码源(libheif;libde265 HEVC 后端为运行时 DLL 依赖)。
// F19(规划P35):AVIF——dav1d AV1 后端静态编入 heif.dll;avif 扩展名/
// brand 认领与上报随运行时能力查询(旧 3rdparty 无 dav1d 时优雅降级,
// 不产生假可用);nclx 解码契约见 .cpp decodePrimary(白名单 passthrough
// + options v10 版本闸,设计 docs/design/F19-avif-decode.md §3.2)。
// - iPhone 照片默认格式,主流看图器标配,本源补齐该缺口(仅解码,不承诺
//   编码——构建未带 x265/AV1 编码器)。
// - >8bit 源(10/12bit HDR HEIC、16bit 无压缩 HEIF)直通 RGBA64 高位深
//   容器(A1 16-bit 管线),8bit 源走 ARGB32/RGBA 现状路径。
// - Windows 中文路径:经 QFile 读入内存后 heif_context_read_from_memory
//   解析(libheif 的 from_file 走 ANSI fopen,非 UTF-8 安全)。
// R1/T4.2:像素上限纯函数——以 libheif 中间面 + 输出图的保守
// 20Bpp 峰值估算，并把常驻压缩字节一起计入 1GiB 单任务预算。
// 手工构造巨幅头的 HEIC 此前可绕过 Qt 分配限直达 libheif 大分配。
inline constexpr qint64 kMaxHeifPixels = maxPixelsForDecodeCost(20);
inline constexpr bool heifWithinPixelLimit(qint64 w, qint64 h,
                                           qint64 encodedBytes = 0) {
    return w > 0 && h > 0 && w <= 1'000'000 && h <= 1'000'000 &&
           encodedBytes >= 0 &&
           w * h <= maxPixelsForDecodeCost(20, encodedBytes);
}

// F19(规划P35):AV1/AVIF 能力查询与认领口径纯函数(设计 §3.1)——
// 认领逻辑显式接受能力参数,测试对 hasAv1 双分支恒有覆盖(单个测试
// 二进制只能命中真实能力的一支);生产薄壳传 heifHasAv1Decoder() 真值。
// avif 仅在有 AV1 解码器时认领/上报:旧 3rdparty(无 dav1d)不产生
// 「对话框可选但打不开」的假可用(WIC 源同款原则,T6 §2.6)。
JANUS_CORE_API bool heifHasAv1Decoder() noexcept;   // .cpp 封装 heif_have_decoder_for_format
JANUS_CORE_API bool heifAcceptsExtension(const QString& ext, bool hasAv1);
JANUS_CORE_API bool heifAcceptsMagic(const QByteArray& magic, bool hasAv1);
JANUS_CORE_API QStringList heifSupportedExtensions(bool hasAv1);

// F19 §3.2 规则1:decoding options 版本闸——output_image_nclx_profile_
// passthrough 是 v10 字段(libheif ≥1.21 分配);新 EXE 配旧 heif.dll 时
// alloc 返回更小结构,直接写即堆越界。纯判定三态直测(nullptr/旧版/够版)。
inline constexpr bool heifOptionsAllowPassthrough(bool optionsValid,
                                                  int optionsVersion) noexcept {
    return optionsValid && optionsVersion >= 10;
}

class JANUS_CORE_API HeifImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 20; }
    QString     name() const override { return QStringLiteral("HeifImageSource"); }
};

}  // namespace janus::core
