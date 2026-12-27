#pragma once

// 审查 H2 片2:桥的 core 侧实现。app 装配 PluginManager 时注入本工厂,
// PluginManager(plugin-sdk)经抽象 IScopedContextFactory 为每插件造作用域上下文,
// 从不见 core 的具体类型 ScopedPluginContext(全程留 core/src 私有)。
// core 依赖 plugin-sdk(单向),故可实现其抽象接口。

#include "janus/core/janus_core_export.h"
#include "janus/plugin/IScopedContextFactory.h"

#include <QString>

#include <memory>

namespace janus::core {

class JANUS_CORE_API ScopedContextFactory final
    : public janus::plugin::IScopedContextFactory {
public:
    std::unique_ptr<janus::plugin::IScopedPluginContext>
        create(janus::core::ICoreContext* parent, const QString& ownerId) override;
    janus::plugin::ICommandRegistry*
        hostCommands(janus::core::ICoreContext* parent) const noexcept override;
    janus::plugin::IServiceLocator*
        hostServices(janus::core::ICoreContext* parent) const noexcept override;
};

}  // namespace janus::core
