#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"

namespace {

struct DependencyTestService {
    static constexpr const char* kInterfaceId = "janus.test.dependency-service";
    int value = 42;
};

DependencyTestService g_service;

class DependencyProviderPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id = QStringLiteral("com.janus.test-provider");
        m.name = QStringLiteral("Dependency Provider Test Plugin");
        m.version = QStringLiteral("1.0.0");
        m.abi = QStringLiteral("janus-plugin-2.3");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        if (!ctx || !ctx->services()) return false;
        ctx->services()->registerService<DependencyTestService>(&g_service);
        m_ctx = ctx;
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->services()) {
            m_ctx->services()->unregisterService<DependencyTestService>();
        }
        m_ctx = nullptr;
    }

private:
    janus::core::ICoreContext* m_ctx = nullptr;
};

}  // namespace

JANUS_PLUGIN_EXPORT(DependencyProviderPlugin)
