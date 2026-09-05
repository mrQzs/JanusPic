// 审查 H2 片2 对照插件:成功注册一条命令并 return true(保持 Active)。与失败
// 插件同根加载,用于证明 PluginManager 给每个插件独立作用域上下文——回滚失败
// 插件不误伤本插件的 peer.cmd(共享单一 scoped ctx 的错误实现会被此断言抓到)。
#include "janus/core/ICoreContext.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/CommandRegistry.h"

#include <utility>

namespace {

class PeerRegisterPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.test-peer");
        m.name      = QStringLiteral("Peer Register Test Plugin");
        m.version   = QStringLiteral("1.0.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        if (!ctx || !ctx->commands()) return false;
        janus::plugin::Command c;
        c.id    = QStringLiteral("peer.cmd");
        c.title = QStringLiteral("Peer Command");
        ctx->commands()->registerCommand(std::move(c));
        m_ctx = ctx;
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QStringLiteral("peer.cmd"));
        m_ctx = nullptr;
    }

private:
    janus::core::ICoreContext* m_ctx = nullptr;
};

}  // namespace

JANUS_PLUGIN_EXPORT(PeerRegisterPlugin)
