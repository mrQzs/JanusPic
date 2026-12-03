// P08 KeybindingsStore：生效快捷键（覆盖优先）、冲突检测（按生效键、排除自身）、
// 写覆盖/清覆盖时广播 keybindings.changed、JSON 导入导出、default 预设清空覆盖。

#include "KeybindingsStore.h"
#include "ShortcutBinding.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"

#include <QDir>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QtTest>

using namespace janus;

namespace {

plugin::Command makeCommand(const QString& id, const QString& shortcut) {
    plugin::Command cmd;
    cmd.id       = id;
    cmd.title    = id;
    cmd.anchor   = QStringLiteral("main_menu/plugins");
    cmd.shortcut = shortcut;
    cmd.trigger  = []() {};
    return cmd;
}

struct Fixture {
    base::ConfigStore      cfg{QStringLiteral("JanusPicTest"), QStringLiteral("KeybindingsStore")};
    plugin::CommandRegistry registry;
    plugin::EventBus        bus;
    Fixture() {
        cfg.remove(QStringLiteral("keybindings"));
        cfg.sync();
        registry.registerCommand(makeCommand(QStringLiteral("cmd.alpha"), QStringLiteral("A")));
        registry.registerCommand(makeCommand(QStringLiteral("cmd.beta"),  QStringLiteral("B")));
        registry.registerCommand(makeCommand(QStringLiteral("cmd.bare"),  QString()));
    }
};

}  // namespace

class KeybindingsStoreTest : public QObject {
    Q_OBJECT
private slots:
    void effectivePrefersOverrideThenDeclared();
    void conflictDetectsEffectiveKeyExcludingSelf();
    void setOverridePersistsAndPublishes();
    void clearOverrideRestoresDeclared();
    void jsonRoundTrip();
    void defaultPresetClearsOverrides();
    void canonicalizesCrossPlatformShortcutText();
    void rejectsMultiChordAndModifierOnlyBindings();
    void conflictDetectionUsesCanonicalText();
    void updateConflictsComeFromNewDefaultsTakenByUser();
};

// B11-T2:新版把键给了某命令,而用户之前把同一个键自定给了别的命令 → 冲突;两种选法各自生效。
void KeybindingsStoreTest::updateConflictsComeFromNewDefaultsTakenByUser() {
    Fixture f;
    KeybindingsStore store(&f.cfg, &f.registry, &f.bus);
    QVERIFY(store.defaultsConflicts().isEmpty());   // 第一次运行:没有快照
    store.storeDefaultsSnapshot(QStringLiteral("2.0.0"));
    QCOMPARE(store.defaultsSnapshotVersion(), QStringLiteral("2.0.0"));
    store.setOverride(QStringLiteral("cmd.beta"), QStringLiteral("Ctrl+K"));
    QVERIFY(store.defaultsConflicts().isEmpty());   // 默认键没变:用户的改动不算冲突

    // 升级:新命令默认用了 Ctrl+K;alpha 的默认从 A 改成 Ctrl+K 也一样算。
    f.registry.registerCommand(makeCommand(QStringLiteral("cmd.gamma"), QStringLiteral("Ctrl+K")));
    auto conflicts = store.defaultsConflicts();
    QCOMPARE(conflicts.size(), 1);
    QCOMPARE(conflicts.front().commandId, QStringLiteral("cmd.gamma"));
    QCOMPARE(conflicts.front().userCommandId, QStringLiteral("cmd.beta"));
    QCOMPARE(conflicts.front().shortcut, QStringLiteral("Ctrl+K"));

    store.resolveConflict(conflicts.front(), false);   // 保留我的:gamma 没有快捷键
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.gamma")), QString());
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.beta")), QStringLiteral("Ctrl+K"));
    store.clearOverride(QStringLiteral("cmd.gamma"));
    store.resolveConflict(conflicts.front(), true);    // 用新默认:beta 解绑,gamma 用 Ctrl+K
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.beta")), QString());
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.gamma")), QStringLiteral("Ctrl+K"));

    store.storeDefaultsSnapshot(QStringLiteral("2.1.0"));
    QVERIFY(store.defaultsConflicts().isEmpty());   // 记进快照后不再提示
}

void KeybindingsStoreTest::effectivePrefersOverrideThenDeclared() {
    Fixture f;
    KeybindingsStore store(&f.cfg, &f.registry, &f.bus);

    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.alpha")), QStringLiteral("A"));
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.bare")), QString());

    store.setOverride(QStringLiteral("cmd.alpha"), QStringLiteral("Ctrl+X"));
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.alpha")), QStringLiteral("Ctrl+X"));
    QVERIFY(store.hasOverride(QStringLiteral("cmd.alpha")));
}

void KeybindingsStoreTest::conflictDetectsEffectiveKeyExcludingSelf() {
    Fixture f;
    KeybindingsStore store(&f.cfg, &f.registry, &f.bus);

    // B 已被 cmd.beta（声明键）占用。
    QCOMPARE(store.conflictingCommand(QStringLiteral("cmd.alpha"), QStringLiteral("B")),
             QStringLiteral("cmd.beta"));
    // 自己改回自己的键不算冲突。
    QCOMPARE(store.conflictingCommand(QStringLiteral("cmd.alpha"), QStringLiteral("A")),
             QString());
    // 空键永不冲突。
    QCOMPARE(store.conflictingCommand(QStringLiteral("cmd.alpha"), QString()), QString());

    // 覆盖改变生效键后，冲突跟随生效键：beta 覆盖为 Ctrl+Y，B 不再被占用。
    store.setOverride(QStringLiteral("cmd.beta"), QStringLiteral("Ctrl+Y"));
    QCOMPARE(store.conflictingCommand(QStringLiteral("cmd.alpha"), QStringLiteral("B")),
             QString());
    QCOMPARE(store.conflictingCommand(QStringLiteral("cmd.alpha"), QStringLiteral("Ctrl+Y")),
             QStringLiteral("cmd.beta"));
}

void KeybindingsStoreTest::setOverridePersistsAndPublishes() {
    Fixture f;
    KeybindingsStore store(&f.cfg, &f.registry, &f.bus);

    QVariantMap last;
    int events = 0;
    f.bus.subscribe(QStringLiteral("keybindings.changed"),
                    [&](const QVariantMap& payload) { ++events; last = payload; });

    store.setOverride(QStringLiteral("cmd.alpha"), QStringLiteral("Ctrl+X"));
    QCOMPARE(events, 1);
    QCOMPARE(last.value(QStringLiteral("id")).toString(), QStringLiteral("cmd.alpha"));
    QCOMPARE(last.value(QStringLiteral("shortcut")).toString(), QStringLiteral("Ctrl+X"));
    QCOMPARE(f.cfg.get(QStringLiteral("keybindings/overrides/cmd.alpha"), {}).toString(),
             QStringLiteral("Ctrl+X"));
}

void KeybindingsStoreTest::clearOverrideRestoresDeclared() {
    Fixture f;
    KeybindingsStore store(&f.cfg, &f.registry, &f.bus);
    store.setOverride(QStringLiteral("cmd.alpha"), QStringLiteral("Ctrl+X"));

    QVariantMap last;
    f.bus.subscribe(QStringLiteral("keybindings.changed"),
                    [&](const QVariantMap& payload) { last = payload; });

    store.clearOverride(QStringLiteral("cmd.alpha"));
    QVERIFY(!store.hasOverride(QStringLiteral("cmd.alpha")));
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.alpha")), QStringLiteral("A"));
    // 广播的是恢复后的声明键，UI 据此把动作绑回 A。
    QCOMPARE(last.value(QStringLiteral("shortcut")).toString(), QStringLiteral("A"));
}

void KeybindingsStoreTest::jsonRoundTrip() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("keys.json"));

    Fixture f;
    KeybindingsStore store(&f.cfg, &f.registry, &f.bus);
    store.setOverride(QStringLiteral("cmd.alpha"), QStringLiteral("Ctrl+X"));
    store.setOverride(QStringLiteral("cmd.bare"),  QStringLiteral("Ctrl+Z"));
    QVERIFY(store.exportJson(path));

    // 新环境导入：覆盖恢复并逐条广播。
    Fixture g;
    KeybindingsStore other(&g.cfg, &g.registry, &g.bus);
    int events = 0;
    g.bus.subscribe(QStringLiteral("keybindings.changed"),
                    [&](const QVariantMap&) { ++events; });
    QVERIFY(other.importJson(path));
    QCOMPARE(other.effectiveShortcut(QStringLiteral("cmd.alpha")), QStringLiteral("Ctrl+X"));
    QCOMPARE(other.effectiveShortcut(QStringLiteral("cmd.bare")),  QStringLiteral("Ctrl+Z"));
    QCOMPARE(events, 2);

    QVERIFY(!other.importJson(QDir(tmp.path()).absoluteFilePath(QStringLiteral("missing.json"))));
}

void KeybindingsStoreTest::defaultPresetClearsOverrides() {
    Fixture f;
    KeybindingsStore store(&f.cfg, &f.registry, &f.bus);
    store.setOverride(QStringLiteral("cmd.alpha"), QStringLiteral("Ctrl+X"));
    store.setOverride(QStringLiteral("cmd.beta"),  QStringLiteral("Ctrl+Y"));

    QVERIFY(KeybindingsStore::presetNames().contains(QStringLiteral("default")));
    store.applyPreset(QStringLiteral("default"));
    QVERIFY(!store.hasOverride(QStringLiteral("cmd.alpha")));
    QVERIFY(!store.hasOverride(QStringLiteral("cmd.beta")));
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.alpha")), QStringLiteral("A"));
}

void KeybindingsStoreTest::canonicalizesCrossPlatformShortcutText() {
    QCOMPARE(janus::keybindings::canonicalPortableText(QStringLiteral("control+shift+p")),
             QStringLiteral("Ctrl+Shift+P"));
    QCOMPARE(janus::keybindings::canonicalPortableText(QStringLiteral("Command+P")),
             QStringLiteral("Ctrl+P"));
    QCOMPARE(janus::keybindings::canonicalPortableText(QStringLiteral("option+1")),
             QStringLiteral("Alt+1"));
}

void KeybindingsStoreTest::rejectsMultiChordAndModifierOnlyBindings() {
    QVERIFY(janus::keybindings::canonicalPortableText(
                 QStringLiteral("Ctrl+K, Ctrl+P")).isEmpty());
    QVERIFY(janus::keybindings::canonicalPortableText(QStringLiteral("Shift")).isEmpty());
    QCOMPARE(janus::keybindings::canonicalPortableText(QStringLiteral("Shift"), true),
             QStringLiteral("Shift"));
}

void KeybindingsStoreTest::conflictDetectionUsesCanonicalText() {
    Fixture f;
    f.registry.registerCommand(makeCommand(QStringLiteral("cmd.gamma"),
                                            QStringLiteral("Ctrl+P")));
    KeybindingsStore store(&f.cfg, &f.registry, &f.bus);
    QCOMPARE(store.conflictingCommand(QStringLiteral("cmd.alpha"),
                                      QStringLiteral("Command+P")),
             QStringLiteral("cmd.gamma"));
    store.setOverride(QStringLiteral("cmd.alpha"), QStringLiteral("control+shift+p"));
    QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.alpha")),
             QStringLiteral("Ctrl+Shift+P"));
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(KeybindingsStore, KeybindingsStoreTest)
#include "KeybindingsStoreTest.moc"
