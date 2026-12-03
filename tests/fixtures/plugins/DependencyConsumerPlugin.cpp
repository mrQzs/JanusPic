#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"

namespace {

struct DependencyTestService {
    static constexpr const char* kInterfaceId = "janus.test.dependency-service";
    int value = 42;
};

class DependencyConsumerPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id = QStringLiteral("com.janus.test-consumer");
        m.name = QStringLiteral("Dependency Consumer Test Plugin");
        m.version = QStringLiteral("1.0.0");
        m.abi = QStringLiteral("janus-plugin-2.3");
        m.load_mode = QStringLiteral("in-process");
        m.depends_on = {QStringLiteral("com.janus.test-provider")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        return ctx && ctx->services() &&
               ctx->services()->get<DependencyTestService>() != nullptr;
    }

    void shutdown() override {}
};

}  // namespace

JANUS_PLUGIN_EXPORT(DependencyConsumerPlugin)
