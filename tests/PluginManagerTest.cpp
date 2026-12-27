#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/ScopedContextFactory.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IScopedContextFactory.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <memory>
#include <stdexcept>
#include <utility>

using namespace janus;

namespace {

QString fixtureRoot() {
    return QCoreApplication::applicationDirPath() +
           QStringLiteral("/plugin-manager-fixtures");
}

plugin::PluginEntry onlyEntry(const plugin::PluginManager& manager) {
    const QList<plugin::PluginEntry> entries = manager.entries();
    Q_ASSERT(entries.size() == 1);
    return entries.first();
}

// 审查 H2 片2:多插件根按 id 取条目 + 收集真 CommandRegistry 现存命令 id。
plugin::PluginEntry entryOf(const plugin::PluginManager& manager, const QString& id) {
    for (const plugin::PluginEntry& e : manager.entries())
        if (e.metadata.id == id) return e;
    return {};
}

QByteArray fileDigest(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return {};
    return hash.result();
}

// Loader tests inject an authenticated-candidate seam. Production candidates
// come from the CMS store; no unsigned package path is enabled in the app.
plugin::VerifiedPluginCandidate candidateFromDirectory(const QString& path,
                                                       std::shared_ptr<int> checks = {}) {
    plugin::VerifiedPluginCandidate candidate;
    const QDir dir(path);
    QFile manifest(dir.filePath(QStringLiteral("plugin.json")));
    if (!manifest.open(QIODevice::ReadOnly)) return {};
    candidate.entry.metadata = plugin::PluginMetadata::fromJson(QJsonDocument::fromJson(manifest.readAll()).object());
    candidate.entry.manifestPath = QFileInfo(manifest).canonicalFilePath();
    const QString base = candidate.entry.metadata.id.section(QLatin1Char('.'), -1);
    for (const auto& suffix : {QStringLiteral(".dll"), QStringLiteral(".so"), QStringLiteral(".dylib")}) {
        const QFileInfo library(dir.filePath(base + suffix));
        if (library.exists()) { candidate.entry.libraryPath = library.canonicalFilePath(); break; }
    }
    const QString manifestPath = candidate.entry.manifestPath;
    const QString libraryPath = candidate.entry.libraryPath;
    const QByteArray manifestHash = fileDigest(manifestPath);
    const QByteArray libraryHash = fileDigest(libraryPath);
    candidate.revalidate = [manifestPath, libraryPath, manifestHash, libraryHash, checks](QString* error) {
        if (checks) ++*checks;
        if (!manifestHash.isEmpty() && !libraryHash.isEmpty()
            && fileDigest(manifestPath) == manifestHash && fileDigest(libraryPath) == libraryHash) return true;
        if (error) *error = QStringLiteral("test package bytes changed");
        return false;
    };
    return candidate;
}

plugin::VerifiedPluginCandidate copyCandidate(const QString& source, const QString& destination,
                                              const QString& version, std::shared_ptr<int> checks = {}) {
    if (!QDir().mkpath(destination)) return {};
    for (const auto& file : QDir(source).entryInfoList(QDir::Files))
        if (!QFile::copy(file.absoluteFilePath(), QDir(destination).filePath(file.fileName()))) return {};
    QFile manifest(QDir(destination).filePath(QStringLiteral("plugin.json")));
    if (!manifest.open(QIODevice::ReadOnly)) return {};
    auto object = QJsonDocument::fromJson(manifest.readAll()).object();
    manifest.close();
    object[QStringLiteral("version")] = version;
    if (!manifest.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    const auto bytes = QJsonDocument(object).toJson();
    if (manifest.write(bytes) != bytes.size()) return {};
    manifest.close();
    return candidateFromDirectory(destination, std::move(checks));
}

QSet<QString> commandIds(const core::CoreContext& ctx) {
    QSet<QString> ids;
    for (const plugin::Command& c : ctx.commands()->all()) ids.insert(c.id);
    return ids;
}

// 复审 Re-3 / 4-5:强制「回滚不完整且留真残留」的伪工厂——包装真 ScopedContextFactory,
// 但句柄的 rollback() **不撤销任何项**(模拟移除前抛的注册表)并报 false,驱动
// PluginManager 的「泄漏隔离不 destroy/不 shutdown」路径,且留下真实残留回调供验证。
class IncompleteRollbackHandle final : public plugin::IScopedPluginContext {
public:
    explicit IncompleteRollbackHandle(std::unique_ptr<plugin::IScopedPluginContext> inner)
        : m_inner(std::move(inner)) {}
    janus::core::ICoreContext* context() noexcept override { return m_inner->context(); }
    void seal() noexcept override { m_inner->seal(); }
    bool rollback() override { return false; }   // 不撤销任何项(留真残留)+ 报不完整
private:
    std::unique_ptr<plugin::IScopedPluginContext> m_inner;
};

class IncompleteRollbackFactory final : public plugin::IScopedContextFactory {
public:
    std::unique_ptr<plugin::IScopedPluginContext>
        create(janus::core::ICoreContext* parent, const QString& id) override {
        return std::make_unique<IncompleteRollbackHandle>(m_real.create(parent, id));
    }
private:
    core::ScopedContextFactory m_real;
};

}  // namespace

class PluginManagerTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void fixtureManifestsMatchHostAbi();
    void loadsCompatibleAbiPlugin();
    void rejectsMissingAbiEntryPoint();
    void rejectsIncompatibleBinaryAbi();
    void loadsDependenciesBeforeDependents();
    void skipsDisabledPlugin();
    void rejectsMissingDependency();
    void rejectsDependencyCycle();
    void rejectsUntrustedInProcessPlugin();
    void acceptsExplicitlyTrustedPlugin();
    void rejectsTrustedIdInUnexpectedDirectory();
    void rescanKeepsActiveState();
    void drivesActivateThenDeactivate();
    void rollsBackRegistrationsOnInitFalse();
    void rollsBackRegistrationsOnInitThrow();
    void rollbackSurvivesThrowingRegistrationListener();
    void cleansUpWhenActivateAndShutdownThrow();
    void leaksPluginWhenRollbackIncomplete();
    void loadsExplicitVerifiedCandidate();
    void rejectsChangedVerifiedPackageBeforeLoading();
    void verifiedProviderDoesNotBroadenTrustedIds();
    void selectsOnlyStrictlyNewerVerifiedVersions_data();
    void selectsOnlyStrictlyNewerVerifiedVersions();
    void loadsVerifiedConsumerAfterBundledDependency();
    void rescanPreservesRunningVersionSnapshot();
    void scanStillReplacesSingleRootEntries();
    void rejectsAmbiguousVerifiedSelection();
    void rejectsIncompatibleVerifiedMetadata_data();
    void rejectsIncompatibleVerifiedMetadata();
    void lazyPluginDefersLoadUntilCommandTriggered();
    void lazyPluginUnloadsPlaceholdersWithoutLoadingDll();
    void lazyPluginRejectsMissingRequiredServiceAndCommandCollision();
    void lazyPluginRollsBackOnMaterializationFailure();
    void lazyPluginSurvivesInPlaceNonCopyingCommandRegistryTrigger();
};

void PluginManagerTest::initTestCase() {
    // 把整个测试进程的 UserScope QSettings 重定向到隔离临时目录，避免真实
    // ConfigStore 写入 %APPDATA%/注册表污染用户配置。
    const QString sandbox =
        QDir::tempPath() + QStringLiteral("/janus-plugin-mgr-test-cfg");
    QDir().mkpath(sandbox);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, sandbox);
}

void PluginManagerTest::fixtureManifestsMatchHostAbi() {
    QDirIterator manifests(fixtureRoot(), {QStringLiteral("plugin.json")},
                           QDir::Files, QDirIterator::Subdirectories);
    int count = 0;
    while (manifests.hasNext()) {
        QFile file(manifests.next());
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
        const auto manifest = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(manifest.value(QStringLiteral("abi")).toString(),
                 plugin::PluginMetadata{}.abi);
        ++count;
    }
    QVERIFY(count > 0);
}

void PluginManagerTest::loadsCompatibleAbiPlugin() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerCompatible"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("compatible-root")));

    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 1);

    const plugin::PluginEntry entry = onlyEntry(manager);
    QCOMPARE(entry.state, plugin::PluginState::Active);
    QVERIFY2(entry.error.isEmpty(), qPrintable(entry.error));
}

void PluginManagerTest::rejectsMissingAbiEntryPoint() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerMissingAbi"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("missing-abi-root")));

    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 0);

    const plugin::PluginEntry entry = onlyEntry(manager);
    QCOMPARE(entry.state, plugin::PluginState::Error);
    QVERIFY2(entry.error.contains(QStringLiteral("janus_plugin_abi")), qPrintable(entry.error));
}

void PluginManagerTest::rejectsIncompatibleBinaryAbi() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerBadAbi"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("bad-abi-root")));

    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 0);

    const plugin::PluginEntry entry = onlyEntry(manager);
    QCOMPARE(entry.state, plugin::PluginState::Error);
    QVERIFY2(entry.error.contains(QStringLiteral("abi mismatch")), qPrintable(entry.error));
}

void PluginManagerTest::loadsDependenciesBeforeDependents() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerDependencies"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("dependency-root")));

    QCOMPARE(manager.entries().size(), 2);
    QCOMPARE(manager.loadAll(), 2);

    for (const plugin::PluginEntry& entry : manager.entries()) {
        QCOMPARE(entry.state, plugin::PluginState::Active);
        QVERIFY2(entry.error.isEmpty(), qPrintable(entry.error));
    }
}

void PluginManagerTest::skipsDisabledPlugin() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerDisabled"));
    cfg.remove(QStringLiteral("plugins/enabled/com.janus.test-compatible"));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("compatible-root")));
    QCOMPARE(manager.entries().size(), 1);

    manager.setPluginEnabled(QStringLiteral("com.janus.test-compatible"), false);
    QCOMPARE(manager.loadAll(), 0);

    plugin::PluginEntry entry = onlyEntry(manager);
    QCOMPARE(entry.enabled, false);
    QCOMPARE(entry.state, plugin::PluginState::Unloaded);
    QVERIFY2(entry.error.isEmpty(), qPrintable(entry.error));

    manager.setPluginEnabled(QStringLiteral("com.janus.test-compatible"), true);
    QCOMPARE(manager.loadAll(), 1);
    entry = onlyEntry(manager);
    QCOMPARE(entry.enabled, true);
    QCOMPARE(entry.state, plugin::PluginState::Active);
}

void PluginManagerTest::rejectsMissingDependency() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerMissingDependency"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("missing-dependency-root")));

    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 0);

    const plugin::PluginEntry entry = onlyEntry(manager);
    QCOMPARE(entry.state, plugin::PluginState::Error);
    QVERIFY2(entry.error.contains(QStringLiteral("missing dependency")), qPrintable(entry.error));
}

void PluginManagerTest::rejectsDependencyCycle() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerDependencyCycle"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("cycle-root")));

    QCOMPARE(manager.entries().size(), 2);
    QCOMPARE(manager.loadAll(), 0);

    for (const plugin::PluginEntry& entry : manager.entries()) {
        QCOMPARE(entry.state, plugin::PluginState::Error);
        QVERIFY2(entry.error.contains(QStringLiteral("cyclic plugin dependency")), qPrintable(entry.error));
    }
}

void PluginManagerTest::rejectsUntrustedInProcessPlugin() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("PluginManagerUntrusted"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    manager.requireTrustedPluginIds({QStringLiteral("com.janus.some-bundled-plugin")});
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("compatible-root")));

    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 0);
    const plugin::PluginEntry entry = onlyEntry(manager);
    QCOMPARE(entry.state, plugin::PluginState::Error);
    QVERIFY2(entry.error.contains(QStringLiteral("not trusted")), qPrintable(entry.error));
}

void PluginManagerTest::acceptsExplicitlyTrustedPlugin() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("PluginManagerTrusted"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    manager.requireTrustedPluginIds({QStringLiteral("com.janus.test-compatible")});
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("compatible-root")));
    QCOMPARE(manager.loadAll(), 1);
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Active);
}

void PluginManagerTest::rejectsTrustedIdInUnexpectedDirectory() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QDir source(QDir(fixtureRoot()).absoluteFilePath(
        QStringLiteral("compatible-root/com.janus.test-compatible")));
    const QString spoofDir = QDir(temp.path()).absoluteFilePath(
        QStringLiteral("plugins/unrelated-folder"));
    QVERIFY(QDir().mkpath(spoofDir));
    QVERIFY(QFile::copy(source.absoluteFilePath(QStringLiteral("plugin.json")),
                        QDir(spoofDir).absoluteFilePath(QStringLiteral("plugin.json"))));
    const QFileInfoList libraries = source.entryInfoList(
        {QStringLiteral("test-compatible.dll"), QStringLiteral("test-compatible.so"),
         QStringLiteral("test-compatible.dylib")}, QDir::Files);
    QCOMPARE(libraries.size(), 1);
    QVERIFY(QFile::copy(libraries.first().absoluteFilePath(),
                        QDir(spoofDir).absoluteFilePath(libraries.first().fileName())));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("PluginManagerSpoofedTrustedId"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    manager.requireTrustedPluginIds({QStringLiteral("com.janus.test-compatible")});
    manager.scan(QDir(temp.path()).absoluteFilePath(QStringLiteral("plugins")));

    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 0);
    const plugin::PluginEntry entry = onlyEntry(manager);
    QCOMPARE(entry.state, plugin::PluginState::Error);
    QVERIFY2(entry.error.contains(QStringLiteral("directory")), qPrintable(entry.error));
}

void PluginManagerTest::rescanKeepsActiveState() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("PluginManagerRescanActive"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    const QString root =
        QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("compatible-root"));
    manager.scan(root);
    QCOMPARE(manager.loadAll(), 1);
    manager.scan(root);
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Active);
}

void PluginManagerTest::drivesActivateThenDeactivate() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerLifecycle"));
    cfg.remove(QStringLiteral("lifecycle/trace"));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("lifecycle-root")));

    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 1);

    // After loadAll: framework drove initialize() then activate(), so the
    // plugin reaches the Active state.
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Active);
    QCOMPARE(cfg.get(QStringLiteral("lifecycle/trace"), QStringList{}).toStringList(),
             (QStringList{QStringLiteral("init"), QStringLiteral("activate")}));

    manager.unloadAll();

    // After unloadAll: deactivate() runs before shutdown().
    QCOMPARE(cfg.get(QStringLiteral("lifecycle/trace"), QStringList{}).toStringList(),
             (QStringList{QStringLiteral("init"), QStringLiteral("activate"),
                          QStringLiteral("deactivate"), QStringLiteral("shutdown")}));
}

// 审查 H2 片2:插件 initialize() 经作用域上下文注册命令后返回 false。注入真
// ScopedContextFactory 后,PluginManager 须回滚该插件注册(bad.cmd 消失),而同根
// 对照插件 peer 的 peer.cmd 存活——证明每插件独立作用域,回滚不误伤他插件。
void PluginManagerTest::rollsBackRegistrationsOnInitFalse() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerRollbackFalse"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    core::ScopedContextFactory factory;

    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("rollback-false-root")));

    QCOMPARE(manager.entries().size(), 2);
    QCOMPARE(manager.loadAll(), 1);   // peer 载入;失败插件不计入

    const plugin::PluginEntry peer = entryOf(manager, QStringLiteral("com.janus.test-peer"));
    QCOMPARE(peer.state, plugin::PluginState::Active);
    const plugin::PluginEntry bad = entryOf(manager, QStringLiteral("com.janus.test-rollback-false"));
    QCOMPARE(bad.state, plugin::PluginState::Error);
    QVERIFY2(bad.error.contains(QStringLiteral("initialize() failed")), qPrintable(bad.error));

    const QSet<QString> ids = commandIds(ctx);
    QVERIFY2(ids.contains(QStringLiteral("peer.cmd")), "对照插件命令应存活");
    QVERIFY2(!ids.contains(QStringLiteral("bad.cmd")), "失败插件命令应被 owner 回滚撤销");
}

// 审查 H2 片2:插件 initialize() 注册命令后抛异常。loadAll 须捕获(不穿透中断、
// 进程存活)、回滚本插件注册、销毁已 new 的对象,且**继续加载其后的插件**。根内
// 三插件按 id 序:peer(前)→rollback-throw(中,抛)→zafter(后);断言 zafter 仍
// 加载证 loadAll 未在中途异常后终止(复核 L5)。
void PluginManagerTest::rollsBackRegistrationsOnInitThrow() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerRollbackThrow"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    core::ScopedContextFactory factory;

    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("rollback-throw-root")));

    QCOMPARE(manager.entries().size(), 3);
    QCOMPARE(manager.loadAll(), 2);   // 不崩即证异常边界;peer 与 zafter 均加载

    const plugin::PluginEntry bad = entryOf(manager, QStringLiteral("com.janus.test-rollback-throw"));
    QCOMPARE(bad.state, plugin::PluginState::Error);
    QVERIFY2(bad.error.contains(QStringLiteral("threw")), qPrintable(bad.error));
    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-peer")).state,
             plugin::PluginState::Active);
    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-zafter")).state,
             plugin::PluginState::Active);

    const QSet<QString> ids = commandIds(ctx);
    QVERIFY2(ids.contains(QStringLiteral("peer.cmd")), "前置对照插件命令应存活");
    QVERIFY2(ids.contains(QStringLiteral("after.cmd")), "失败后加载的插件命令应存活(证延续)");
    QVERIFY2(!ids.contains(QStringLiteral("bad.cmd")), "抛异常插件命令应被 owner 回滚撤销");
}

// 审查 H2 片2 复核(高 H1):真 CommandRegistry 上注册一个会抛异常的
// onCommandRegistered 监听器。命令入表在先、通知在后——若监听器异常穿透,
// registerCommand 不返回,作用域账本漏记该命令,失败插件回滚撤不掉→留悬空回调。
// 修复后 CommandRegistry 隔离监听器异常,故失败插件的 bad.cmd 仍被正确回滚。
void PluginManagerTest::rollbackSurvivesThrowingRegistrationListener() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerThrowingListener"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    core::ScopedContextFactory factory;

    // 每次命令注册都抛——覆盖 peer.cmd 与 bad.cmd 两次注册。
    ctx.commands()->onCommandRegistered([](const plugin::Command&) {
        throw std::runtime_error("listener boom");
    });

    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("rollback-false-root")));

    QCOMPARE(manager.entries().size(), 2);
    QCOMPARE(manager.loadAll(), 1);   // 监听器异常被隔离,peer 正常加载

    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-peer")).state,
             plugin::PluginState::Active);
    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-rollback-false")).state,
             plugin::PluginState::Error);

    const QSet<QString> ids = commandIds(ctx);
    QVERIFY2(ids.contains(QStringLiteral("peer.cmd")), "监听器抛异常不应阻断成功注册");
    QVERIFY2(!ids.contains(QStringLiteral("bad.cmd")),
             "监听器抛异常后失败插件命令仍须被回滚(H1)");
}

// 审查 H2 片2 复核(高 H2 路径 B):插件 activate() 抛异常、且随后 shutdown() 也抛。
// 失败清理各步须异常隔离——shutdown 抛出不得跳过 rollback/destroy,也不得穿透
// loadAll。根内三插件:peer(前)→activate-throw(中)→zafter(后);断言 act.cmd
// 被回滚、peer/zafter 均加载(loadAll 未因 shutdown 抛异常而崩溃或提前终止)。
void PluginManagerTest::cleansUpWhenActivateAndShutdownThrow() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerActivateThrow"));
    cfg.remove(QStringLiteral("test/act-destroyed"));   // 复审 Re-4:重置 destroy 标记
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    core::ScopedContextFactory factory;

    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("activate-throw-root")));

    QCOMPARE(manager.entries().size(), 3);
    QCOMPARE(manager.loadAll(), 2);   // 不崩即证 shutdown 抛异常被隔离;peer/zafter 加载

    const plugin::PluginEntry bad = entryOf(manager, QStringLiteral("com.janus.test-activate-throw"));
    QCOMPARE(bad.state, plugin::PluginState::Error);
    QVERIFY2(bad.error.contains(QStringLiteral("activate")), qPrintable(bad.error));
    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-peer")).state,
             plugin::PluginState::Active);
    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-zafter")).state,
             plugin::PluginState::Active);

    const QSet<QString> ids = commandIds(ctx);
    QVERIFY2(!ids.contains(QStringLiteral("act.cmd")),
             "activate 失败后 rollback 须仍执行(shutdown 抛异常不得跳过)");
    QVERIFY2(!ids.contains(QStringLiteral("late.cmd")),
             "shutdown 期的新注册应被 seal 拦截(否则绕过回滚、destroy 后悬空 UAF)");
    QVERIFY2(ids.contains(QStringLiteral("peer.cmd")) && ids.contains(QStringLiteral("after.cmd")),
             "前后插件均应加载(loadAll 未被 shutdown 异常中断)");
    // 复审 Re-4:证 destroy 必达——失败插件析构写下的标记应可见(删 safeDestroy 即红)。
    QVERIFY2(cfg.get(QStringLiteral("test/act-destroyed"), false).toBool(),
             "activate 失败后插件对象须被 destroy(rollback 与 destroy 均必达)");
}

// 复审 Re-3:回滚报**不完整**时,PluginManager 必须泄漏失败插件(不 destroy),以杜绝
// 残留注册指向已销毁对象的 UAF;同时不崩、后续插件仍加载。用强制 rollback→false 的
// 伪工厂驱动该路径,断言失败插件未被 destroy(析构标记未写)。
void PluginManagerTest::leaksPluginWhenRollbackIncomplete() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerIncompleteRollback"));
    cfg.remove(QStringLiteral("test/act-destroyed"));
    cfg.remove(QStringLiteral("test/act-triggered"));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    IncompleteRollbackFactory factory;

    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("activate-throw-root")));

    QCOMPARE(manager.entries().size(), 3);
    QCOMPARE(manager.loadAll(), 2);   // 不崩;peer/zafter 仍加载(失败插件被泄漏隔离)

    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-activate-throw")).state,
             plugin::PluginState::Error);
    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-peer")).state,
             plugin::PluginState::Active);
    QCOMPARE(entryOf(manager, QStringLiteral("com.janus.test-zafter")).state,
             plugin::PluginState::Active);

    // rollback 报不完整→插件被泄漏而非 destroy(也未 shutdown)→析构标记**未**写。
    QVERIFY2(!cfg.get(QStringLiteral("test/act-destroyed"), false).toBool(),
             "回滚不完整时失败插件应被泄漏隔离,不得 destroy(否则残留注册→UAF)");

    // 回滚不完整=残留未撤销:act.cmd 仍在真实注册表(证 rollback 确未移除)。
    QVERIFY2(commandIds(ctx).contains(QStringLiteral("act.cmd")),
             "回滚不完整应留下真实残留命令");

    // 调用残留回调:它捕获插件 this、用插件存的作用域上下文、代码在泄漏模块内。能
    // 成功写标记即证 plugin+scoped+module 三者均被保活(删 scoped/lib.release 之一即崩)。
    QVERIFY(ctx.commands()->trigger(QStringLiteral("act.cmd")));
    QVERIFY2(cfg.get(QStringLiteral("test/act-triggered"), false).toBool(),
             "残留回调应可安全调用(插件/作用域上下文/模块均须保活)");
}

void PluginManagerTest::loadsExplicitVerifiedCandidate() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedLoad"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    core::ScopedContextFactory factory;
    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.requireTrustedPluginIds({});
    auto checks = std::make_shared<int>(0);
    const auto candidate = candidateFromDirectory(
        QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root/com.janus.test-compatible")), checks);
    QVERIFY(candidate.entry.metadata.isValid());
    manager.setVerifiedPluginProvider([candidate] { return QList{candidate}; });
    QTemporaryDir empty;
    QVERIFY(empty.isValid());
    manager.scan(empty.path());
    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(*checks, 1);
    QCOMPARE(manager.loadAll(), 1);
    QCOMPARE(*checks, 2);
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Active);
}

void PluginManagerTest::rejectsChangedVerifiedPackageBeforeLoading() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    auto checks = std::make_shared<int>(0);
    const auto candidate = copyCandidate(
        QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root/com.janus.test-compatible")),
        temporary.filePath(QStringLiteral("package/content")), QStringLiteral("2.0.0"), checks);
    QVERIFY(candidate.entry.metadata.isValid());
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedTamper"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    manager.requireTrustedPluginIds({});
    manager.setVerifiedPluginProvider([candidate] { return QList{candidate}; });
    manager.scan(temporary.filePath(QStringLiteral("absent-bundled-root")));
    QCOMPARE(manager.entries().size(), 1);
    QFile library(candidate.entry.libraryPath);
    QVERIFY(library.open(QIODevice::Append));
    QCOMPARE(library.write("tampered", 8), qint64(8));
    library.close();
    QCOMPARE(manager.loadAll(), 0);
    QCOMPARE(*checks, 2);
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Error);
    QCOMPARE(onlyEntry(manager).error, QStringLiteral("test package bytes changed"));
}

void PluginManagerTest::verifiedProviderDoesNotBroadenTrustedIds() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedNoTrustWidening"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    manager.requireTrustedPluginIds({});
    auto unsignedCandidate = candidateFromDirectory(
        QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root/com.janus.test-compatible")));
    unsignedCandidate.revalidate = {};
    manager.setVerifiedPluginProvider([unsignedCandidate] { return QList{unsignedCandidate}; });
    manager.scan(QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root")));
    QCOMPARE(manager.loadAll(), 0);
    QVERIFY(onlyEntry(manager).error.contains(QStringLiteral("not trusted")));
    manager.setVerifiedPluginProvider({});
    manager.scan(QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root")));
    QCOMPARE(manager.loadAll(), 0);
    QVERIFY(onlyEntry(manager).error.contains(QStringLiteral("not trusted")));
}

void PluginManagerTest::selectsOnlyStrictlyNewerVerifiedVersions_data() {
    QTest::addColumn<QString>("version");
    QTest::addColumn<bool>("selected");
    QTest::newRow("older") << QStringLiteral("0.9.9") << false;
    QTest::newRow("same") << QStringLiteral("1.0.0") << false;
    QTest::newRow("new-patch") << QStringLiteral("1.0.1") << true;
    QTest::newRow("new-major") << QStringLiteral("2.0.0") << true;
}

void PluginManagerTest::selectsOnlyStrictlyNewerVerifiedVersions() {
    QFETCH(QString, version);
    QFETCH(bool, selected);
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString bundledRoot = QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root"));
    const auto candidate = copyCandidate(QDir(bundledRoot).filePath(QStringLiteral("com.janus.test-compatible")),
        temporary.filePath(QStringLiteral("packages/version/content")), version);
    QVERIFY(candidate.entry.metadata.isValid());
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedVersion"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    manager.requireTrustedPluginIds({candidate.entry.metadata.id});
    manager.setVerifiedPluginProvider([candidate] { return QList{candidate}; });
    manager.scan(bundledRoot);
    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(onlyEntry(manager).metadata.version, selected ? version : QStringLiteral("1.0.0"));
    QCOMPARE(onlyEntry(manager).libraryPath == candidate.entry.libraryPath, selected);
    // Removing a selection restores the bundled version on a fresh scan.
    manager.setVerifiedPluginProvider({});
    manager.scan(bundledRoot);
    QCOMPARE(onlyEntry(manager).metadata.version, QStringLiteral("1.0.0"));
    QVERIFY(onlyEntry(manager).libraryPath != candidate.entry.libraryPath);
}

void PluginManagerTest::loadsVerifiedConsumerAfterBundledDependency() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString sourceRoot = QDir(fixtureRoot()).filePath(QStringLiteral("dependency-root"));
    // These legacy fixture targets use target-name DLLs. A production trusted
    // directory must use its plugin ID tail, just like a signed market package.
    for (const auto& id : {QStringLiteral("com.janus.test-provider"), QStringLiteral("com.janus.test-consumer")}) {
        const QDir source(QDir(sourceRoot).filePath(id));
        const QDir destination(temporary.filePath(id));
        QVERIFY(QDir().mkpath(destination.path()));
        for (const auto& file : source.entryInfoList(QDir::Files)) {
            const bool library = file.suffix() == QStringLiteral("dll") || file.suffix() == QStringLiteral("so")
                || file.suffix() == QStringLiteral("dylib");
            const QString name = library ? id.section('.', -1) + '.' + file.suffix() : file.fileName();
            QVERIFY(QFile::copy(file.absoluteFilePath(), destination.filePath(name)));
        }
    }
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedDependency"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    core::ScopedContextFactory factory;
    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.requireTrustedPluginIds({QStringLiteral("com.janus.test-provider")});
    const QString root = temporary.path();
    const auto consumer = candidateFromDirectory(QDir(root).filePath(QStringLiteral("com.janus.test-consumer")));
    manager.setVerifiedPluginProvider([consumer] { return QList{consumer}; });
    manager.scan(root);
    QCOMPARE(manager.entries().size(), 2);
    QCOMPARE(manager.loadAll(), 2); // Consumer initialize requires provider's real service.
    QCOMPARE(entryOf(manager, consumer.entry.metadata.id).state, plugin::PluginState::Active);
}

void PluginManagerTest::rescanPreservesRunningVersionSnapshot() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString root = QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root"));
    const auto next = copyCandidate(QDir(root).filePath(QStringLiteral("com.janus.test-compatible")),
        temporary.filePath(QStringLiteral("next/content")), QStringLiteral("2.0.0"));
    QVERIFY(next.entry.metadata.isValid());
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedRunningSnapshot"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    manager.requireTrustedPluginIds({next.entry.metadata.id});
    manager.scan(root);
    QCOMPARE(manager.loadAll(), 1);
    const auto running = onlyEntry(manager);
    manager.setVerifiedPluginProvider([next] { return QList{next}; });
    manager.scan(root);
    const auto after = onlyEntry(manager);
    QCOMPARE(after.state, plugin::PluginState::Active);
    QCOMPARE(after.metadata.version, running.metadata.version);
    QCOMPARE(after.manifestPath, running.manifestPath);
    QCOMPARE(after.libraryPath, running.libraryPath);
    manager.unloadAll();
    manager.scan(root);
    QCOMPARE(onlyEntry(manager).metadata.version, QStringLiteral("2.0.0"));
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Unloaded);
}

void PluginManagerTest::scanStillReplacesSingleRootEntries() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedLegacyScan"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    QTemporaryDir empty;
    QVERIFY(empty.isValid());
    manager.scan(QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root")));
    QCOMPARE(manager.entries().size(), 1);
    manager.scan(empty.path());
    QVERIFY(manager.entries().isEmpty());
    manager.setVerifiedPluginProvider([] { return QList<plugin::VerifiedPluginCandidate>{}; });
    manager.scan(QDir(fixtureRoot()).filePath(QStringLiteral("dependency-root")));
    QCOMPARE(manager.entries().size(), 2);
    manager.scan(empty.filePath(QStringLiteral("missing")));
    QVERIFY(manager.entries().isEmpty());
}

void PluginManagerTest::rejectsAmbiguousVerifiedSelection() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedAmbiguous"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    const auto candidate = candidateFromDirectory(
        QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root/com.janus.test-compatible")));
    manager.setVerifiedPluginProvider([candidate] { return QList{candidate, candidate}; });
    QTemporaryDir empty;
    manager.scan(empty.path());
    QVERIFY(manager.entries().isEmpty());
    QCOMPARE(manager.loadAll(), 0);
}

void PluginManagerTest::rejectsIncompatibleVerifiedMetadata_data() {
    QTest::addColumn<QString>("kind");
    QTest::newRow("abi") << QStringLiteral("abi");
    QTest::newRow("mode") << QStringLiteral("mode");
    QTest::newRow("version-suffix") << QStringLiteral("suffix");
    QTest::newRow("version-leading-zero") << QStringLiteral("leading-zero");
    QTest::newRow("manifest-mismatch") << QStringLiteral("manifest-mismatch");
    QTest::newRow("relative-path") << QStringLiteral("relative-path");
    QTest::newRow("throwing-verifier") << QStringLiteral("throwing-verifier");
}

void PluginManagerTest::rejectsIncompatibleVerifiedMetadata() {
    QFETCH(QString, kind);
    auto candidate = candidateFromDirectory(
        QDir(fixtureRoot()).filePath(QStringLiteral("compatible-root/com.janus.test-compatible")));
    if (kind == QStringLiteral("abi")) candidate.entry.metadata.abi = QStringLiteral("janus-plugin-0.0");
    else if (kind == QStringLiteral("mode")) candidate.entry.metadata.load_mode = QStringLiteral("sub-process");
    else if (kind == QStringLiteral("suffix")) candidate.entry.metadata.version = QStringLiteral("1.0.1-beta");
    else if (kind == QStringLiteral("leading-zero")) candidate.entry.metadata.version = QStringLiteral("01.0.1");
    else if (kind == QStringLiteral("manifest-mismatch")) candidate.entry.metadata.version = QStringLiteral("2.0.0");
    else if (kind == QStringLiteral("relative-path")) candidate.entry.libraryPath = QStringLiteral("test-compatible.dll");
    else candidate.revalidate = [](QString*) -> bool { throw std::runtime_error("rejected"); };
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("VerifiedMetadata"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    plugin::PluginManager manager(&ctx, &cfg);
    manager.setVerifiedPluginProvider([candidate] { return QList{candidate}; });
    QTemporaryDir empty;
    manager.scan(empty.path());
    QVERIFY(manager.entries().isEmpty());
    QCOMPARE(manager.loadAll(), 0);
}

void PluginManagerTest::lazyPluginDefersLoadUntilCommandTriggered() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerLazyHappy"));
    cfg.remove(QStringLiteral("lazy/trace"));
    cfg.remove(QStringLiteral("lazy/fail_init"));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    core::ScopedContextFactory factory;

    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    const QString root = QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("lazy-root"));
    manager.scan(root);
    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 1);

    const QString pluginId = QStringLiteral("com.janus.test-lazy");
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Active);
    QVERIFY(!manager.isPluginMaterialized(pluginId));
    QVERIFY(cfg.get(QStringLiteral("lazy/trace"), QStringList{}).toStringList().isEmpty());

    const plugin::Command* placeholder = nullptr;
    const QList<plugin::Command> allCmds = ctx.commands()->all();
    bool sawTwo = false;
    for (const plugin::Command& cmd : allCmds) {
        if (cmd.id == QStringLiteral("lazy.one")) placeholder = &cmd;
        if (cmd.id == QStringLiteral("lazy.two")) sawTwo = true;
    }
    QVERIFY(placeholder != nullptr);
    QCOMPARE(placeholder->title, QStringLiteral("Lazy One"));
    QCOMPARE(placeholder->anchor, QStringLiteral("main_menu/tools"));
    QCOMPARE(placeholder->shortcut, QStringLiteral("Ctrl+Alt+1"));
    QVERIFY(sawTwo);

    // Rescanning while deferred must preserve Active state without loading the DLL.
    manager.scan(root);
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Active);
    QVERIFY(!manager.isPluginMaterialized(pluginId));

    // First command execution materializes the DLL, drives initialize() + activate(),
    // and forwards execution to the real command handler.
    QVERIFY(ctx.commands()->trigger(QStringLiteral("lazy.one")));
    QVERIFY(manager.isPluginMaterialized(pluginId));
    QCOMPARE(cfg.get(QStringLiteral("lazy/trace"), QStringList{}).toStringList(),
             (QStringList{QStringLiteral("init"), QStringLiteral("activate"),
                          QStringLiteral("run:one")}));

    // Subsequent commands execute directly without re-initializing.
    QVERIFY(ctx.commands()->trigger(QStringLiteral("lazy.two")));
    QCOMPARE(cfg.get(QStringLiteral("lazy/trace"), QStringList{}).toStringList(),
             (QStringList{QStringLiteral("init"), QStringLiteral("activate"),
                          QStringLiteral("run:one"), QStringLiteral("run:two")}));

    manager.unloadAll();
    QVERIFY(!manager.isPluginMaterialized(pluginId));
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Unloaded);
    QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.one")));
    QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.two")));
    QCOMPARE(cfg.get(QStringLiteral("lazy/trace"), QStringList{}).toStringList(),
             (QStringList{QStringLiteral("init"), QStringLiteral("activate"),
                          QStringLiteral("run:one"), QStringLiteral("run:two"),
                          QStringLiteral("deactivate"), QStringLiteral("shutdown")}));
}

void PluginManagerTest::lazyPluginUnloadsPlaceholdersWithoutLoadingDll() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerLazyUnload"));
    cfg.remove(QStringLiteral("lazy/trace"));
    cfg.remove(QStringLiteral("lazy/fail_init"));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    core::ScopedContextFactory factory;

    plugin::PluginManager manager(&ctx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("lazy-root")));
    QCOMPARE(manager.loadAll(), 1);

    const QString pluginId = QStringLiteral("com.janus.test-lazy");
    QVERIFY(!manager.isPluginMaterialized(pluginId));
    QVERIFY(commandIds(ctx).contains(QStringLiteral("lazy.one")));
    QVERIFY(commandIds(ctx).contains(QStringLiteral("lazy.two")));

    manager.unloadAll();
    QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Unloaded);
    QVERIFY(!manager.isPluginMaterialized(pluginId));
    QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.one")));
    QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.two")));
    QVERIFY(cfg.get(QStringLiteral("lazy/trace"), QStringList{}).toStringList().isEmpty());
}

void PluginManagerTest::lazyPluginRejectsMissingRequiredServiceAndCommandCollision() {
    const QDir srcDir(QDir(fixtureRoot()).absoluteFilePath(
        QStringLiteral("lazy-root/com.janus.test-lazy")));

    // 1. Missing required_services fails at loadAll() with no placeholders left behind.
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString dst = QDir(temp.path()).absoluteFilePath(QStringLiteral("com.janus.test-lazy"));
        QVERIFY(QDir().mkpath(dst));
        for (const QFileInfo& fi : srcDir.entryInfoList(QDir::Files))
            QVERIFY(QFile::copy(fi.absoluteFilePath(), QDir(dst).filePath(fi.fileName())));

        QFile mf(QDir(dst).filePath(QStringLiteral("plugin.json")));
        QVERIFY(mf.open(QIODevice::ReadOnly));
        QJsonObject obj = QJsonDocument::fromJson(mf.readAll()).object();
        mf.close();
        obj[QStringLiteral("required_services")] =
            QJsonArray{QStringLiteral("com.janus.nonexistent.service")};
        QVERIFY(mf.open(QIODevice::WriteOnly | QIODevice::Truncate));
        mf.write(QJsonDocument(obj).toJson());
        mf.close();

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("PluginManagerLazyMissingService"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        core::ScopedContextFactory factory;
        plugin::PluginManager manager(&ctx, &cfg);
        manager.setScopedContextFactory(&factory);
        manager.scan(temp.path());
        QCOMPARE(manager.loadAll(), 0);
        const plugin::PluginEntry entry = onlyEntry(manager);
        QCOMPARE(entry.state, plugin::PluginState::Error);
        QVERIFY2(entry.error.contains(QStringLiteral("missing required service")),
                 qPrintable(entry.error));
        QVERIFY(commandIds(ctx).isEmpty());
    }

    // 2. Command collision rolls back previously registered lazy placeholders.
    {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("PluginManagerLazyCollision"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        core::ScopedContextFactory factory;

        bool existingRan = false;
        plugin::Command existing;
        existing.id = QStringLiteral("lazy.two");
        existing.title = QStringLiteral("Preexisting Host Command");
        existing.trigger = [&existingRan] { existingRan = true; };
        ctx.commands()->registerCommand(std::move(existing));

        plugin::PluginManager manager(&ctx, &cfg);
        manager.setScopedContextFactory(&factory);
        manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("lazy-root")));
        QCOMPARE(manager.loadAll(), 0);
        const plugin::PluginEntry entry = onlyEntry(manager);
        QCOMPARE(entry.state, plugin::PluginState::Error);
        QVERIFY2(entry.error.contains(QStringLiteral("command id collision")),
                 qPrintable(entry.error));
        QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.one")));
        QVERIFY(commandIds(ctx).contains(QStringLiteral("lazy.two")));
        QVERIFY(ctx.commands()->trigger(QStringLiteral("lazy.two")));
        QVERIFY(existingRan);
    }
}

void PluginManagerTest::lazyPluginRollsBackOnMaterializationFailure() {
    // 1. initialize() returns false when lazy command is clicked -> rolls back partial
    //    registrations and removes all lazy placeholders, marking entry Error.
    {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("PluginManagerLazyInitFail"));
        cfg.remove(QStringLiteral("lazy/trace"));
        cfg.set(QStringLiteral("lazy/fail_init"), true);
        cfg.sync();
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        core::ScopedContextFactory factory;

        plugin::PluginManager manager(&ctx, &cfg);
        manager.setScopedContextFactory(&factory);
        manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("lazy-root")));
        QCOMPARE(manager.loadAll(), 1);
        QCOMPARE(onlyEntry(manager).state, plugin::PluginState::Active);

        // Trigger dispatches to the placeholder (which returns void -> trigger() == true),
        // rolls back partial registrations, unregisters all placeholders, and marks Error.
        QVERIFY(ctx.commands()->trigger(QStringLiteral("lazy.one")));
        const plugin::PluginEntry entry = onlyEntry(manager);
        QCOMPARE(entry.state, plugin::PluginState::Error);
        QVERIFY2(entry.error.contains(QStringLiteral("initialize() failed")),
                 qPrintable(entry.error));
        QVERIFY(!manager.isPluginMaterialized(QStringLiteral("com.janus.test-lazy")));
        QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.partial")));
        QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.one")));
        QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.two")));
        QVERIFY(!ctx.commands()->trigger(QStringLiteral("lazy.one")));
    }

    // 2. Deleted/unreadable library file when lazy command is clicked -> fails cleanly.
    {
        const QDir srcDir(QDir(fixtureRoot()).absoluteFilePath(
            QStringLiteral("lazy-root/com.janus.test-lazy")));
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString dst = QDir(temp.path()).absoluteFilePath(QStringLiteral("com.janus.test-lazy"));
        QVERIFY(QDir().mkpath(dst));
        QString copiedLibPath;
        for (const QFileInfo& fi : srcDir.entryInfoList(QDir::Files)) {
            const QString target = QDir(dst).filePath(fi.fileName());
            QVERIFY(QFile::copy(fi.absoluteFilePath(), target));
            if (fi.fileName() != QStringLiteral("plugin.json"))
                copiedLibPath = target;
        }
        QVERIFY(!copiedLibPath.isEmpty());

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("PluginManagerLazyMissingLib"));
        cfg.set(QStringLiteral("lazy/fail_init"), false);
        cfg.sync();
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        core::ScopedContextFactory factory;

        plugin::PluginManager manager(&ctx, &cfg);
        manager.setScopedContextFactory(&factory);
        manager.scan(temp.path());
        QCOMPARE(manager.loadAll(), 1);
        QVERIFY(QFile::remove(copiedLibPath));

        QVERIFY(ctx.commands()->trigger(QStringLiteral("lazy.one")));
        const plugin::PluginEntry entry = onlyEntry(manager);
        QCOMPARE(entry.state, plugin::PluginState::Error);
        QVERIFY(!entry.error.isEmpty());
        QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.one")));
        QVERIFY(!commandIds(ctx).contains(QStringLiteral("lazy.two")));
        QVERIFY(!ctx.commands()->trigger(QStringLiteral("lazy.one")));
    }
}

void PluginManagerTest::lazyPluginSurvivesInPlaceNonCopyingCommandRegistryTrigger() {
    class DirectInvokeCommandRegistry final : public plugin::ICommandRegistry {
    public:
        bool registerCommand(plugin::Command cmd) override {
            if (cmd.id.isEmpty() || m_cmds.contains(cmd.id)) return false;
            m_cmds.insert(cmd.id, std::move(cmd));
            return true;
        }
        bool unregisterCommand(const QString& id) override {
            return m_cmds.remove(id);
        }
        bool trigger(const QString& id) override {
            auto it = m_cmds.find(id);
            if (it == m_cmds.end() || !it->trigger) return false;
            // Intentionally invoke in-place without copying std::function first:
            // unregisterCommand(id) inside triggerLazyCommand destroys this map entry.
            it->trigger();
            return true;
        }
        QList<plugin::Command> all() const override { return m_cmds.values(); }
        void onCommandRegistered(ChangeHandler) override {}
        void onCommandUnregistered(RemovalHandler) override {}
    private:
        QHash<QString, plugin::Command> m_cmds;
    };

    class DirectCmdCoreContext final : public core::ICoreContext {
    public:
        DirectCmdCoreContext(core::ICoreContext& base, plugin::ICommandRegistry& cmds)
            : m_base(base), m_cmds(cmds) {}
        core::IDocumentSession* document() const noexcept override { return m_base.document(); }
        core::IImageSourceRegistry* imageSources() const noexcept override { return m_base.imageSources(); }
        plugin::IServiceLocator* services() const noexcept override { return m_base.services(); }
        plugin::IEventBus* eventBus() const noexcept override { return m_base.eventBus(); }
        plugin::ICommandRegistry* commands() const noexcept override { return &m_cmds; }
        base::ILogger* logger() const noexcept override { return m_base.logger(); }
        base::IConfigStore* config() const noexcept override { return m_base.config(); }
        core::IDirectoryNavigator* navigator() const noexcept override { return m_base.navigator(); }
    private:
        core::ICoreContext& m_base;
        plugin::ICommandRegistry& m_cmds;
    };

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("PluginManagerLazyDirectInvoke"));
    cfg.remove(QStringLiteral("lazy/trace"));
    cfg.set(QStringLiteral("lazy/fail_init"), false);
    cfg.sync();

    core::CoreContext baseCtx(&base::Logger::instance(), &cfg);
    DirectInvokeCommandRegistry directCmds;
    DirectCmdCoreContext directCtx(baseCtx, directCmds);
    core::ScopedContextFactory factory;

    plugin::PluginManager manager(&directCtx, &cfg);
    manager.setScopedContextFactory(&factory);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("lazy-root")));
    QCOMPARE(manager.loadAll(), 1);
    QVERIFY(!manager.isPluginMaterialized(QStringLiteral("com.janus.test-lazy")));

    // Triggering through DirectInvokeCommandRegistry destroys the placeholder lambda
    // mid-call inside unregisterCommand(); value-owned IDs in triggerLazyCommand keep
    // materialization and command forwarding safe.
    QVERIFY(directCmds.trigger(QStringLiteral("lazy.one")));
    QVERIFY(manager.isPluginMaterialized(QStringLiteral("com.janus.test-lazy")));
    QCOMPARE(cfg.get(QStringLiteral("lazy/trace"), QStringList{}).toStringList(),
             (QStringList{QStringLiteral("init"), QStringLiteral("activate"),
                          QStringLiteral("run:one")}));
    manager.unloadAll();
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PluginManager, PluginManagerTest)
#include "PluginManagerTest.moc"
