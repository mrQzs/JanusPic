#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>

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
    void loadsCompatibleAbiPlugin();
    void rejectsMissingAbiEntryPoint();
    void rejectsIncompatibleBinaryAbi();
    void loadsDependenciesBeforeDependents();
    void skipsDisabledPlugin();
    void rejectsMissingDependency();
    void rejectsDependencyCycle();
};

void PluginManagerTest::loadsCompatibleAbiPlugin() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PluginManagerCompatible"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    plugin::PluginManager manager(&ctx, &cfg);
    manager.scan(QDir(fixtureRoot()).absoluteFilePath(QStringLiteral("compatible-root")));

    QCOMPARE(manager.entries().size(), 1);
    QCOMPARE(manager.loadAll(), 1);

    const plugin::PluginEntry entry = onlyEntry(manager);
    QCOMPARE(entry.state, plugin::PluginState::Initialized);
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
        QCOMPARE(entry.state, plugin::PluginState::Initialized);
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
    QCOMPARE(entry.state, plugin::PluginState::Initialized);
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

QTEST_MAIN(PluginManagerTest)
#include "PluginManagerTest.moc"
