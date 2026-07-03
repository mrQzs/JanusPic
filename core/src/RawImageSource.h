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
    int         priority() const override { return 10; }
    QString     name() const override { return QStringLiteral("RawImageSource"); }

    bool fullDecodeForTest() const { return m_fullDecode; }

private:
    bool m_fullDecode = false;
};

}  // namespace janus::core
