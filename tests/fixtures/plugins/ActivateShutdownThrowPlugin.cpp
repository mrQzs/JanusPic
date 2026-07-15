// 审查 H2 片2 复核(高,路径 B)夹具:initialize 成功注册 act.cmd,activate() 抛
// 异常,且 shutdown() 也抛异常。验证 loadAll 的失败清理各步异常隔离——shutdown
// 抛出不得跳过 rollback/destroy,也不得穿透 loadAll 中断后续插件。
#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/CommandRegistry.h"

#include <stdexcept>
#include <utility>

namespace {

class ActivateShutdownThrowPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.test-activate-throw");
        m.name      = QStringLiteral("Activate/Shutdown Throw Test Plugin");
        m.version   = QStringLiteral("1.0.0");
        m.abi       = QStringLiteral("janus-plugin-2.2");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        if (!ctx || !ctx->commands()) return false;
        janus::plugin::Command c;
        c.id    = QStringLiteral("act.cmd");
        c.title = QStringLiteral("Act Command");
        ctx->commands()->registerCommand(std::move(c));
        return true;
    }

    void activate() override { throw std::runtime_error("boom from activate"); }
    void shutdown() override { throw std::runtime_error("boom from shutdown"); }
};

}  // namespace

JANUS_PLUGIN_EXPORT(ActivateShutdownThrowPlugin)
