#pragma once

#include "janus/plugin/janus_plugin_export.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/PluginMetadata.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace janus::base { class IConfigStore; }
namespace janus::core { class ICoreContext; }

namespace janus::plugin {

class IScopedContextFactory;

struct JANUS_PLUGIN_API PluginEntry {
    PluginMetadata metadata;
    QString        manifestPath;
    QString        libraryPath;
    PluginState    state = PluginState::Unloaded;
    QString        error;
    bool           enabled = true;
};

class JANUS_PLUGIN_API IPluginManager {
public:
    virtual ~IPluginManager() = default;

    virtual void scan(const QString& pluginsDir) = 0;
    virtual int  loadAll() = 0;
    virtual void unloadAll() = 0;

    virtual QList<PluginEntry> entries() const = 0;
    virtual void setPluginEnabled(const QString& id, bool enabled) = 0;
    virtual bool isPluginEnabled(const QString& id) const = 0;
};

class JANUS_PLUGIN_API PluginManager final : public IPluginManager {
public:
    explicit PluginManager(janus::core::ICoreContext* ctx,
                           janus::base::IConfigStore* config = nullptr);
    ~PluginManager() override;

    PluginManager(const PluginManager&)            = delete;
    PluginManager& operator=(const PluginManager&) = delete;
    PluginManager(PluginManager&&)                 = delete;
    PluginManager& operator=(PluginManager&&)      = delete;

    void scan(const QString& pluginsDir) override;
    int  loadAll() override;
    void unloadAll() override;

    QList<PluginEntry> entries() const override;
    void setPluginEnabled(const QString& id, bool enabled) override;
    bool isPluginEnabled(const QString& id) const override;

    // 审查 H2 片2:注入作用域上下文工厂(由 core 实现、app 装配时提供)。注入后
    // loadAll 为每插件经工厂造作用域上下文替代共享 m_ctx,并在 create/initialize
    // 失败或抛异常时回滚该插件已注册项。未注入(nullptr)则优雅降级为直接用
    // m_ctx——异常边界仍生效,但不做 owner 回滚(见设计)。非 IPluginManager
    // 接口方法,仅具体类;setter 注入使既有构造符号 ABI 不变。
    void setScopedContextFactory(IScopedContextFactory* factory);

    // 生产宿主在 scan() 前启用一方插件允许列表。一旦调用，未列出
    // 的 in-process DLL 只登记为 Error，绝不会 QLibrary::load。受信项还
    // 必须符合 <root>/<plugin-id>/<id 末段>.<platform-ext> 的规范布局，
    // 防止额外目录仅伪造允许列表 ID。这不是权限沙箱：通过后的
    // 插件与宿主同权，因此仅应列出随应用发布、由 OS ACL 保护的安装
    // 目录内插件。默认不启用以保留 SDK/测试宿主兼容性。
    void requireTrustedPluginIds(const QStringList& ids);

private:
    struct Loaded;
    PluginEntry* entryById(const QString& id);
    janus::core::ICoreContext*                  m_ctx;
    janus::base::IConfigStore*                  m_config;
    IScopedContextFactory*                      m_scopedFactory = nullptr;
    bool                                        m_trustPolicyEnabled = false;
    QSet<QString>                               m_trustedPluginIds;
    QList<PluginEntry>                          m_entries;
    std::vector<std::unique_ptr<Loaded>>        m_loaded;
};

}  // namespace janus::plugin
