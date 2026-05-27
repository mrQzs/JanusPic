#include "janus/plugin/PluginManager.h"

#include "janus/base/Logger.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QString>

#include <algorithm>
#include <utility>

namespace janus::plugin {

namespace {
constexpr auto kLogCat = "janus.pluginmgr";
constexpr auto kSupportedPluginAbi = "janus-plugin-1.x";

bool isCompatibleAbi(const QString& abi) {
    return abi == QString::fromLatin1(kSupportedPluginAbi);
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
}  // namespace

struct PluginManager::Loaded {
    PluginEntry*                  entry = nullptr;
    std::unique_ptr<QLibrary>     library;
    IPlugin*                      plugin = nullptr;
    void                        (*destroy)(IPlugin*) = nullptr;
};

PluginManager::PluginManager(janus::core::ICoreContext* ctx) : m_ctx(ctx) {}

PluginManager::~PluginManager() { unloadAll(); }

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
        if (!entry.metadata.isValid()) {
            log.warn(kLogCat, QStringLiteral("manifest missing id: %1").arg(manifestPath));
            continue;
        }
        if (entry.libraryPath.isEmpty()) {
            log.warn(kLogCat, QStringLiteral("plugin library not found for %1").arg(entry.metadata.id));
        }
        m_entries.append(std::move(entry));
    }

    log.info(kLogCat, QStringLiteral("scanned %1 plugin(s) under %2")
                          .arg(m_entries.size()).arg(pluginsDir));
}

int PluginManager::loadAll() {
    auto& log = janus::base::Logger::instance();
    int loaded = 0;
    // ABI gate currently accepts the single manifest version we emit (1).
    for (auto& entry : m_entries) {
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
        IPlugin* p = create();
        if (!p) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("janus_plugin_create returned null");
            lib->unload();
            continue;
        }
        if (!p->initialize(m_ctx)) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("plugin initialize() failed");
            destroy(p);
            lib->unload();
            log.warn(kLogCat, QStringLiteral("init failed %1").arg(entry.metadata.id));
            continue;
        }

        auto rec = std::make_unique<Loaded>();
        rec->entry   = &entry;
        rec->library = std::move(lib);
        rec->plugin  = p;
        rec->destroy = destroy;
        m_loaded.push_back(std::move(rec));

        entry.state = PluginState::Initialized;
        log.info(kLogCat, QStringLiteral("loaded %1 (%2)")
                              .arg(entry.metadata.id, entry.metadata.version));
        ++loaded;
    }
    return loaded;
}

void PluginManager::unloadAll() {
    // Reverse order so plugins that registered services are torn down first.
    for (auto it = m_loaded.rbegin(); it != m_loaded.rend(); ++it) {
        auto& rec = *it;
        if (rec->plugin) rec->plugin->shutdown();
        if (rec->destroy && rec->plugin) rec->destroy(rec->plugin);
        rec->plugin = nullptr;
        if (rec->entry) rec->entry->state = PluginState::Unloaded;
        // Note: we keep QLibrary loaded (PreventUnloadHint) to avoid late
        //       static-destructor crashes on Windows.
    }
    m_loaded.clear();
}

QList<PluginEntry> PluginManager::entries() const {
    return m_entries;
}

}  // namespace janus::plugin
