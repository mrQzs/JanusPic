#pragma once

#include "janus/core/IImageSource.h"

#include <QByteArray>
#include <QSize>

namespace janus::core {

// SVG/SVGZ 矢量图预览源(QtSvg / QSvgRenderer)。天然不执行脚本(无 JS 引擎、
// <foreignObject> 忽略),规避 SVG 内嵌脚本 XSS。安全护栏链(见设计 P37):
//   ① 原始文件上限 → ② svgz 限界解压(防解压炸弹)→ ③ 剥离外部资源引用
//   (防本地文件读取/SSRF)→ ④ 关动画 + 显式渲染选项 → ⑤ 光栅尺寸钳制(防 DoS)。
// 输出固定分辨率 ARGB32 光栅预览(非无限矢量画布)。
class SvgImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 20; }  // 高于 QtImageSource(0)
    QString     name() const override { return QStringLiteral("SvgImageSource"); }
};

// ---- 可测纯逻辑(导出供单测直接调用;渲染/流为 .cpp 内部实现细节)----

// 光栅尺寸预算大小上限(px / px^2 / 字节)。
inline constexpr int    kSvgTargetLongSide     = 1536;         // 小图上采样目标长边
inline constexpr int    kSvgMaxSide            = 4096;         // 单边硬上限
inline constexpr qint64 kSvgMaxPixels          = 16'777'216;   // 16 MP ≈ 64MB ARGB32
inline constexpr int    kSvgFallbackSide       = 512;          // 无尺寸兜底方形边
inline constexpr qint64 kSvgMaxInputBytes      = 32LL * 1024 * 1024;  // 原始文件上限
inline constexpr qint64 kSvgMaxDecompressBytes = 64LL * 1024 * 1024;  // svgz 解压态上限

// 由 QSvgRenderer::defaultSize() 决定光栅尺寸:空尺寸→兜底方形;小图等比上采样到
// kSvgTargetLongSide;再按 kSvgMaxSide / kSvgMaxPixels 等比钳制。每维至少 1。
JANUS_CORE_API QSize svgChooseRasterSize(QSize intrinsic);

// 剥离外部资源引用:用 QXmlStreamReader/Writer 重写,丢弃 href/xlink:href 中
// 非 '#'(内部片段)、非 'data:'(内联 URI)的外部引用(本地路径 / http(s) /
// file://),并丢弃 DTD(去实体膨胀面)。解析失败返回空。
JANUS_CORE_API QByteArray svgSanitize(const QByteArray& svgUtf8);

// .svgz 限界解压:gzip 魔数(1f 8b)则 zlib 流式 inflate,累计输出超 maxOut 立即
// abort 返回空;非 gzip 明文直通。无 zlib 构建下遇 gzip 直接返回空(拒绝)。
JANUS_CORE_API QByteArray svgBoundedGunzip(const QByteArray& maybeGz, qint64 maxOut);

}  // namespace janus::core
