// 审查 H2 片2 夹具:注册一条命令后抛异常。PluginManager 须捕获(不穿透 loadAll、
// 后续插件仍加载)、回滚本插件注册、并销毁已 new 的插件对象(原实现在此泄漏)。
#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/CommandRegistry.h"

#include <stdexcept>
#include <utility>

namespace {

class RollbackInitThrowPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.test-rollback-throw");
        m.name      = QStringLiteral("Rollback Init-Throw Test Plugin");
        m.version   = QStringLiteral("1.0.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        if (ctx && ctx->commands()) {
            janus::plugin::Command c;
            c.id    = QStringLiteral("bad.cmd");
            c.title = QStringLiteral("Bad Command");
            ctx->commands()->registerCommand(std::move(c));
        }
        throw std::runtime_error("boom from initialize");
    }

    void shutdown() override {}
};

}  // namespace

JANUS_PLUGIN_EXPORT(RollbackInitThrowPlugin)
