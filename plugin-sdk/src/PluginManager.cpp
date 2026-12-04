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
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QVector>
#include <QVersionNumber>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <utility>
#include "PluginManagerOhos.h"
namespace janus::plugin {

namespace {
constexpr auto kLogCat = "janus.pluginmgr";
constexpr auto kSupportedPluginAbi = "janus-plugin-2.3";

bool isCompatibleAbi(const QString& abi) {
    return abi == QString::fromLatin1(kSupportedPluginAbi);
}

constexpr qint64 kMaxManifestBytes = 1LL * 1024 * 1024;

bool validPluginId(const QString& id) {
    static const QRegularExpression pattern(
        QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,127}$"));
    return pattern.match(id).hasMatch();
}

bool canonicalPathIsWithin(const QString& rootCanonical,
                           const QString& childCanonical) {
    if (rootCanonical.isEmpty() || childCanonical.isEmpty()) return false;
    const QString relative = QDir(rootCanonical).relativeFilePath(childCanonical);
    return relative != QStringLiteral("..") &&
           !relative.startsWith(QStringLiteral("../")) &&
           !QDir::isAbsolutePath(relative);
}

// 复审 Re-2:异常隔离路径(清理/失败分支)的诊断绕过 Qt message handler。Qt 流式
// 日志在 QDebug 析构(noexcept)里回调 handler,若第三方装了会抛的 handler 即
// std::terminate,外层 try 抓不到。直写 stderr(C 函数不抛、不经 handler);整个
// 构造+写入包 try 吞普通异常(如 toUtf8 的 bad_alloc)。正常流日志仍走 Logger
// (保留文件 sink);仅安全敏感的异常隔离路径用此。
void emergencyWarn(const QString& msg) noexcept {
    try {
        const QByteArray u = msg.toUtf8();
        std::fputs(kLogCat, stderr);
        std::fputs(": ", stderr);
        std::fputs(u.constData(), stderr);
        std::fputc('\n', stderr);
    } catch (...) {
    }
}

// 复审四轮(中 4-3):片段重载——消息串**在 try 内**构造。noexcept 清理助手内若在
// 调用前 .arg()/fromUtf8() 构造串,其 bad_alloc 会直接 terminate;故只收原始片段。
void emergencyWarn(const char* what, const QString& id, const char* detail = nullptr) noexcept {
    try {
        QString line = QString::fromUtf8(what) + QLatin1Char(' ') + id;
        if (detail) line += QStringLiteral(": ") + QString::fromUtf8(detail);
        emergencyWarn(line);
    } catch (...) {
    }
}

QString enabledKey(const QString& id) {
    return QStringLiteral("plugins/enabled/%1").arg(id);
}

QString findPluginLibrary(const QDir& dir, const QString& id) {
    const QString baseName = id.section('.', -1);
#ifdef Q_OS_WIN
    const QStringList exts = {QStringLiteral("dll"), QStringLiteral("so"), QStringLiteral("dylib")};
#elif defined(Q_OS_MACOS)
    const QStringList exts = {QStringLiteral("dylib"), QStringLiteral("so"), QStringLiteral("dll")};
#else
    const QStringList exts = {QStringLiteral("so"), QStringLiteral("dylib"), QStringLiteral("dll")};
#endif
    for (const auto& ext : exts) {
        const QString candidate = dir.absoluteFilePath(baseName + QLatin1Char('.') + ext);
        if (QFileInfo::exists(candidate)) return candidate;
    }
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.dll"), QStringLiteral("*.so"), QStringLiteral("*.dylib")}, QDir::Files);
    if (files.size() == 1) return files.first().absoluteFilePath();
    return {};
}

QVersionNumber packageVersion(const QString& value) {
    static const QRegularExpression pattern(QStringLiteral(
        "^(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})$"));
    const auto match = pattern.match(value);
    if (!match.hasMatch()) return {};
    const int major = match.captured(1).toInt();
    const int minor = match.captured(2).toInt();
    const int patch = match.captured(3).toInt();
    if (major > 65535 || minor > 65535 || patch > 65535) return {};
    return QVersionNumber(major, minor, patch);
}

bool validVerifiedEntry(PluginEntry& entry, QString* error) {
    auto reject = [&](const QString& why) { if (error) *error = why; return false; };
    const auto& metadata = entry.metadata;
    if (!validPluginId(metadata.id) || metadata.manifest_version != 1
        || !isCompatibleAbi(metadata.abi) || metadata.load_mode != QStringLiteral("in-process")
        || packageVersion(metadata.version).isNull())
        return reject(QStringLiteral("verified plugin metadata is incompatible"));
    if (!QFileInfo(entry.manifestPath).isAbsolute() || !QFileInfo(entry.libraryPath).isAbsolute())
        return reject(QStringLiteral("verified plugin paths must be absolute"));
    const QFileInfo manifest(entry.manifestPath), library(entry.libraryPath);
    const QString manifestCanonical = manifest.canonicalFilePath();
    const QString libraryCanonical = library.canonicalFilePath();
#ifdef Q_OS_WIN
    const QString suffix = QStringLiteral(".dll");
#elif defined(Q_OS_MACOS)
    const QString suffix = QStringLiteral(".dylib");
#else
    const QString suffix = QStringLiteral(".so");
#endif
    if (!manifest.isFile() || !library.isFile() || manifestCanonical.isEmpty() || libraryCanonical.isEmpty()
        || QFileInfo(manifestCanonical).fileName() != QStringLiteral("plugin.json")
        || QFileInfo(libraryCanonical).fileName() != metadata.id.section(QLatin1Char('.'), -1) + suffix
        || QFileInfo(manifestCanonical).absolutePath() != QFileInfo(libraryCanonical).absolutePath())
        return reject(QStringLiteral("verified plugin paths do not match its package layout"));
    // The store authenticates every package byte. Check the loader-facing
    // metadata independently so a malformed provider cannot change the ID,
    // version or dependency graph while revalidating different manifest bytes.
    QFile file(manifestCanonical);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > kMaxManifestBytes)
        return reject(QStringLiteral("verified plugin manifest is unavailable"));
    const auto bytes = file.read(kMaxManifestBytes + 1);
    if (bytes.size() > kMaxManifestBytes)
        return reject(QStringLiteral("verified plugin manifest is oversized"));
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return reject(QStringLiteral("verified plugin manifest is invalid"));
    const auto actual = PluginMetadata::fromJson(document.object());
    if (actual.id != metadata.id || actual.version != metadata.version
        || actual.manifest_version != metadata.manifest_version || actual.abi != metadata.abi
        || actual.load_mode != metadata.load_mode || actual.depends_on != metadata.depends_on)
        return reject(QStringLiteral("verified plugin metadata does not match its manifest"));
    entry.manifestPath = manifestCanonical;
    entry.libraryPath = libraryCanonical;
    return true;
}

bool revalidateCandidate(const std::function<bool(QString*)>& callback, QString* error) {
    if (!callback) { if (error) *error = QStringLiteral("verified plugin has no validation callback"); return false; }
    try {
        if (callback(error)) return true;
        if (error && error->isEmpty()) *error = QStringLiteral("verified plugin package validation failed");
    } catch (...) {
        if (error) *error = QStringLiteral("verified plugin package validation threw");
    }
    return false;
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
    PluginEntry                   runningEntry;
    std::function<bool(QString*)>  revalidate;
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

void PluginManager::requireTrustedPluginIds(const QStringList& ids) {
    m_trustPolicyEnabled = true;
    m_trustedPluginIds.clear();
    for (const QString& id : ids)
        if (validPluginId(id)) m_trustedPluginIds.insert(id);
}

void PluginManager::setVerifiedPluginProvider(std::function<QList<VerifiedPluginCandidate>()> provider) {
    m_verifiedProvider = std::move(provider);
}

void PluginManager::scan(const QString& pluginsDir) {
    auto& log = janus::base::Logger::instance();
    m_entries.clear();
    m_verifiedRevalidators.clear();

    auto scanBundled = [&] {
        QDir root(pluginsDir);
        if (!root.exists()) {
            log.warn(kLogCat, QStringLiteral("plugins dir not found: %1").arg(pluginsDir));
            return;
        }
        const QString rootCanonical = QFileInfo(root.absolutePath()).canonicalFilePath();
        if (rootCanonical.isEmpty()) {
            log.warn(kLogCat, QStringLiteral("cannot canonicalize plugins dir: %1")
                                  .arg(pluginsDir));
            return;
        }

        const auto subdirs = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const auto& sub : subdirs) {
            const QString subCanonical = sub.canonicalFilePath();
            if (!canonicalPathIsWithin(rootCanonical, subCanonical)) {
                log.warn(kLogCat, QStringLiteral("plugin directory escapes trusted root: %1")
                                      .arg(sub.absoluteFilePath()));
                continue;
            }
            QDir dir(subCanonical);
            const QString manifestPath = dir.absoluteFilePath(QStringLiteral("plugin.json"));
            if (!QFileInfo::exists(manifestPath)) continue;
            const QString manifestCanonical = QFileInfo(manifestPath).canonicalFilePath();
            if (!canonicalPathIsWithin(subCanonical, manifestCanonical)) {
                log.warn(kLogCat, QStringLiteral("plugin manifest escapes trusted directory: %1")
                                      .arg(manifestPath));
                continue;
            }

            QFile f(manifestCanonical);
            if (!f.open(QIODevice::ReadOnly)) {
                log.warn(kLogCat, QStringLiteral("cannot read manifest: %1").arg(manifestPath));
                continue;
            }
            if (f.size() < 0 || f.size() > kMaxManifestBytes) {
                log.warn(kLogCat, QStringLiteral("manifest exceeds 1 MiB limit: %1")
                                      .arg(manifestPath));
                continue;
            }
            QJsonParseError err{};
            const QByteArray manifestBytes = f.read(kMaxManifestBytes + 1);
            if (manifestBytes.size() > kMaxManifestBytes) {
                log.warn(kLogCat, QStringLiteral("manifest grew beyond 1 MiB: %1")
                                      .arg(manifestPath));
                continue;
            }
            const auto doc = QJsonDocument::fromJson(manifestBytes, &err);
            if (err.error != QJsonParseError::NoError || !doc.isObject()) {
                log.warn(kLogCat, QStringLiteral("invalid manifest %1: %2")
                                      .arg(manifestPath, err.errorString()));
                continue;
            }
            PluginEntry entry;
            entry.metadata     = PluginMetadata::fromJson(doc.object());
            entry.manifestPath = manifestCanonical;
            entry.libraryPath  = findPluginLibrary(dir, entry.metadata.id);
            entry.state        = PluginState::Unloaded;
            if (!entry.metadata.isValid()) {
                log.warn(kLogCat, QStringLiteral("manifest missing id: %1").arg(manifestPath));
                continue;
            }
            if (!validPluginId(entry.metadata.id)) {
                entry.state = PluginState::Error;
                entry.error = QStringLiteral("invalid plugin id");
            } else if (m_trustPolicyEnabled &&
                       !m_trustedPluginIds.contains(entry.metadata.id)) {
                entry.state = PluginState::Error;
                entry.error = QStringLiteral("plugin is not trusted by this host");
            } else if (m_trustPolicyEnabled &&
                       QFileInfo(subCanonical).fileName() != entry.metadata.id) {
                entry.state = PluginState::Error;
                entry.error = QStringLiteral("trusted plugin directory must match plugin id");
            }
            entry.enabled = isPluginEnabled(entry.metadata.id);

            if (!entry.libraryPath.isEmpty()) {
                const QString libraryCanonical =
                    QFileInfo(entry.libraryPath).canonicalFilePath();
                if (!canonicalPathIsWithin(subCanonical, libraryCanonical)) {
                    entry.state = PluginState::Error;
                    entry.error = QStringLiteral("plugin library escapes trusted directory");
                    entry.libraryPath.clear();
                } else if (m_trustPolicyEnabled &&
                           QFileInfo(libraryCanonical).completeBaseName() !=
                               entry.metadata.id.section(QLatin1Char('.'), -1)) {
                    entry.state = PluginState::Error;
                    entry.error = QStringLiteral("trusted plugin library name does not match plugin id");
                    entry.libraryPath.clear();
                } else {
                    entry.libraryPath = libraryCanonical;
                }
            }
            if (entry.libraryPath.isEmpty()) {
                log.warn(kLogCat, QStringLiteral("plugin library not found for %1").arg(entry.metadata.id));
            }
            m_entries.append(std::move(entry));
        }
    };
    scanBundled();
    detail::scanOhosRawfilePlugins(pluginsDir, m_entries, m_trustPolicyEnabled, m_trustedPluginIds, [this](const QString& id) { return isPluginEnabled(id); });
    if (m_verifiedProvider) {
        QList<VerifiedPluginCandidate> candidates;
        try { candidates = m_verifiedProvider(); }
        catch (...) { log.warn(kLogCat, QStringLiteral("verified plugin provider failed")); }
        QHash<QString, int> counts;
        for (const auto& candidate : candidates) ++counts[candidate.entry.metadata.id];
        for (auto& candidate : candidates) {
            auto& entry = candidate.entry;
            const QString id = entry.metadata.id;
            QString error;
            if (counts.value(id) != 1) {
                log.warn(kLogCat, QStringLiteral("ambiguous verified plugin selection: %1").arg(id));
                continue;
            }
            if (!validVerifiedEntry(entry, &error) || !revalidateCandidate(candidate.revalidate, &error)) {
                log.warn(kLogCat, QStringLiteral("verified plugin rejected %1: %2").arg(id, error));
                continue;
            }
            int existingIndex = -1;
            for (int i = 0; i < m_entries.size(); ++i)
                if (m_entries[i].metadata.id == id) { existingIndex = i; break; }
            if (existingIndex >= 0 && m_entries[existingIndex].state != PluginState::Error) {
                const auto currentVersion = packageVersion(m_entries[existingIndex].metadata.version);
                if (currentVersion.isNull()
                    || QVersionNumber::compare(packageVersion(entry.metadata.version), currentVersion) <= 0)
                    continue;
            }
            entry.state = PluginState::Unloaded;
            entry.error.clear();
            entry.enabled = isPluginEnabled(id);
            if (existingIndex < 0) m_entries.append(entry);
            else {
                m_entries[existingIndex] = entry;
                // The explicit signed selection owns this ID; do not let a
                // second directory make the dependency resolver pick by order.
                for (int i = int(m_entries.size()) - 1; i > existingIndex; --i)
                    if (m_entries[i].metadata.id == id) m_entries.removeAt(i);
            }
            m_verifiedRevalidators.insert(id, candidate.revalidate);
        }
    }

    // 重扫后恢复活实例状态:已加载插件不因登记表重建而谎报为未加载;
    // manifest 被移除的活插件保留占位条目(重启后卸载)。
    for (const auto& rec : m_loaded) {
        if (PluginEntry* e = entryById(rec->entryId)) {
            // Another instance may have selected an update in the shared
            // store. The current process still runs this immutable old DLL.
            *e = rec->runningEntry;
            e->enabled = isPluginEnabled(rec->entryId);
            e->state = PluginState::Active;
        } else {
            PluginEntry ghost = rec->runningEntry;
            ghost.state = PluginState::Active;
            ghost.enabled = isPluginEnabled(rec->entryId);
            ghost.error = qtTrId("插件目录已移除,重启后卸载");
            m_entries.append(ghost);
        }
        if (rec->revalidate) m_verifiedRevalidators.insert(rec->entryId, rec->revalidate);
        else m_verifiedRevalidators.remove(rec->entryId);
    }

#ifndef JANUS_HOST_PLATFORM
#define JANUS_HOST_PLATFORM "unknown"
#endif
    log.info(kLogCat, QStringLiteral("scanned %1 plugin(s) under %2 (host=%3)")
                          .arg(m_entries.size()).arg(pluginsDir, QStringLiteral(JANUS_HOST_PLATFORM)));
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

    // 审查 H2/复核(高):失败清理必须异常隔离——插件 shutdown()/destroy() 是第三方
    // 代码、作用域 rollback() 亦可能抛;任一穿透会跳过其余清理并中断后续插件加载
    // (异常逃出 loadAll)。各步独立 try/catch 吞并(与 unloadAll 同构);destroy 用
    // std::exchange 移交所有权,禁止对同一指针二次销毁。
    // 诊断走 emergencyWarn(复审 Re-2:绕过可能抛的 Qt message handler,直写 stderr);
    // destroy 用 std::exchange 移交所有权,禁止对同一指针二次销毁。
    auto safeShutdown = [](IPlugin* p, const QString& id) noexcept {
        if (!p) return;
        try { p->shutdown(); }
        catch (const std::exception& ex) { emergencyWarn("cleanup shutdown() threw", id, ex.what()); }
        catch (...) { emergencyWarn("cleanup shutdown() threw", id); }
    };
    // 复审 Re-3 / 四轮 4-2:回滚返回完整性。null=**无作用域账本**——但插件此时可能已
    // 经共享 m_ctx 直接注册(降级路径),无从确认已清理,故视为**不完整**(false)走
    // 泄漏隔离,不得 destroy(否则残留注册指向已销毁插件→UAF)。生产 main.cpp 恒注入
    // 工厂,此降级仅防误配。回滚自身抛出(逐项已隔离,理论上不至)亦 false。
    auto safeRollback = [](IScopedPluginContext* s) noexcept -> bool {
        if (!s) return false;
        try { return s->rollback(); } catch (...) { return false; }
    };
    auto safeDestroy = [](void (*destroy)(IPlugin*), IPlugin*& p, const QString& id) noexcept {
        IPlugin* q = std::exchange(p, nullptr);   // 移交所有权:后续分支不再重试
        if (!q || !destroy) return;
        try { destroy(q); }
        catch (const std::exception& ex) { emergencyWarn("cleanup destroy() threw", id, ex.what()); }
        catch (...) { emergencyWarn("cleanup destroy() threw", id); }
    };
    // 复审 Re-3 / 四轮 4-1:失败插件收尾。**先判回滚完整性,再决定是否触碰插件**——
    // 回滚完整(无残留引用)才 shutdown(runShutdown 时)+ destroy + unload;不完整则
    // 泄漏插件 + 作用域上下文 + 模块(残留注册可能引用 this / 插件存的 ctx / 代码段),
    // 且**绝不 shutdown**(shutdown 会破坏插件内部状态,残留回调触碰即 UAF)。一方
    // 可信真实注册表下恒完整,泄漏分支不可达。
    auto cleanupFailed = [&safeRollback, &safeShutdown, &safeDestroy](
        std::unique_ptr<IScopedPluginContext>& scoped, void (*destroy)(IPlugin*),
        IPlugin*& p, std::unique_ptr<QLibrary>& lib, const QString& id,
        bool runShutdown) noexcept {
        // 复审五轮(高 4-1):先封闭新增注册,再回滚——防 shutdown() 经插件存下的
        // ctx 注册新资源绕过回滚而残留→UAF。seal 不影响 rollback(其直接经真实
        // 注册表注销),也不影响 shutdown 注销自身(unregister 家族不封闭)。
        if (scoped) scoped->seal();
        if (safeRollback(scoped.get())) {
            if (runShutdown) safeShutdown(p, id);   // 仅回滚完整、无残留引用时
            safeDestroy(destroy, p, id);
            // lib->unload() 在 PreventUnloadHint 下**不解映射**(仅减引用计数),故本
            // 清理在 catch 内运行时,被捕获的插件自定义异常对象的析构代码(位于模块内)
            // 在 catch 退出、异常对象销毁时仍有效(复审片3-2 #2)。
            if (lib) lib->unload();
        } else {
            emergencyWarn("incomplete rollback: leaking plugin+scoped+module to avoid UAF", id);
            p = nullptr;             // 放弃插件所有权:不 destroy、不 shutdown
            (void)scoped.release();  // 泄漏作用域上下文:插件持有的 ctx 指针须保持有效
            (void)lib.release();     // 泄漏模块句柄:代码段不被卸载
        }
    };
    // 复审片3-2(高):失败分支的错误串构造不得抛出而跳过清理。原 `entry.error =
    // QStringLiteral(...).arg(ex.what())` 在 catch 内、cleanupFailed 之前——若为
    // bad_alloc(如回调复制 OOM),.arg 再次分配抛出会逃过兄弟 catch(...)、跳过 rollback
    // 并外逃 loadAll。故:catch 内**先** cleanupFailed(关键安全动作),**再**经此
    // noexcept 助手设错误串(内层 try + 静态回退不分配)+ 片段式 emergencyWarn(串在
    // 其内 try 构造)。detail 传 const char*(ex.what()),不在调用前构造 QString。
    auto setErrorSafe = [](PluginEntry& e, const char* what, const char* detail) noexcept {
        try {
            QString msg = QString::fromUtf8(what);
            if (detail) msg += QStringLiteral(": ") + QString::fromUtf8(detail);
            e.error = msg;
        } catch (...) {
            e.error = QStringLiteral("plugin lifecycle error");   // 静态,O(1) 不分配
        }
        emergencyWarn(what, e.metadata.id, detail);
    };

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

        const auto packageRevalidator = m_verifiedRevalidators.value(entry.metadata.id);
        if (packageRevalidator) {
            PluginEntry checked = entry;
            QString error;
            if (!validVerifiedEntry(checked, &error)
                || checked.manifestPath != entry.manifestPath || checked.libraryPath != entry.libraryPath
                || !revalidateCandidate(packageRevalidator, &error)) {
                entry.state = PluginState::Error;
                entry.error = error.isEmpty() ? QStringLiteral("verified plugin paths changed after scan") : error;
                log.warn(kLogCat, QStringLiteral("skip %1: %2").arg(entry.metadata.id, entry.error));
                continue;
            }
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
        const char* binaryAbiRaw = nullptr;
        try {
            binaryAbiRaw = abi();
        } catch (const std::exception& ex) {
            entry.state = PluginState::Error;
            lib->unload();
            setErrorSafe(entry, "janus_plugin_abi() threw", ex.what());
            continue;
        } catch (...) {
            entry.state = PluginState::Error;
            lib->unload();
            setErrorSafe(entry, "janus_plugin_abi() threw unknown exception", nullptr);
            continue;
        }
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

        // create():插件构造,异常隔离(第三方 ctor 抛出不得穿透 loadAll)。此阶段
        // 插件尚无 ctx、未注册任何项,失败无需 rollback、无 p 可销毁(复核 L4:
        // create 抛异常单独文案,不再误标为 initialize)。
        IPlugin* p = nullptr;
        try {
            p = create();
        } catch (const std::exception& ex) {
            entry.state = PluginState::Error;
            lib->unload();
            setErrorSafe(entry, "plugin create() threw", ex.what());
            continue;
        } catch (...) {
            entry.state = PluginState::Error;
            lib->unload();
            setErrorSafe(entry, "plugin create() threw unknown exception", nullptr);
            continue;
        }
        if (!p) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("janus_plugin_create returned null");
            lib->unload();
            continue;
        }

        // initialize():插件经作用域上下文注册命令/服务/订阅。返回 false 或抛异常
        // 均为失败——回滚本插件已注册项、销毁 p、置 Error、继续下一个。清理各步经
        // safe*(异常隔离),顺序 rollback→destroy→unload。
        bool initOk = false;
        try {
            initOk = p->initialize(pluginCtx);
        } catch (const std::exception& ex) {
            entry.state = PluginState::Error;
            cleanupFailed(scoped, destroy, p, lib, entry.metadata.id, /*runShutdown=*/false);
            setErrorSafe(entry, "plugin initialize() threw", ex.what());
            continue;
        } catch (...) {
            entry.state = PluginState::Error;
            cleanupFailed(scoped, destroy, p, lib, entry.metadata.id, /*runShutdown=*/false);
            setErrorSafe(entry, "plugin initialize() threw unknown exception", nullptr);
            continue;
        }
        if (!initOk) {
            entry.state = PluginState::Error;
            cleanupFailed(scoped, destroy, p, lib, entry.metadata.id, /*runShutdown=*/false);
            setErrorSafe(entry, "plugin initialize() failed", nullptr);
            continue;
        }

        // Drive the lifecycle past Initialized into Active before tracking the
        // plugin, so an activate() failure can be cleaned up symmetrically
        // without leaving a half-activated record in m_loaded. 清理顺序 shutdown
        // (让插件自清)→ rollback(兜底 init/activate 期经作用域上下文的注册残留)
        // → destroy;各步经 safe* 独立隔离,任一抛出不影响其余(复核 H2 路径 B:
        // shutdown 抛异常不再跳过 rollback/destroy)。
        try {
            p->activate();
        } catch (const std::exception& ex) {
            entry.state = PluginState::Error;
            cleanupFailed(scoped, destroy, p, lib, entry.metadata.id, /*runShutdown=*/true);
            setErrorSafe(entry, "plugin activate() threw", ex.what());
            continue;
        } catch (...) {
            entry.state = PluginState::Error;
            cleanupFailed(scoped, destroy, p, lib, entry.metadata.id, /*runShutdown=*/true);
            setErrorSafe(entry, "plugin activate() threw unknown exception", nullptr);
            continue;
        }

        auto rec = std::make_unique<Loaded>();
        rec->entryId = entry.metadata.id;
        rec->runningEntry = entry;
        rec->runningEntry.state = PluginState::Active;
        rec->revalidate = packageRevalidator;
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
    // 两阶段关停：先让所有插件 deactivate（停止窗口、回调和后台任务），确认
    // 整个插件图已静默后，再 shutdown/destroy 服务对象。单插件内仍保持
    // deactivate → shutdown；依赖关系仍按逆拓扑执行。之所以不能逐插件一口气
    // 销毁，是因为可选服务不一定写进 depends_on：较早加载的消费方后台任务
    // 可能仍在使用较晚加载的服务，逐个销毁会形成关停期 UAF。
    //
    // 每个第三方生命周期调用仍独立隔离；任一抛出不能阻断其它插件收尾，也不能
    // 逃出 ~PluginManager()（否则 std::terminate）。
    for (auto it = m_loaded.rbegin(); it != m_loaded.rend(); ++it) {
        auto& rec = *it;
        const QString id = rec->entryId;
        if (rec->plugin) {
            // 复审五轮 4-1:teardown 前封闭新增注册——deactivate()/shutdown() 经存下的
            // 作用域上下文注册新资源会在插件 destroy 后残留悬空(unregister 家族不封闭,
            // 故 shutdown 仍可正常注销自身已注册项)。
            if (rec->scoped) rec->scoped->seal();
            try {
                rec->plugin->deactivate();
            } catch (const std::exception& ex) {
                log.warn(kLogCat, QStringLiteral("plugin deactivate() threw %1: %2")
                                      .arg(id, QString::fromUtf8(ex.what())));
            } catch (...) {
                log.warn(kLogCat, QStringLiteral("plugin deactivate() threw %1").arg(id));
            }
        }
    }

    for (auto it = m_loaded.rbegin(); it != m_loaded.rend(); ++it) {
        auto& rec = *it;
        const QString id = rec->entryId;
        if (rec->plugin) {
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
