#pragma once

#include "CropRotateModel.h"
#include "janus/uikit/IEditOperation.h"

namespace geometry {

// B7-T4:裁剪 / 旋转 / 拉直 / 翻转记成一步可重调的操作。参数就是工作台模型的快照
// (裁剪框归一化在朝向后的图像空间,与分辨率无关),外加记录时输入图的尺寸(只用于明细文字)。
class CropRotateOperation final : public janus::uikit::IEditOperation {
public:
    static constexpr const char* kId = "geometry.cropRotate";

    static QVariantMap toParams(const CropRotateModel::Snapshot& s, QSize inputSize);
    static CropRotateModel::Snapshot fromParams(const QVariantMap& params);
    static CropRotateModel::Snapshot fullFrame();   // 不裁、不转:快捷旋转 / 翻转在它上面改一项

    QString id() const override { return QString::fromLatin1(kId); }
    int version() const override { return 1; }
    QString title() const override;
    QString titleFor(const QVariantMap& params) const override;
    QString summarize(const QVariantMap& params) const override;
    QVariantMap upgrade(const QVariantMap& params, int fromVersion) const override;
    QImage apply(const QImage& input, const QVariantMap& params,
                 const std::atomic_bool* cancel) const override;
    void edit(const QImage& input, const QVariantMap& params, QWidget* parent,
              std::function<void(const QVariantMap&)> accepted) const override;
};

}  // namespace geometry
