#include "janus/core/ScopedContextFactory.h"

#include "ScopedPluginContext.h"   // core/src 私有;不外泄

#include <utility>

namespace janus::core {

namespace {

// 把 core 私有的 ScopedPluginContext 适配到 plugin-sdk 抽象句柄。持 unique_ptr,
// 经虚析构在 core.dll 释放(alloc/free 同模块)。
class ScopedContextHandle final : public janus::plugin::IScopedPluginContext {
public:
    ScopedContextHandle(ICoreContext* parent, const QString& ownerId)
        : m_ctx(std::make_unique<ScopedPluginContext>(parent, ownerId)) {}

    janus::core::ICoreContext* context() noexcept override { return m_ctx.get(); }
    void seal() noexcept override { m_ctx->seal(); }
    bool rollback() override { return m_ctx->rollback(); }

private:
    std::unique_ptr<ScopedPluginContext> m_ctx;
};

}  // namespace

std::unique_ptr<janus::plugin::IScopedPluginContext>
ScopedContextFactory::create(janus::core::ICoreContext* parent, const QString& ownerId) {
    return std::make_unique<ScopedContextHandle>(parent, ownerId);
}

janus::plugin::ICommandRegistry*
ScopedContextFactory::hostCommands(janus::core::ICoreContext* parent) const noexcept {
    return parent ? parent->commands() : nullptr;
}

janus::plugin::IServiceLocator*
ScopedContextFactory::hostServices(janus::core::ICoreContext* parent) const noexcept {
    return parent ? parent->services() : nullptr;
}

}  // namespace janus::core
