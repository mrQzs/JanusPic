#pragma once

#include "FrameEngine.h"
#include "janus/uikit/IEditOperation.h"

#include <functional>

class FrameDialog;
class QWidget;

namespace frame {

// B7-T4:加边框记成一步可重调的操作。参数是 Spec 的全部字段 + 宽度滑杆档位 + 当时输入的短边;
// 前面的步骤改了尺寸时四边像素按短边比例换算(边框宽度本来就按短边百分比定)。
class FrameOperation final : public janus::uikit::IEditOperation {
public:
    static constexpr const char* kId = "frame.border";

    // 「调整…」打开的对话框要带当前图的 EXIF 文字;由插件注入。
    using DialogFactory = std::function<FrameDialog*(const QImage& source, QWidget* parent)>;
    void setDialogFactory(DialogFactory factory) { m_factory = std::move(factory); }

    static QVariantMap toParams(const Spec& spec, int widthStep, QSize input);
    static Spec specFor(const QVariantMap& params, QSize input);

    QString id() const override { return QString::fromLatin1(kId); }
    int version() const override { return 1; }
    QString title() const override;
    QString summarize(const QVariantMap& params) const override;
    QVariantMap upgrade(const QVariantMap& params, int fromVersion) const override;
    QImage apply(const QImage& input, const QVariantMap& params,
                 const std::atomic_bool* cancel) const override;
    void edit(const QImage& input, const QVariantMap& params, QWidget* parent,
              std::function<void(const QVariantMap&)> accepted) const override;

private:
    DialogFactory m_factory;
};

}  // namespace frame
