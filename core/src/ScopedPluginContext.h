#pragma once

// 审查 H2 最小务实修法:每插件作用域上下文。包装宿主 ICoreContext,拦截
// commands/services/eventBus 的注册并记录**本插件成功注册项**;initialize()
// 失败/抛异常时 rollback() 只撤本插件项——命令 id 冲突的失败注册(register
// 返回 false)不记、故回滚不误删他插件已注册的同 id 命令。document/imageSources
// /logger/config/navigator 透传(当前无插件经 imageSources 注册源)。
// 设计见 docs/design/plugin-inprocess-lifecycle-safety.md §0/§5.0。
//
// 分层:实现 core 的 ICoreContext、包装 plugin-sdk 的三注册表——core 依赖
// plugin-sdk,故置于 core(plugin-sdk 反向不可)。

#include "janus/core/ICoreContext.h"

#include <QString>

#include <memory>

namespace janus::core {

class JANUS_CORE_API ScopedPluginContext final : public ICoreContext {
public:
    ScopedPluginContext(ICoreContext* parent, QString ownerId);
    ~ScopedPluginContext() override;
    ScopedPluginContext(const ScopedPluginContext&)            = delete;
    ScopedPluginContext& operator=(const ScopedPluginContext&) = delete;

    // 封闭新增注册能力(register 家族此后 no-op;unregister 仍可用)。teardown 时
    // 于 rollback/shutdown 前调用,防 shutdown 注册新资源绕过回滚残留(复审五轮 4-1)。
    void seal() noexcept;

    // 回滚本插件已成功注册的命令/服务/事件订阅(逆序)。幂等,可多次调用。
    // 返回完整性:true=全部确认撤销;false=至少一项注销抛异常无法确认(复审 Re-3)。
    bool rollback();

    IDocumentSession*                document()     const noexcept override;
    IImageSourceRegistry*            imageSources() const noexcept override;
    janus::plugin::IServiceLocator*  services()     const noexcept override;
    janus::plugin::IEventBus*        eventBus()     const noexcept override;
    janus::plugin::ICommandRegistry* commands()     const noexcept override;
    janus::base::ILogger*            logger()       const noexcept override;
    janus::base::IConfigStore*       config()       const noexcept override;
    IDirectoryNavigator*             navigator()    const noexcept override;

private:
    class RecordingCommands;
    class RecordingServices;
    class RecordingEvents;
    class GuardedImageSources;

    ICoreContext* m_parent;
    QString       m_ownerId;
    std::unique_ptr<RecordingCommands>    m_commands;
    std::unique_ptr<RecordingServices>    m_services;
    std::unique_ptr<RecordingEvents>      m_events;
    std::unique_ptr<GuardedImageSources>  m_imageSources;
};

}  // namespace janus::core
