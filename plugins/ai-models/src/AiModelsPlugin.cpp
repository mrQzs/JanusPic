#include "AiDeviceDialog.h"
#include "AiModelsDialog.h"

#include "janus/ai/ModelStore.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/PluginDialogHost.h"

#include <QCoreApplication>

namespace {

constexpr auto kCommand = "com.janus.ai-models.manage";
constexpr auto kDeviceCommand = "com.janus.ai-models.device";   // B7-T3

// B7-T1:本机 AI 模型的统一管理入口(各 AI 工具里只管自己那一个模型)。
class AiModelsPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata value;
        value.id = QStringLiteral("com.janus.ai-models");
        value.name = QStringLiteral("AI Models");
        value.version = QStringLiteral("1.0.0");
        value.author = QStringLiteral("JanusPic");
        value.license = QStringLiteral("Apache-2.0");
        value.abi = QStringLiteral("janus-plugin-2.3");
        value.category = QStringLiteral("tools");
        value.tier = 7;
        value.lazy = false;
        value.load_mode = QStringLiteral("in-process");
        value.ui_anchors = {QStringLiteral("main_menu/plugins")};
        value.third_party = {QStringLiteral("miniz")};
        value.permissions = {QStringLiteral("model-download"), QStringLiteral("model-storage")};
        return value;
    }

    bool initialize(janus::core::ICoreContext* context) override {
        m_context = context;
        if (!context || !context->commands() || !context->services()) return false;
        // 位置改过就按配置走;环境变量已设时以它为准(测试靠它隔离)。
        if (auto* cfg = context->config(); cfg && qEnvironmentVariableIsEmpty("JANUS_AI_MODEL_ROOT")) {
            const QString root = cfg->get(QStringLiteral("ai/modelRoot"), QString()).toString();
            if (!root.isEmpty()) janus::ai::setModelRoot(root);
        }
        if (auto* cfg = context->config(); cfg && qEnvironmentVariableIsEmpty("JANUS_AI_DEVICE"))
            janus::ai::setDevicePreference(janus::ai::devicePreferenceFromText(
                cfg->get(QStringLiteral("ai/device"), QStringLiteral("auto")).toString()));
        janus::plugin::Command device;
        device.id = QString::fromLatin1(kDeviceCommand);
        device.title = qtTrId("AI 推理设备…");
        device.anchor = QStringLiteral("main_menu/plugins");
        device.trigger = [this] { openDeviceDialog(); };
        if (!context->commands()->registerCommand(std::move(device))) return false;
        janus::plugin::Command command;
        command.id = QString::fromLatin1(kCommand);
        command.title = qtTrId("AI 模型…");
        command.anchor = QStringLiteral("main_menu/plugins");
        command.trigger = [this] { openDialog(); };
        return context->commands()->registerCommand(std::move(command));
    }

    void deactivate() override {
        m_dialogHost.destroy();
        m_deviceDialogHost.destroy();
    }

    void shutdown() override {
        if (m_context && m_context->commands()) {
            m_context->commands()->unregisterCommand(QString::fromLatin1(kCommand));
            m_context->commands()->unregisterCommand(QString::fromLatin1(kDeviceCommand));
        }
        m_dialogHost.destroy();   // 同步销毁:析构里会取消并等完下载
        m_deviceDialogHost.destroy();
        m_context = nullptr;
    }

private:
    void openDialog() {
        if (!m_context) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, false, false, Qt::WindowModal};
        m_dialogHost.open(m_context, opts, [this](QWidget* parent) {
            return new ai_models::AiModelsDialog(
                [this](const QString& root) {
                    auto* cfg = m_context ? m_context->config() : nullptr;
                    if (!cfg) return;
                    if (root.isEmpty()) cfg->remove(QStringLiteral("ai/modelRoot"));
                    else cfg->set(QStringLiteral("ai/modelRoot"), root);
                },
                themeColor(), parent);
        });
    }

    ai_models::ThemeColor themeColor() const {
        auto* theme = m_context ? m_context->services()->get<janus::plugin::IThemeService>() : nullptr;
        if (!theme) return {};
        return [theme](janus::plugin::ThemeToken token) { return theme->color(token); };
    }

    void openDeviceDialog() {
        if (!m_context) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, false, false, Qt::WindowModal};
        m_deviceDialogHost.open(m_context, opts, [this](QWidget* parent) {
            return new ai_models::AiDeviceDialog(
                [this](const janus::ai::DevicePreference& preference) {
                    if (auto* cfg = m_context ? m_context->config() : nullptr)
                        cfg->set(QStringLiteral("ai/device"), janus::ai::devicePreferenceText(preference));
                },
                themeColor(), parent);
        });
    }

    janus::core::ICoreContext* m_context = nullptr;
    janus::uikit::PluginDialogHost<ai_models::AiModelsDialog> m_dialogHost;
    janus::uikit::PluginDialogHost<ai_models::AiDeviceDialog> m_deviceDialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(AiModelsPlugin)
