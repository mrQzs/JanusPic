#include "janus/plugin/PluginManager.h"

#include "janus/plugin/IScopedContextFactory.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QSet>
#include <QString>
#include <QVector>

#include <algorithm>
#include <functional>
#include <utility>

namespace janus::plugin {

namespace {
constexpr auto kLogCat = "janus.pluginmgr";
constexpr auto kSupportedPluginAbi = "janus-plugin-2.2";

bool isCompatibleAbi(const QString& abi) {
    return abi == QString::fromLatin1(kSupportedPluginAbi);
}

QString enabledKey(const QString& id) {
    return QStringLiteral("plugins/enabled/%1").arg(id);
}

QString findPluginLibrary(const QDir& dir, const QString& id) {
    // Convention: a plugin folder ships its <id>/<basename>.dll plus plugin.json.
    // We accept either the manifest's basename (last dotted segment) or a single
    // .dll/.so present in the folder.
    const QString baseName = id.section('.', -1);
    const QStringList exts = {QStringLiteral("dll"), QStringLiteral("so"), QStringLiteral("dylib")};

    for (const auto& ext : exts) {
        const QString candidate = dir.absoluteFilePath(baseName + "." + ext);
        if (QFileInfo::exists(candidate)) return candidate;
    }
    const QFileInfoList files = dir.entryInfoList(
        {QStringLiteral("*.dll"), QStringLiteral("*.so"), QStringLiteral("*.dylib")},
        QDir::Files);
    if (files.size() == 1) return files.first().absoluteFilePath();
    return {};
}

QVector<int> resolveDependencyOrder(QList<PluginEntry>& entries) {
    enum class Mark { New, Visiting, Done };

    QHash<QString, int> indexById;
    for (int i = 0; i < entries.size(); ++i) {
        const QString& id = entries[i].metadata.id;
        if (indexById.contains(id)) {
            entries[i].state = PluginState::Error;
            entries[i].error = QStringLiteral("duplicate plugin id '%1'").arg(id);
            continue;
        }
        indexById.insert(id, i);
    }

    QVector<Mark> marks(entries.size(), Mark::New);
    QVector<int> order;
    QVector<int> path;

    std::function<bool(int)> visit = [&](int index) -> bool {
        PluginEntry& entry = entries[index];
        if (entry.state == PluginState::Error) return false;
        if (marks[index] == Mark::Done) return entry.state != PluginState::Error;
        if (marks[index] == Mark::Visiting) {
            int start = path.indexOf(index);
            if (start < 0) start = 0;
            for (int p = start; p < path.size(); ++p) {
                entries[path[p]].state = PluginState::Error;
                entries[path[p]].error = QStringLiteral("cyclic plugin dependency");
            }
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("cyclic plugin dependency");
            return false;
        }

        marks[index] = Mark::Visiting;
        path.push_back(index);

        for (const QString& depId : entry.metadata.depends_on) {
            const auto it = indexById.constFind(depId);
            if (it == indexById.constEnd()) {
                entry.state = PluginState::Error;
                entry.error = QStringLiteral("missing dependency '%1'").arg(depId);
                break;
            }
            const int depIndex = it.value();
            if (!visit(depIndex) && entry.state != PluginState::Error) {
                entry.state = PluginState::Error;
                entry.error = QStringLiteral("dependency '%1' unavailable").arg(depId);
                break;
            }
        }

        path.pop_back();
        marks[index] = Mark::Done;
        if (entry.state == PluginState::Error) return false;

        order.push_back(index);
        return true;
    };

    for (int i = 0; i < entries.size(); ++i) {
        visit(i);
    }
    return order;
}
}  // namespace

struct PluginManager::Loaded {
    // 按 id 关联登记表:scan() 会重建 m_entries(QList 重分配),
    // 裸指针会悬空(Codex review 阻断项),改为 id 查找。
    QString                       entryId;
    std::unique_ptr<QLibrary>     library;
    IPlugin*                      plugin = nullptr;
    void                        (*destroy)(IPlugin*) = nullptr;
    // 审查 H2 片2:每插件作用域上下文句柄(注入工厂时非空)。须活过插件全生命
    // 周期——插件在 initialize/activate 拿到其 context() 指针并在 Active 期长期
    // 持有。unloadAll 先 destroy(plugin) 再于 m_loaded.clear() 析构本句柄,故插件
    // 析构期仍可安全触碰 ctx(时序:句柄晚于其插件析构)。成功加载后不 rollback
    // (正常注销由插件自身 shutdown 负责;rollback 仅失败恢复用)。
    std::unique_ptr<IScopedPluginContext> scoped;
};

PluginEntry* PluginManager::entryById(const QString& id) {
    for (PluginEntry& e : m_entries)
        if (e.metadata.id == id) return &e;
    return nullptr;
}

PluginManager::PluginManager(janus::core::ICoreContext* ctx,
                             janus::base::IConfigStore* config)
    : m_ctx(ctx), m_config(config) {}

PluginManager::~PluginManager() { unloadAll(); }

void PluginManager::setScopedContextFactory(IScopedContextFactory* factory) {
    m_scopedFactory = factory;
}

void PluginManager::scan(const QString& pluginsDir) {
    auto& log = janus::base::Logger::instance();
    m_entries.clear();

    QDir root(pluginsDir);
    if (!root.exists()) {
        log.warn(kLogCat, QStringLiteral("plugins dir not found: %1").arg(pluginsDir));
        return;
    }

    const auto subdirs = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto& sub : subdirs) {
        QDir dir(sub.absoluteFilePath());
        const QString manifestPath = dir.absoluteFilePath(QStringLiteral("plugin.json"));
        if (!QFileInfo::exists(manifestPath)) continue;

        QFile f(manifestPath);
        if (!f.open(QIODevice::ReadOnly)) {
            log.warn(kLogCat, QStringLiteral("cannot read manifest: %1").arg(manifestPath));
            continue;
        }
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            log.warn(kLogCat, QStringLiteral("invalid manifest %1: %2")
                                  .arg(manifestPath, err.errorString()));
            continue;
        }
        PluginEntry entry;
        entry.metadata     = PluginMetadata::fromJson(doc.object());
        entry.manifestPath = manifestPath;
        entry.libraryPath  = findPluginLibrary(dir, entry.metadata.id);
        entry.state        = PluginState::Unloaded;
        entry.enabled      = isPluginEnabled(entry.metadata.id);
        if (!entry.metadata.isValid()) {
            log.warn(kLogCat, QStringLiteral("manifest missing id: %1").arg(manifestPath));
            continue;
        }
        if (entry.libraryPath.isEmpty()) {
            log.warn(kLogCat, QStringLiteral("plugin library not found for %1").arg(entry.metadata.id));
        }
        m_entries.append(std::move(entry));
    }

    // 重扫后恢复活实例状态:已加载插件不因登记表重建而谎报为未加载;
    // manifest 被移除的活插件保留占位条目(重启后卸载)。
    for (const auto& rec : m_loaded) {
        if (PluginEntry* e = entryById(rec->entryId)) {
            e->state = PluginState::Active;
        } else {
            PluginEntry ghost;
            ghost.metadata.id = rec->entryId;
            ghost.state = PluginState::Active;
            ghost.error = QStringLiteral("插件目录已移除,重启后卸载");
            m_entries.append(ghost);
        }
    }

    log.info(kLogCat, QStringLiteral("scanned %1 plugin(s) under %2")
                          .arg(m_entries.size()).arg(pluginsDir));
}

int PluginManager::loadAll() {
    auto& log = janus::base::Logger::instance();
    // Idempotency guard: loadAll() is not reentrant. Without this, a second
    // call would create/initialize/activate a fresh instance of every already
    // loaded plugin and append a duplicate to m_loaded (double registration of
    // UI/services/event subscriptions). Tear down any existing instances first
    // so a repeat call reloads cleanly rather than stacking.
    if (!m_loaded.empty()) unloadAll();

    int loaded = 0;
    QSet<QString> loadedIds;
    const QVector<int> loadOrder = resolveDependencyOrder(m_entries);
    // ABI gate currently accepts the single manifest version we emit (1).
    for (const int entryIndex : loadOrder) {
        auto& entry = m_entries[entryIndex];
        if (!entry.enabled) {
            entry.state = PluginState::Unloaded;
            entry.error.clear();
            log.info(kLogCat, QStringLiteral("disabled %1").arg(entry.metadata.id));
            continue;
        }

        bool dependenciesReady = true;
        for (const QString& depId : entry.metadata.depends_on) {
            if (!loadedIds.contains(depId)) {
                entry.state = PluginState::Error;
                entry.error = QStringLiteral("dependency '%1' not loaded").arg(depId);
                log.warn(kLogCat, QStringLiteral("skip %1: %2").arg(entry.metadata.id, entry.error));
                dependenciesReady = false;
                break;
            }
        }
        if (!dependenciesReady) continue;

        if (entry.libraryPath.isEmpty()) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("library missing");
            continue;
        }
        if (entry.metadata.load_mode != QStringLiteral("in-process")) {
            // Sub-process plugins are not in scope for the MVP skeleton.
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("load_mode '%1' not supported yet")
                              .arg(entry.metadata.load_mode);
            log.warn(kLogCat, QStringLiteral("skip %1: %2").arg(entry.metadata.id, entry.error));
            continue;
        }
        if (!isCompatibleAbi(entry.metadata.abi)) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("unsupported plugin abi '%1'").arg(entry.metadata.abi);
            log.warn(kLogCat, QStringLiteral("skip %1: %2").arg(entry.metadata.id, entry.error));
            continue;
        }

        auto lib = std::make_unique<QLibrary>(entry.libraryPath);
        lib->setLoadHints(QLibrary::PreventUnloadHint | QLibrary::ResolveAllSymbolsHint);
        if (!lib->load()) {
            entry.state = PluginState::Error;
            entry.error = lib->errorString();
            log.warn(kLogCat, QStringLiteral("load failed %1: %2")
                                  .arg(entry.metadata.id, entry.error));
            continue;
        }

        auto abi = reinterpret_cast<const char*(*)()>(lib->resolve("janus_plugin_abi"));
        auto create  = reinterpret_cast<IPlugin*(*)()>(lib->resolve("janus_plugin_create"));
        auto destroy = reinterpret_cast<void(*)(IPlugin*)>(lib->resolve("janus_plugin_destroy"));
        if (!abi || !create || !destroy) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("missing janus_plugin_abi/create/destroy");
            log.warn(kLogCat, QStringLiteral("entry points missing in %1").arg(entry.metadata.id));
            lib->unload();
            continue;
        }
        const char* binaryAbiRaw = abi();
        if (!binaryAbiRaw) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("janus_plugin_abi returned null");
            log.warn(kLogCat, QStringLiteral("skip %1: %2").arg(entry.metadata.id, entry.error));
            lib->unload();
            continue;
        }
        const QString binaryAbi = QString::fromLatin1(binaryAbiRaw);
        if (binaryAbi != entry.metadata.abi || !isCompatibleAbi(binaryAbi)) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("plugin abi mismatch: manifest '%1', binary '%2'")
                              .arg(entry.metadata.abi, binaryAbi);
            log.warn(kLogCat, QStringLiteral("skip %1: %2").arg(entry.metadata.id, entry.error));
            lib->unload();
            continue;
        }
        // 审查 H2 片2:每插件作用域上下文。注入工厂时用它替代共享 m_ctx——记录
        // 本插件经 commands/services/eventBus 的成功注册项,失败可只撤本插件项
        // (id 冲突不误删他插件命令)。未注入(nullptr)则降级直用 m_ctx:下方
        // 异常边界仍生效,但失败时无 owner 回滚。
        std::unique_ptr<IScopedPluginContext> scoped =
            m_scopedFactory ? m_scopedFactory->create(m_ctx, entry.metadata.id) : nullptr;
        janus::core::ICoreContext* const pluginCtx = scoped ? scoped->context() : m_ctx;

        // create()/initialize() 包异常边界:第三方插件在此抛异常若穿透 loadAll,
        // 后续插件不再加载、且已 new 的 p 泄漏(原实现缺陷)。捕获后回滚本插件已
        // 注册项、销毁 p、置 Error 并继续下一个。
        IPlugin* p = nullptr;
        try {
            p = create();
            if (!p) {
                entry.state = PluginState::Error;
                entry.error = QStringLiteral("janus_plugin_create returned null");
                lib->unload();
                continue;
            }
            if (!p->initialize(pluginCtx)) {
                entry.state = PluginState::Error;
                entry.error = QStringLiteral("plugin initialize() failed");
                if (scoped) scoped->rollback();
                destroy(p);
                lib->unload();
                log.warn(kLogCat, QStringLiteral("init failed %1").arg(entry.metadata.id));
                continue;
            }
        } catch (const std::exception& ex) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("plugin initialize() threw: %1")
                              .arg(QString::fromUtf8(ex.what()));
            if (scoped) scoped->rollback();
            if (p) destroy(p);
            lib->unload();
            log.warn(kLogCat, QStringLiteral("init failed %1: %2")
                                  .arg(entry.metadata.id, entry.error));
            continue;
        } catch (...) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("plugin initialize() threw unknown exception");
            if (scoped) scoped->rollback();
            if (p) destroy(p);
            lib->unload();
            log.warn(kLogCat, QStringLiteral("init failed %1").arg(entry.metadata.id));
            continue;
        }

        // Drive the lifecycle past Initialized into Active before tracking the
        // plugin, so an activate() failure can be cleaned up symmetrically
        // (shutdown the just-initialized plugin) without leaving a
        // half-activated record in m_loaded. 先 p->shutdown() 让插件自清,再
        // scoped->rollback() 兜底 init/activate 期经作用域上下文的注册残留。
        try {
            p->activate();
        } catch (const std::exception& ex) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("plugin activate() threw: %1")
                              .arg(QString::fromUtf8(ex.what()));
            p->shutdown();
            if (scoped) scoped->rollback();
            destroy(p);
            lib->unload();
            log.warn(kLogCat, QStringLiteral("activate failed %1: %2")
                                  .arg(entry.metadata.id, entry.error));
            continue;
        } catch (...) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("plugin activate() threw unknown exception");
            p->shutdown();
            if (scoped) scoped->rollback();
            destroy(p);
            lib->unload();
            log.warn(kLogCat, QStringLiteral("activate failed %1").arg(entry.metadata.id));
            continue;
        }

        auto rec = std::make_unique<Loaded>();
        rec->entryId = entry.metadata.id;
        rec->library = std::move(lib);
        rec->plugin  = p;
        rec->destroy = destroy;
        rec->scoped  = std::move(scoped);   // 成功:作用域上下文随插件存活至 unloadAll
        m_loaded.push_back(std::move(rec));

        entry.state = PluginState::Active;
        loadedIds.insert(entry.metadata.id);
        log.info(kLogCat, QStringLiteral("loaded %1 (%2)")
                              .arg(entry.metadata.id, entry.metadata.version));
        ++loaded;
    }
    return loaded;
}

void PluginManager::unloadAll() {
    auto& log = janus::base::Logger::instance();
    // Reverse order so plugins that registered services are torn down first.
    // Each teardown step is isolated: a third-party plugin throwing from
    // deactivate()/shutdown()/destroy() must not abort the loop (leaving later
    // plugins loaded) nor escape ~PluginManager() (which would call
    // std::terminate). The plugin ABI does not mark these noexcept, so we
    // defend here.
    for (auto it = m_loaded.rbegin(); it != m_loaded.rend(); ++it) {
        auto& rec = *it;
        const QString id = rec->entryId;
        if (rec->plugin) {
            try {
                rec->plugin->deactivate();
            } catch (const std::exception& ex) {
                log.warn(kLogCat, QStringLiteral("plugin deactivate() threw %1: %2")
                                      .arg(id, QString::fromUtf8(ex.what())));
            } catch (...) {
                log.warn(kLogCat, QStringLiteral("plugin deactivate() threw %1").arg(id));
            }
            try {
                rec->plugin->shutdown();
            } catch (const std::exception& ex) {
                log.warn(kLogCat, QStringLiteral("plugin shutdown() threw %1: %2")
                                      .arg(id, QString::fromUtf8(ex.what())));
            } catch (...) {
                log.warn(kLogCat, QStringLiteral("plugin shutdown() threw %1").arg(id));
            }
            if (rec->destroy) {
                try {
                    rec->destroy(rec->plugin);
                } catch (const std::exception& ex) {
                    log.warn(kLogCat, QStringLiteral("plugin destroy() threw %1: %2")
                                          .arg(id, QString::fromUtf8(ex.what())));
                } catch (...) {
                    log.warn(kLogCat, QStringLiteral("plugin destroy() threw %1").arg(id));
                }
            }
        }
        rec->plugin = nullptr;
        if (PluginEntry* e = entryById(id)) e->state = PluginState::Unloaded;
        // Note: we keep QLibrary loaded (PreventUnloadHint) to avoid late
        //       static-destructor crashes on Windows.
    }
    m_loaded.clear();
}

QList<PluginEntry> PluginManager::entries() const {
    return m_entries;
}

void PluginManager::setPluginEnabled(const QString& id, bool enabled) {
    if (id.isEmpty()) return;

    if (m_config) {
        m_config->set(enabledKey(id), enabled);
        m_config->sync();
    }

    for (PluginEntry& entry : m_entries) {
        if (entry.metadata.id == id)
            entry.enabled = enabled;
    }
}

bool PluginManager::isPluginEnabled(const QString& id) const {
    if (id.isEmpty()) return false;
    if (m_config)
        return m_config->get(enabledKey(id), true).toBool();
    return true;
}

}  // namespace janus::plugin
