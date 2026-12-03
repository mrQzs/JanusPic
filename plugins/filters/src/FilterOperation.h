#pragma once

#include "janus/uikit/IEditOperation.h"

#include <functional>

class FilterDialog;
class QWidget;

namespace filters {

// 应用 cube 文本(空 = 原图)到图,带强度。解析失败 / 空 cube 返回原图。
QImage applyCubeText(const QImage& src, const QString& cubeText, double strength);

// B7-T4:内置滤镜 + 颗粒 + 暗角记成一步可重调的操作。参数只存预设的 storage key(不随语言变),
// 重算时再生成 cube。导入的 .cube 文本可达数 MB,不进记录:那种仍记像素步骤。
class FilterOperation final : public janus::uikit::IEditOperation {
public:
    static constexpr const char* kId = "filters.look";

    // 「调整…」打开的对话框要用插件的收藏读写;由插件注入。
    using DialogFactory = std::function<FilterDialog*(const QImage& source, QWidget* parent)>;
    void setDialogFactory(DialogFactory factory) { m_factory = std::move(factory); }

    static QVariantMap toParams(const QString& presetName, int strengthPercent, int grain, int vignette);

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

}  // namespace filters
