#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"

#include <QStringList>
#include <QVariant>

namespace {

constexpr auto kTraceKey = "lifecycle/trace";

// Records each lifecycle callback into the config store so the test can assert
// the order: initialize -> activate (on loadAll) and deactivate -> shutdown
// (on unloadAll). activate()/deactivate() take no arguments, so we cache the
// context captured during initialize().
class LifecyclePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id = QStringLiteral("com.janus.test-lifecycle");
        m.name = QStringLiteral("Lifecycle Test Plugin");
        m.version = QStringLiteral("1.0.0");
        m.abi = QStringLiteral("janus-plugin-2.3");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        append(QStringLiteral("init"));
        return m_ctx != nullptr;
    }

    void activate() override { append(QStringLiteral("activate")); }
    void deactivate() override { append(QStringLiteral("deactivate")); }
    void shutdown() override { append(QStringLiteral("shutdown")); }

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

JANUS_PLUGIN_EXPORT(LifecyclePlugin)
