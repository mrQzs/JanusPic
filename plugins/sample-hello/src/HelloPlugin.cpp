#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"

#include <QMessageBox>
#include <QString>

namespace {

class HelloPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.sample-hello");
        m.name      = QStringLiteral("Sample Hello");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-1.x");
        m.category  = QStringLiteral("sample");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands()) return false;

        janus::plugin::Command cmd;
        cmd.id       = QStringLiteral("com.janus.sample-hello.greet");
        cmd.title    = QStringLiteral("Hello, JanusPic");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Shift+H");
        cmd.trigger  = [ctx]() {
            QString body = QStringLiteral("插件框架就绪。");
            if (auto* doc = ctx->document(); doc && doc->isOpen()) {
                body = QStringLiteral("当前已打开:\n%1").arg(doc->currentPath());
            }
            QMessageBox::information(nullptr,
                                     QStringLiteral("Sample Hello"),
                                     body);
        };
        m_ctx->commands()->registerCommand(cmd);

        if (auto* bus = m_ctx->eventBus()) {
            bus->publish(QStringLiteral("sample.hello.ready"));
        }
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands()) {
            m_ctx->commands()->unregisterCommand(QStringLiteral("com.janus.sample-hello.greet"));
        }
        m_ctx = nullptr;
    }

private:
    janus::core::ICoreContext* m_ctx = nullptr;
};

}  // namespace

JANUS_PLUGIN_EXPORT(HelloPlugin)
