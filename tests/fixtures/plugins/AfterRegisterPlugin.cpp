// 审查 H2 片2 复核(L5)夹具:id 排在失败插件之后(z 前缀),成功注册 after.cmd。
// 用于证明 loadAll 在中途某插件失败后仍继续加载其后的插件(异常未中断循环)。
#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/CommandRegistry.h"

#include <utility>

namespace {

class AfterRegisterPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.test-zafter");
        m.name      = QStringLiteral("After Register Test Plugin");
        m.version   = QStringLiteral("1.0.0");
        m.abi       = QStringLiteral("janus-plugin-2.2");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        if (!ctx || !ctx->commands()) return false;
        janus::plugin::Command c;
        c.id    = QStringLiteral("after.cmd");
        c.title = QStringLiteral("After Command");
        ctx->commands()->registerCommand(std::move(c));
        m_ctx = ctx;
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QStringLiteral("after.cmd"));
        m_ctx = nullptr;
    }

private:
    janus::core::ICoreContext* m_ctx = nullptr;
};

}  // namespace

JANUS_PLUGIN_EXPORT(AfterRegisterPlugin)
