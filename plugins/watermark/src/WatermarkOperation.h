#pragma once

#include "WatermarkEngine.h"
#include "janus/uikit/IEditOperation.h"

class QWidget;

namespace watermark {

// B7-T4:文字水印记成一步可重调的操作(文字、字体、颜色、效果、定位)。Logo 水印要连 Logo 图一起存,
// 不进记录:那种仍记像素步骤。
class WatermarkOperation final : public janus::uikit::IEditOperation {
public:
    static constexpr const char* kId = "watermark.text";

    static QVariantMap toParams(const TextStyle& style, const Placement& placement);
    static TextStyle styleOf(const QVariantMap& params);
    static Placement placementOf(const QVariantMap& params);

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

}  // namespace watermark
