#include "janus/base/AutostartManager.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <memory>

using namespace janus;
using Status = base::AutostartManager::Status;

// F14 片1:自启管理器。单测走临时 ini 注入(永不碰真 Run 键);
// NativeFormat 真回环单独走 HKCU\Software\JanusPicTest 临时子键(测后自删)。
class AutostartManagerTest : public QObject {
    Q_OBJECT
private slots:
    void buildCommandQuotesAndFlag();
    void equivalentAcceptsCaseAndSeparators();
    void equivalentAcceptsUnquotedNoSpacePath();
    void equivalentCollapsesArgSpaces();
    void equivalentAcceptsTabSeparator();
    void equivalentRejectsMissingFlag();
    void equivalentRejectsExtraArgs();
    void equivalentRejectsDifferentExe();
    void statusAbsentOnEmptyStore();
    void enableRoundTripsToEnabledHere();
    void disableRemovesValue();
    void foreignValueReportsStale();
    void movedExeReportsStaleForNewInstance();
    void clearStaleEntryRemoves();
    void emptyValueIsStaleNotAbsent();
    void setEnabledFailsWithoutBackend();
#ifdef Q_OS_WIN
    void nativeRegistryRoundTrip();
#endif
#ifdef Q_OS_MACOS
    void nativeLaunchAgentPlistRoundTrip();
#endif
#ifdef Q_OS_LINUX
    void nativeLinuxDesktopEntryAndDisabledStates();
#endif

private:
    // 每用例独享 ini 后端(QTemporaryDir 生命周期由 lambda 捕获共享)。
    static base::AutostartManager::SettingsFactory iniFactory(
        const std::shared_ptr<QTemporaryDir>& dir) {
        return [dir]() {
            return std::make_unique<QSettings>(
                dir->filePath(QStringLiteral("run.ini")), QSettings::IniFormat);
        };
    }
};

void AutostartManagerTest::buildCommandQuotesAndFlag() {
    const QString cmd = base::AutostartManager::buildCommand(
        QStringLiteral("C:/Program Files/JanusPic/JanusPic.exe"));
    // 引号包裹(防空格路径劫持)+ 原生分隔符 + 静默驻留参数。
    QCOMPARE(cmd, QStringLiteral(
        "\"C:\\Program Files\\JanusPic\\JanusPic.exe\" --tray-start"));
}

void AutostartManagerTest::equivalentAcceptsCaseAndSeparators() {
    QVERIFY(base::AutostartManager::commandsEquivalent(
        QStringLiteral("\"C:\\Apps\\JanusPic.exe\" --tray-start"),
        QStringLiteral("\"c:/apps/JANUSPIC.EXE\" --tray-start")));
}

void AutostartManagerTest::equivalentAcceptsUnquotedNoSpacePath() {
    QVERIFY(base::AutostartManager::commandsEquivalent(
        QStringLiteral("C:\\Apps\\JanusPic.exe --tray-start"),
        QStringLiteral("\"C:\\Apps\\JanusPic.exe\" --tray-start")));
}

void AutostartManagerTest::equivalentCollapsesArgSpaces() {
    QVERIFY(base::AutostartManager::commandsEquivalent(
        QStringLiteral("\"C:\\A\\a.exe\"   --tray-start  "),
        QStringLiteral("\"C:\\A\\a.exe\" --tray-start")));
}

void AutostartManagerTest::equivalentAcceptsTabSeparator() {
    // 复核修正回归(片1低2):CreateProcess 按空白分词,tab 与空格同效。
    QVERIFY(base::AutostartManager::commandsEquivalent(
        QStringLiteral("C:\\Apps\\JanusPic.exe\t--tray-start"),
        QStringLiteral("\"C:\\Apps\\JanusPic.exe\" --tray-start")));
}

void AutostartManagerTest::equivalentRejectsMissingFlag() {
    // 仅 exe 匹配但缺 --tray-start ≠ 启用(设计 T6:整命令精确等价)。
    QVERIFY(!base::AutostartManager::commandsEquivalent(
        QStringLiteral("\"C:\\A\\a.exe\""),
        QStringLiteral("\"C:\\A\\a.exe\" --tray-start")));
}

void AutostartManagerTest::equivalentRejectsExtraArgs() {
    QVERIFY(!base::AutostartManager::commandsEquivalent(
        QStringLiteral("\"C:\\A\\a.exe\" --tray-start --other"),
        QStringLiteral("\"C:\\A\\a.exe\" --tray-start")));
}

void AutostartManagerTest::equivalentRejectsDifferentExe() {
    QVERIFY(!base::AutostartManager::commandsEquivalent(
        QStringLiteral("\"C:\\B\\b.exe\" --tray-start"),
        QStringLiteral("\"C:\\A\\a.exe\" --tray-start")));
}

void AutostartManagerTest::statusAbsentOnEmptyStore() {
    auto dir = std::make_shared<QTemporaryDir>();
    base::AutostartManager mgr(QStringLiteral("JanusPic"),
                               QStringLiteral("C:/Apps/JanusPic.exe"),
                               iniFactory(dir));
    QCOMPARE(mgr.status(), Status::Absent);
    QVERIFY(!mgr.isEnabled());
}

void AutostartManagerTest::enableRoundTripsToEnabledHere() {
    auto dir = std::make_shared<QTemporaryDir>();
    base::AutostartManager mgr(QStringLiteral("JanusPic"),
                               QStringLiteral("C:/Program Files/JanusPic/JanusPic.exe"),
                               iniFactory(dir));
    QVERIFY(mgr.setEnabled(true));            // 写后回读校验通过
    QCOMPARE(mgr.status(), Status::EnabledHere);
    QVERIFY(mgr.isEnabled());
    QVERIFY(mgr.registeredCommand().contains(QStringLiteral("--tray-start")));
}

void AutostartManagerTest::disableRemovesValue() {
    auto dir = std::make_shared<QTemporaryDir>();
    base::AutostartManager mgr(QStringLiteral("JanusPic"),
                               QStringLiteral("C:/Apps/JanusPic.exe"),
                               iniFactory(dir));
    QVERIFY(mgr.setEnabled(true));
    QVERIFY(mgr.setEnabled(false));
    QCOMPARE(mgr.status(), Status::Absent);
    QVERIFY(mgr.registeredCommand().isEmpty());
}

void AutostartManagerTest::foreignValueReportsStale() {
    auto dir = std::make_shared<QTemporaryDir>();
    auto factory = iniFactory(dir);
    factory()->setValue(QStringLiteral("JanusPic"),
                        QStringLiteral("\"C:\\Other\\viewer.exe\" /autorun"));
    base::AutostartManager mgr(QStringLiteral("JanusPic"),
                               QStringLiteral("C:/Apps/JanusPic.exe"), factory);
    QCOMPARE(mgr.status(), Status::StaleOrForeign);
    QVERIFY(!mgr.isEnabled());   // 残留 ≠ 启用(设计 T6 三态)
}

void AutostartManagerTest::movedExeReportsStaleForNewInstance() {
    auto dir = std::make_shared<QTemporaryDir>();
    auto factory = iniFactory(dir);
    base::AutostartManager old(QStringLiteral("JanusPic"),
                               QStringLiteral("C:/OldPlace/JanusPic.exe"), factory);
    QVERIFY(old.setEnabled(true));
    // 挪目录后的新安装视角:旧值是残留;打开开关即以新路径覆写修复。
    base::AutostartManager moved(QStringLiteral("JanusPic"),
                                 QStringLiteral("D:/NewPlace/JanusPic.exe"), factory);
    QCOMPARE(moved.status(), Status::StaleOrForeign);
    QVERIFY(moved.setEnabled(true));
    QCOMPARE(moved.status(), Status::EnabledHere);
}

void AutostartManagerTest::clearStaleEntryRemoves() {
    auto dir = std::make_shared<QTemporaryDir>();
    auto factory = iniFactory(dir);
    factory()->setValue(QStringLiteral("JanusPic"),
                        QStringLiteral("\"C:\\Old\\JanusPic.exe\" --tray-start"));
    base::AutostartManager mgr(QStringLiteral("JanusPic"),
                               QStringLiteral("C:/New/JanusPic.exe"), factory);
    QCOMPARE(mgr.status(), Status::StaleOrForeign);
    QVERIFY(mgr.clearStaleEntry());
    QCOMPARE(mgr.status(), Status::Absent);
}

void AutostartManagerTest::emptyValueIsStaleNotAbsent() {
    // 复核修正回归(片1低1):空串值=存在但不等价 → StaleOrForeign(可清除),
    // 误判 Absent 会藏掉设置页「清除」入口。
    auto dir = std::make_shared<QTemporaryDir>();
    auto factory = iniFactory(dir);
    factory()->setValue(QStringLiteral("JanusPic"), QString());
    base::AutostartManager mgr(QStringLiteral("JanusPic"),
                               QStringLiteral("C:/Apps/JanusPic.exe"), factory);
    QCOMPARE(mgr.status(), Status::StaleOrForeign);
    QVERIFY(mgr.clearStaleEntry());
    QCOMPARE(mgr.status(), Status::Absent);
}

void AutostartManagerTest::setEnabledFailsWithoutBackend() {
    // 后端不可用(工厂产空):写失败必须如实返回 false(组策略锁同路径),
    // 不抛不崩——设置页开关据此回弹。
    base::AutostartManager mgr(QStringLiteral("JanusPic"),
                               QStringLiteral("C:/Apps/JanusPic.exe"),
                               []() { return std::unique_ptr<QSettings>(); });
    QVERIFY(!mgr.setEnabled(true));
    QCOMPARE(mgr.status(), Status::Absent);
}

#ifdef Q_OS_WIN
void AutostartManagerTest::nativeRegistryRoundTrip() {
    // 一审低1:ini 验不了 NativeFormat 注册表行为——真写 HKCU 临时子键
    // (非真 Run 键)回环,测后整键自删。
    const QString testRoot = QStringLiteral(
        "HKEY_CURRENT_USER\\Software\\JanusPicTest\\F14Run");
    auto factory = [testRoot]() {
        return std::make_unique<QSettings>(testRoot, QSettings::NativeFormat);
    };
    {
        base::AutostartManager mgr(QStringLiteral("JanusPic"),
                                   QCoreApplication::applicationFilePath(),
                                   factory);
        QVERIFY(mgr.setEnabled(true));
        QCOMPARE(mgr.status(), Status::EnabledHere);
        QVERIFY(mgr.setEnabled(false));
        QCOMPARE(mgr.status(), Status::Absent);
    }
    QSettings(QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTest"),
              QSettings::NativeFormat).remove(QStringLiteral("F14Run"));
}
#endif

#ifdef Q_OS_MACOS
void AutostartManagerTest::nativeLaunchAgentPlistRoundTrip() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QByteArray prevHome = qgetenv("HOME");
    const auto restoreHome = qScopeGuard([&] {
        if (prevHome.isEmpty()) qunsetenv("HOME");
        else qputenv("HOME", prevHome);
    });
    qputenv("HOME", tmp.path().toUtf8());

    const QString appId = QStringLiteral("JanusPicTestMac");
    const QString exe = QStringLiteral("/Applications/JanusPic.app/Contents/MacOS/JanusPic");
    base::AutostartManager mgr(appId, exe);
    QCOMPARE(mgr.status(), Status::Absent);
    QVERIFY(mgr.setEnabled(true));
    QCOMPARE(mgr.status(), Status::EnabledHere);

    const QString plistPath = QDir(tmp.path()).filePath(
        QStringLiteral("Library/LaunchAgents/com.janus.%1.plist").arg(appId));
    QVERIFY(QFile::exists(plistPath));

    base::AutostartManager moved(appId, QStringLiteral("/tmp/Other.app/Contents/MacOS/JanusPic"));
    QCOMPARE(moved.status(), Status::StaleOrForeign);

    QVERIFY(mgr.setEnabled(false));
    QCOMPARE(mgr.status(), Status::Absent);
    QVERIFY(!QFile::exists(plistPath));
}
#endif

#ifdef Q_OS_LINUX
void AutostartManagerTest::nativeLinuxDesktopEntryAndDisabledStates() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const bool hadXdg = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
    const QByteArray prevXdg = qgetenv("XDG_CONFIG_HOME");
    const auto restoreXdg = qScopeGuard([&] {
        if (!hadXdg) qunsetenv("XDG_CONFIG_HOME");
        else qputenv("XDG_CONFIG_HOME", prevXdg);
    });
    qputenv("XDG_CONFIG_HOME", tmp.path().toUtf8());

    const QString appId = QStringLiteral("com.janus.JanusPicTest");
    const QString exe = QStringLiteral("/usr/bin/JanusPic");
    base::AutostartManager mgr(appId, exe);
    QCOMPARE(mgr.status(), Status::Absent);
    QVERIFY(mgr.setEnabled(true));
    QCOMPARE(mgr.status(), Status::EnabledHere);

    const QString desktopPath = QDir(tmp.path()).filePath(
        QStringLiteral("autostart/%1.desktop").arg(appId));
    QVERIFY(QFile::exists(desktopPath));

    // Hidden=true must report StaleOrForeign
    {
        QFile f(desktopPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate));
        f.write("[Desktop Entry]\nType=Application\nExec=/usr/bin/JanusPic --tray-start\nHidden=true\n");
    }
    QCOMPARE(mgr.status(), Status::StaleOrForeign);

    // X-GNOME-Autostart-enabled=false must report StaleOrForeign
    {
        QFile f(desktopPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate));
        f.write("[Desktop Entry]\nType=Application\nExec=/usr/bin/JanusPic --tray-start\nX-GNOME-Autostart-enabled=false\n");
    }
    QCOMPARE(mgr.status(), Status::StaleOrForeign);

    QVERIFY(mgr.clearStaleEntry());
    QCOMPARE(mgr.status(), Status::Absent);
}
#endif

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(AutostartManager) {
    QCoreApplication app(argc, argv);
    AutostartManagerTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "AutostartManagerTest.moc"
