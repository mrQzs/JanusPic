#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>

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

}  // namespace

class PluginManagerTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void loadsCompatibleAbiPlugin();
    void rejectsMissingAbiEntryPoint();
    void rejectsIncompatibleBinaryAbi();
    void loadsDependenciesBeforeDependents();
    void skipsDisabledPlugin();
    void rejectsMissingDependency();
    void rejectsDependencyCycle();
    void drivesActivateThenDeactivate();
};

void PluginManagerTest::initTestCase() {
    // 把整个测试进程的 UserScope QSettings 重定向到隔离临时目录，避免真实
    // ConfigStore 写入 %APPDATA%/注册表污染用户配置。
    const QString sandbox =
        QDir::tempPath() + QStringLiteral("/janus-plugin-mgr-test-cfg");
    QDir().mkpath(sandbox);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, sandbox);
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

QTEST_MAIN(PluginManagerTest)
#include "PluginManagerTest.moc"
