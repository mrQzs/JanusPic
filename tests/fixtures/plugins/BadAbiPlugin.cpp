#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"

#if defined(_WIN32)
#define TEST_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#else
#define TEST_PLUGIN_EXPORT extern "C" __attribute__((visibility("default")))
#endif

class BadAbiPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id = QStringLiteral("com.janus.test-bad-abi");
        m.name = QStringLiteral("Bad ABI Test Plugin");
        m.version = QStringLiteral("1.0.0");
        m.abi = QStringLiteral("janus-plugin-2.x");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    bool initialize(janus::core::ICoreContext*) override { return true; }
    void shutdown() override {}
};

TEST_PLUGIN_EXPORT janus::plugin::IPlugin* janus_plugin_create() {
    return new BadAbiPlugin();
}

TEST_PLUGIN_EXPORT void janus_plugin_destroy(janus::plugin::IPlugin* p) {
    delete p;
}

TEST_PLUGIN_EXPORT const char* janus_plugin_abi() {
    return "janus-plugin-2.x";
}
