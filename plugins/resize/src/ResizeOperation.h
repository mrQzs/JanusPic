#pragma once

#include "ResizeEngine.h"
#include "janus/uikit/IEditOperation.h"

#include <QSize>

namespace resize_engine {

// B7-T4:调整尺寸记成一步可重调的操作。参数:目标宽高、算法、DPI,外加记录时的输入尺寸——
// 前面的步骤改了、输入尺寸变了时,目标按同样的比例换算,不把图拉变形。
class ResizeOperation final : public janus::uikit::IEditOperation {
public:
    static constexpr const char* kId = "resize.target";

    static QVariantMap toParams(QSize target, Algorithm algorithm, int dpi, QSize inputSize);
    static QSize targetFor(const QVariantMap& params, QSize inputSize);

    QString id() const override { return QString::fromLatin1(kId); }
    int version() const override { return 1; }
    QString title() const override;
    QString summarize(const QVariantMap& params) const override;
    QVariantMap upgrade(const QVariantMap& params, int fromVersion) const override;
    QImage apply(const QImage& input, const QVariantMap& params,
                 const std::atomic_bool* cancel) const override;
    void edit(const QImage& input, const QVariantMap& params, QWidget* parent,
              std::function<void(const QVariantMap&)> accepted) const override;
};

}  // namespace resize_engine
