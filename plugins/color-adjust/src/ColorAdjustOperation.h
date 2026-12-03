#pragma once

#include "ColorAdjustEngine.h"
#include "janus/uikit/IEditOperation.h"

#include <functional>

class QDialog;
class QWidget;

namespace color_adjust {

// B7-T4:调色记成一步可重调的操作。参数是 color_adjust::Params 的全部字段(含曲线与 HSL)。
class ColorAdjustOperation final : public janus::uikit::IEditOperation {
public:
    static constexpr const char* kId = "color.basic";

    // 「调整…」打开的对话框要用插件的预设读写;由插件注入。
    using DialogFactory = std::function<QDialog*(const QImage& source, QWidget* parent)>;
    void setDialogFactory(DialogFactory factory) { m_factory = std::move(factory); }

    static QVariantMap toParams(const Params& p);
    static Params fromParams(const QVariantMap& params);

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

}  // namespace color_adjust
