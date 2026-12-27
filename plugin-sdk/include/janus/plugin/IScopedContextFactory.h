#pragma once

// 审查 H2 最小务实修法 片2:分层桥。PluginManager 在 plugin-sdk(不依赖 core、
// 仅前置声明 ICoreContext 为 opaque),无法 #include/构造 core 的
// ScopedPluginContext。故在此定义两个纯抽象接口:宿主(app)注入一个
// IScopedContextFactory(由 core 实现),PluginManager 为每个插件经工厂造一个
// 作用域上下文句柄——句柄的 context() 喂给 plugin->initialize(),rollback() 在
// 初始化/激活失败时撤本插件已注册项。核心类型 ScopedPluginContext 全程留在
// core/src 私有,不进任何 ABI 面。
// 设计见 docs/design/plugin-inprocess-lifecycle-safety.md;桥选型见工作流综合稿。

#include "janus/plugin/janus_plugin_export.h"

#include <QString>

#include <memory>

namespace janus::core { class ICoreContext; }   // opaque,沿用 SDK 既有约定

namespace janus::plugin {

class ICommandRegistry;
class IServiceLocator;

// 每插件作用域上下文句柄。宿主内部创建、宿主内部消费——插件从不构造/继承它。
class JANUS_PLUGIN_API IScopedPluginContext {
public:
    virtual ~IScopedPluginContext() = default;

    // 喂给 plugin->initialize() 的作用域上下文(IS-A ICoreContext)。其寿命由本
    // 句柄持有,须活过插件的 initialize+activate 且贯穿 Active 全生命周期。
    virtual janus::core::ICoreContext* context() noexcept = 0;

    // 封闭**新增注册**能力(registerCommand/registerService/subscribe 此后一律
    // no-op;unregister 家族仍可用)。teardown 时在 rollback/shutdown 之前调用,
    // 防止插件 shutdown() 经存下的 ctx 注册新资源、绕过 rollback 而残留→UAF
    // (复审五轮 4-1)。幂等。
    virtual void seal() noexcept = 0;

    // 撤销经本作用域上下文成功注册的命令/服务/事件订阅(逆序)。幂等,可多次调用。
    // 返回**完整性**:true = 所有已记账项确认撤销;false = 至少一项注销抛异常、无法
    // 确认已移除(残留可能仍指向插件)。调用方据此决定 destroy(true)或泄漏隔离
    // (false,以内存泄漏换杜绝 UAF)。复审 Re-3。
    virtual bool rollback() = 0;
};

// 作用域上下文工厂。core 实现;app 在装配 PluginManager 时注入。
class JANUS_PLUGIN_API IScopedContextFactory {
public:
    virtual ~IScopedContextFactory() = default;

    // parent 为宿主真上下文;ownerId 为插件 id(作账本归属)。句柄在 core.dll
    // 分配,经虚析构在 core.dll 释放(alloc/free 同模块,无跨堆错配)。
    virtual std::unique_ptr<IScopedPluginContext>
        create(janus::core::ICoreContext* parent, const QString& ownerId) = 0;

    virtual ICommandRegistry* hostCommands(janus::core::ICoreContext* parent) const noexcept {
        (void)parent;
        return nullptr;
    }
    virtual IServiceLocator* hostServices(janus::core::ICoreContext* parent) const noexcept {
        (void)parent;
        return nullptr;
    }
};

}  // namespace janus::plugin
