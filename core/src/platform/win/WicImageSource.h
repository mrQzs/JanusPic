#pragma once

#include "janus/core/IImageSource.h"

namespace janus::core {

// R1/T6:WIC 兜底源(Windows Imaging Component 系统组件,零第三方 DLL,
// 双配置可用)——替代按 T4.2 门禁禁用的 OpenCV 兜底。priority −10 接
// registry 回退;读头后、像素分配前拒绝超限图(根治 OpenCV imdecode 无
// 分配前校验);顺带获得 JXR/DDS 内建解码与系统 codec 盲区补位。
class JANUS_CORE_API WicImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return -10; }
    QString     name() const override { return QStringLiteral("WicImageSource"); }

    // 像素上限测试缝(≤0 恢复默认 128MP,与 HEIF/TIFF kMaxDeepPixels 同
    // 口径;atomic:解码在 worker,ForTest 在主线程)。
    static void setMaxPixelsForTest(qint64 px);
};

}  // namespace janus::core
