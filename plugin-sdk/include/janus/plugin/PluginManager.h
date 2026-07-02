#pragma once

#include "janus/plugin/janus_plugin_export.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/PluginMetadata.h"

#include <QList>
#include <QString>

#include <memory>
#include <vector>

namespace janus::base { class IConfigStore; }
namespace janus::core { class ICoreContext; }

namespace janus::plugin {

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

private:
    struct Loaded;
    PluginEntry* entryById(const QString& id);
    janus::core::ICoreContext*                  m_ctx;
    janus::base::IConfigStore*                  m_config;
    QList<PluginEntry>                          m_entries;
    std::vector<std::unique_ptr<Loaded>>        m_loaded;
};

}  // namespace janus::plugin
