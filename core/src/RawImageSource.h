#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

class RawImageSource final : public IImageSource {
public:
    // A6:fullDecode=true 走 LibRaw 全尺寸冲洗(unpack+dcraw_process,
    // 慢但全像素);false(默认)走嵌入预览 unpack_thumb(秒开)。
    // 值在 registerBuiltinImageSources 时按 perf/rawFullDecode 读定,
    // 重启生效;完整解码失败时回退嵌入预览。
    explicit RawImageSource(bool fullDecode = false) : m_fullDecode(fullDecode) {}

    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    // 5DS CR2 修复:TIFF 容器 RAW(CR2/NEF/ARW/DNG…)自带 TIFF 魔数,
    // TiffImageSource(20)会按魔数认领,其 open 仅读尺寸必成功,首帧
    // 解码才失败(如旧式 JPEG-in-TIFF 预览,libtiff 未配 OJPEG)——此时
    // registry 已停止探测,本源永远轮不到,看图通道恒黑。专用 RAW 源
    // 必须排在泛化 TIFF 源之前;本源 canHandle 仅认 RAW 扩展名,不影响
    // .tif/.tiff;LibRaw 打不开的假 RAW 仍经 open 失败回退 TIFF/WIC/Qt。
    int         priority() const override { return 30; }
    QString     name() const override { return QStringLiteral("RawImageSource"); }

    bool fullDecodeForTest() const { return m_fullDecode; }

private:
    bool m_fullDecode = false;
};

}  // namespace janus::core
