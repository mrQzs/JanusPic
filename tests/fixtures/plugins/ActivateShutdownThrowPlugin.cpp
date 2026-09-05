// 审查 H2 片2 复核(高,路径 B)夹具:initialize 成功注册 act.cmd,activate() 抛
// 异常,且 shutdown() 也抛异常。验证 loadAll 的失败清理各步异常隔离——shutdown
// 抛出不得跳过 rollback/destroy,也不得穿透 loadAll 中断后续插件。
#include "janus/base/ConfigStore.h"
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
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.load_mode = QStringLiteral("in-process");
        return m;
    }

    // 复审 Re-4:析构写 config 标记,让测试可观察 destroy 必达(否则删掉 loadAll
    // 失败分支的 safeDestroy 测试仍会绿)。析构在 safeDestroy 内 delete p 时发生,
    // 此时作用域上下文仍存活,config() 透传至宿主 ConfigStore。
    ~ActivateShutdownThrowPlugin() override {
        if (m_ctx && m_ctx->config())
            m_ctx->config()->set(QStringLiteral("test/act-destroyed"), true);
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        if (!ctx || !ctx->commands()) return false;
        m_ctx = ctx;
        janus::plugin::Command c;
        c.id    = QStringLiteral("act.cmd");
        c.title = QStringLiteral("Act Command");
        // 复审 Re-3/4-5:trigger 捕获插件 this、用插件存的 ctx(=作用域上下文)、代码
        // 在本模块内。回滚不完整泄漏隔离时,若三者任一被释放,调用此残留回调即 UAF/
        // 崩溃;能正常写下标记即证三者(插件/作用域上下文/模块)均被保活。
        c.trigger = [this] {
            if (m_ctx && m_ctx->config())
                m_ctx->config()->set(QStringLiteral("test/act-triggered"), true);
        };
        ctx->commands()->registerCommand(std::move(c));
        return true;
    }

    void activate() override { throw std::runtime_error("boom from activate"); }

    void shutdown() override {
        // 复审五轮 4-1:shutdown 尝试经存下的 ctx 注册新命令——teardown 前已 seal,
        // 应被拒(no-op),late.cmd 不得残留于真实注册表(否则 destroy 后悬空 UAF)。
        // 随后仍抛异常,验证清理隔离不受影响。
        if (m_ctx && m_ctx->commands()) {
            janus::plugin::Command c;
            c.id    = QStringLiteral("late.cmd");
            c.title = QStringLiteral("Late Command");
            m_ctx->commands()->registerCommand(std::move(c));
        }
        throw std::runtime_error("boom from shutdown");
    }

private:
    janus::core::ICoreContext* m_ctx = nullptr;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ActivateShutdownThrowPlugin)
