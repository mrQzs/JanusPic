// 审查 H2 片2 夹具:经作用域上下文注册一条命令后 return false,且不自行注销——
// 由 PluginManager 的 owner 回滚撤销(片2前此处会残留 bad.cmd = H2 缺口)。
#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/CommandRegistry.h"

#include <utility>

namespace {

class RollbackInitFalsePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.test-rollback-false");
        m.name      = QStringLiteral("Rollback Init-False Test Plugin");
        m.version   = QStringLiteral("1.0.0");
        m.abi       = QStringLiteral("janus-plugin-2.2");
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
        return false;
    }

    void shutdown() override {}
};

}  // namespace

JANUS_PLUGIN_EXPORT(RollbackInitFalsePlugin)
