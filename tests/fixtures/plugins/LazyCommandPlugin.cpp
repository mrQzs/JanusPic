#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"

#include <QStringList>
#include <utility>

namespace {

constexpr auto kTraceKey = "lazy/trace";
constexpr auto kFailInitKey = "lazy/fail_init";

class LazyCommandPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.test-lazy");
        m.name      = QStringLiteral("Lazy Command Test Plugin");
        m.version   = QStringLiteral("1.0.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.load_mode = QStringLiteral("in-process");
        m.lazy      = true;
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        if (!ctx || !ctx->commands() || !ctx->config()) return false;
        m_ctx = ctx;
        append(QStringLiteral("init"));

        if (ctx->config()->get(QString::fromLatin1(kFailInitKey), false).toBool()) {
            janus::plugin::Command partial;
            partial.id = QStringLiteral("lazy.partial");
            partial.title = QStringLiteral("Partial Before Failure");
            ctx->commands()->registerCommand(std::move(partial));
            return false;
        }

        {
            janus::plugin::Command c1;
            c1.id       = QStringLiteral("lazy.one");
            c1.title    = QStringLiteral("Lazy One");
            c1.anchor   = QStringLiteral("main_menu/tools");
            c1.shortcut = QStringLiteral("Ctrl+Alt+1");
            c1.trigger  = [this] { append(QStringLiteral("run:one")); };
            ctx->commands()->registerCommand(std::move(c1));
        }
        {
            janus::plugin::Command c2;
            c2.id       = QStringLiteral("lazy.two");
            c2.title    = QStringLiteral("Lazy Two");
            c2.anchor   = QStringLiteral("main_menu/tools");
            c2.trigger  = [this] { append(QStringLiteral("run:two")); };
            ctx->commands()->registerCommand(std::move(c2));
        }
        return true;
    }

    void activate() override { append(QStringLiteral("activate")); }
    void deactivate() override { append(QStringLiteral("deactivate")); }

    void shutdown() override {
        append(QStringLiteral("shutdown"));
        if (m_ctx && m_ctx->commands()) {
            m_ctx->commands()->unregisterCommand(QStringLiteral("lazy.one"));
            m_ctx->commands()->unregisterCommand(QStringLiteral("lazy.two"));
        }
        m_ctx = nullptr;
    }

private:
    void append(const QString& event) {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!cfg) return;
        QStringList trace = cfg->get(QString::fromLatin1(kTraceKey)).toStringList();
        trace.append(event);
        cfg->set(QString::fromLatin1(kTraceKey), trace);
    }

    janus::core::ICoreContext* m_ctx = nullptr;
};

}  // namespace

JANUS_PLUGIN_EXPORT(LazyCommandPlugin)
