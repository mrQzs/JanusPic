#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"

class CompatiblePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id = QStringLiteral("com.janus.test-compatible");
        m.name = QStringLiteral("Compatible Test Plugin");
        m.version = QStringLiteral("1.0.0");
        m.abi = QStringLiteral("janus-plugin-2.3");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    bool initialize(janus::core::ICoreContext*) override { return true; }
    void shutdown() override {}
};

JANUS_PLUGIN_EXPORT(CompatiblePlugin)
