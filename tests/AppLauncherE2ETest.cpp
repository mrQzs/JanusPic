#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#include <memory>
#include <vector>

namespace {

struct ProcessGuard {
    std::vector<std::unique_ptr<QProcess>> processes;

    ProcessGuard() = default;
    ProcessGuard(const ProcessGuard&) = delete;
    ProcessGuard& operator=(const ProcessGuard&) = delete;

    ~ProcessGuard() {
        for (auto it = processes.rbegin(); it != processes.rend(); ++it) {
            QProcess* proc = it->get();
            if (!proc) continue;
            proc->disconnect();
            if (proc->state() != QProcess::NotRunning) {
                proc->kill();
                proc->waitForFinished(3000);
            }
        }
    }

    QProcess& createProcess() {
        processes.push_back(std::make_unique<QProcess>());
        return *processes.back();
    }
};

struct IsolatedLaunchEnv {
    QTemporaryDir root;
    QString tempDir;
    QString configDir;
    QString appDataDir;
    QString localAppDataDir;
    QString userName;

    bool init() {
        if (!root.isValid()) return false;
        const QDir base(root.path());
        tempDir = base.absoluteFilePath(QStringLiteral("temp"));
        configDir = base.absoluteFilePath(QStringLiteral("config"));
        appDataDir = base.absoluteFilePath(QStringLiteral("appdata"));
        localAppDataDir = base.absoluteFilePath(QStringLiteral("localappdata"));
        if (!base.mkpath(QStringLiteral("temp"))
            || !base.mkpath(QStringLiteral("config/JanusPic"))
            || !base.mkpath(QStringLiteral("appdata"))
            || !base.mkpath(QStringLiteral("localappdata"))) {
            return false;
        }
#ifndef Q_OS_WIN
        const QString canonicalTemp = QFileInfo(tempDir).canonicalFilePath();
        if (!canonicalTemp.isEmpty()) tempDir = canonicalTemp;
#endif
        userName = QStringLiteral("JanusE2E_")
            + QUuid::createUuid().toString(QUuid::Id128).left(12);

        const QString iniPath =
            QDir(configDir).absoluteFilePath(QStringLiteral("JanusPic/JanusPic.ini"));
        QSettings ini(iniPath, QSettings::IniFormat);
        ini.setValue(QStringLiteral("ui/general/singleInstance"), true);
        ini.setValue(QStringLiteral("ui/general/startupMode"), QStringLiteral("blank"));
        ini.setValue(QStringLiteral("ui/general/language"), QStringLiteral("en_US"));
        ini.setValue(QStringLiteral("ui/tray/closeToTray"), false);
        ini.setValue(QStringLiteral("ui/updates/autoCheck"), false);
        ini.sync();
        return ini.status() == QSettings::NoError;
    }

    QProcessEnvironment buildProcessEnv() const {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        const QString nativeTemp = QDir::toNativeSeparators(tempDir);
        env.insert(QStringLiteral("TEMP"), nativeTemp);
        env.insert(QStringLiteral("TMP"), nativeTemp);
#ifndef Q_OS_WIN
        env.insert(QStringLiteral("TMPDIR"), nativeTemp);
        env.remove(QStringLiteral("XDG_RUNTIME_DIR"));
#endif
        env.insert(QStringLiteral("JANUS_CONFIG_DIR"),
                   QDir::toNativeSeparators(configDir));
        env.insert(QStringLiteral("APPDATA"),
                   QDir::toNativeSeparators(appDataDir));
        env.insert(QStringLiteral("LOCALAPPDATA"),
                   QDir::toNativeSeparators(localAppDataDir));
        env.insert(QStringLiteral("USERNAME"), userName);
        env.insert(QStringLiteral("USER"), userName);
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("QT_FORCE_STDERR_LOGGING"), QStringLiteral("1"));
        if (!env.contains(QStringLiteral("QT_PLUGIN_PATH"))
            || env.value(QStringLiteral("QT_PLUGIN_PATH")).isEmpty()) {
            env.insert(QStringLiteral("QT_PLUGIN_PATH"),
                       QStringLiteral(JANUS_QT_PLUGIN_DIR));
        }
        if (!env.contains(QStringLiteral("QT_QPA_FONTDIR"))
            || env.value(QStringLiteral("QT_QPA_FONTDIR")).isEmpty()) {
#ifdef Q_OS_WIN
            const QString winDir = env.value(QStringLiteral("WINDIR"),
                                             QStringLiteral("C:\\Windows"));
            env.insert(QStringLiteral("QT_QPA_FONTDIR"),
                       QDir::toNativeSeparators(winDir + QStringLiteral("/Fonts")));
#elif defined(Q_OS_MACOS)
            env.insert(QStringLiteral("QT_QPA_FONTDIR"),
                       QStringLiteral("/System/Library/Fonts"));
#else
            env.insert(QStringLiteral("QT_QPA_FONTDIR"),
                       QStringLiteral("/usr/share/fonts"));
#endif
        }
        return env;
    }

    QString singleInstanceLockPath() const {
#ifdef Q_OS_WIN
        return QDir(tempDir).absoluteFilePath(
            QStringLiteral("JanusPic-%1.lock").arg(userName));
#else
        const QString baseName = QStringLiteral("JanusPic-%1").arg(userName);
        const QString runtimeDir = QDir(tempDir).absoluteFilePath(baseName);
        const QString sockPath = QDir(runtimeDir).filePath(baseName);
        if (QFile::encodeName(sockPath).size() < 96) {
            return sockPath + QStringLiteral(".lock");
        }
        const QString shortName = QString::fromLatin1(
            QCryptographicHash::hash(baseName.toUtf8(), QCryptographicHash::Sha256)
                .toHex()
                .left(16));
        return QDir(runtimeDir).filePath(shortName + QStringLiteral(".lock"));
#endif
    }

    QString tempSessionRoot() const {
        return QDir(tempDir).absoluteFilePath(QStringLiteral("JanusPic"));
    }

    QStringList tempLockFiles() const {
        const QDir locksDir(QDir(tempSessionRoot()).absoluteFilePath(QStringLiteral(".locks")));
        if (!locksDir.exists()) return {};
        return locksDir.entryList({QStringLiteral("inst-*.lock")}, QDir::Files);
    }
};

struct CommandOutput {
    bool finished = false;
    QProcess::ExitStatus exitStatus = QProcess::CrashExit;
    int exitCode = -1;
    QString stdOut;
    QString stdErr;
};

CommandOutput runAppAndWait(const IsolatedLaunchEnv& env,
                            const QStringList& args,
                            int timeoutMs = 15000) {
    QProcess proc;
    proc.setProgram(QStringLiteral(JANUS_APP_EXECUTABLE));
    proc.setArguments(args);
    proc.setProcessEnvironment(env.buildProcessEnv());
    proc.start();
    CommandOutput out;
    if (!proc.waitForStarted(5000)) {
        out.stdErr = proc.errorString();
        return out;
    }
    out.finished = proc.waitForFinished(timeoutMs);
    if (!out.finished) {
        proc.kill();
        proc.waitForFinished(3000);
    }
    out.exitStatus = proc.exitStatus();
    out.exitCode = proc.exitCode();
    out.stdOut = QString::fromUtf8(proc.readAllStandardOutput());
    out.stdErr = QString::fromUtf8(proc.readAllStandardError());
    return out;
}

bool writeTouchFile(const QString& path) {
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath())) return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write("data");
    return true;
}

}  // namespace

class AppLauncherE2ETest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY2(QFileInfo::exists(QStringLiteral(JANUS_APP_EXECUTABLE)),
                 qPrintable(QStringLiteral("Missing JanusPic executable: ")
                            + QStringLiteral(JANUS_APP_EXECUTABLE)));
    }

    void helpVersionAndInvalidFlagExitCleanly() {
        IsolatedLaunchEnv env;
        QVERIFY(env.init());

        const CommandOutput ver = runAppAndWait(env, {QStringLiteral("--version")});
        QVERIFY(ver.finished);
        QCOMPARE(ver.exitStatus, QProcess::NormalExit);
        QCOMPARE(ver.exitCode, 0);
        QVERIFY2(ver.stdOut.contains(QStringLiteral("JanusPic")),
                 qPrintable(ver.stdOut));

        const CommandOutput help = runAppAndWait(
            env, {QStringLiteral("--help"), QStringLiteral("--language=en_US")});
        QVERIFY(help.finished);
        QCOMPARE(help.exitStatus, QProcess::NormalExit);
        QCOMPARE(help.exitCode, 0);
        QVERIFY2(help.stdOut.contains(QStringLiteral("--tray-start")),
                 qPrintable(help.stdOut));
        QVERIFY2(help.stdOut.contains(QStringLiteral("--quit")),
                 qPrintable(help.stdOut));

        const CommandOutput unknown = runAppAndWait(
            env, {QStringLiteral("--unknown-option-xyz")});
        QVERIFY(unknown.finished);
        QCOMPARE(unknown.exitStatus, QProcess::NormalExit);
        QCOMPARE(unknown.exitCode, 2);
        QVERIFY(!unknown.stdErr.trimmed().isEmpty());

        const CommandOutput conflict = runAppAndWait(
            env, {QStringLiteral("--slideshow"), QStringLiteral("--fullscreen")});
        QVERIFY(conflict.finished);
        QCOMPARE(conflict.exitStatus, QProcess::NormalExit);
        QCOMPARE(conflict.exitCode, 2);
        QVERIFY(!conflict.stdErr.trimmed().isEmpty());
    }

    void trayStartPrimaryAndSecondaryTrayStartExitsSilently() {
        IsolatedLaunchEnv env;
        QVERIFY(env.init());

        QString primaryStderr;
        ProcessGuard guard;
        QProcess& primary = guard.createProcess();
        QObject::connect(&primary, &QProcess::readyReadStandardError,
                         &primary, [&primary, &primaryStderr] {
                             primaryStderr += QString::fromUtf8(
                                 primary.readAllStandardError());
                         });
        primary.setProgram(QStringLiteral(JANUS_APP_EXECUTABLE));
        primary.setArguments(
            {QStringLiteral("--tray-start"), QStringLiteral("--language=en_US")});
        primary.setProcessEnvironment(env.buildProcessEnv());
        primary.start();
        QVERIFY(primary.waitForStarted(5000));

        QTRY_VERIFY_WITH_TIMEOUT(
            QFileInfo::exists(env.singleInstanceLockPath())
                && !env.tempLockFiles().isEmpty()
                && primaryStderr.contains(QStringLiteral("loaded ")),
            15000);
        QCOMPARE(primary.state(), QProcess::Running);
        QVERIFY(!primary.waitForFinished(250));

        const CommandOutput secondary = runAppAndWait(
            env,
            {QStringLiteral("--tray-start"), QStringLiteral("--language=en_US")});
        QVERIFY(secondary.finished);
        QCOMPARE(secondary.exitStatus, QProcess::NormalExit);
        QCOMPARE(secondary.exitCode, 0);
        QVERIFY2(secondary.stdErr.contains(
                     QStringLiteral("tray-start: primary already resident, exiting silently")),
                 qPrintable(secondary.stdErr));
        QCOMPARE(primary.state(), QProcess::Running);

        const CommandOutput quitCmd = runAppAndWait(
            env, {QStringLiteral("--quit"), QStringLiteral("--language=en_US")});
        QVERIFY(quitCmd.finished);
        QCOMPARE(quitCmd.exitStatus, QProcess::NormalExit);
        QCOMPARE(quitCmd.exitCode, 0);

        QVERIFY2(primary.waitForFinished(15000),
                 qPrintable(QStringLiteral("Primary did not exit on --quit. stderr:\n")
                            + primaryStderr));
        QCOMPARE(primary.exitStatus(), QProcess::NormalExit);
        QCOMPARE(primary.exitCode(), 0);
        QVERIFY(env.tempLockFiles().isEmpty());
    }

    void secondaryForwardsImageWithoutDisruptingPrimaryTempSession() {
        IsolatedLaunchEnv env;
        QVERIFY(env.init());

        const QString staleShot =
            QDir(env.tempSessionRoot()).absoluteFilePath(
                QStringLiteral("screenshots/stale.png"));
        const QString keepClipboard =
            QDir(env.tempSessionRoot()).absoluteFilePath(
                QStringLiteral("clipboard/keep.png"));
        QVERIFY(writeTouchFile(staleShot));
        QVERIFY(writeTouchFile(keepClipboard));

        QString primaryStderr;
        ProcessGuard guard;
        QProcess& primary = guard.createProcess();
        QObject::connect(&primary, &QProcess::readyReadStandardError,
                         &primary, [&primary, &primaryStderr] {
                             primaryStderr += QString::fromUtf8(
                                 primary.readAllStandardError());
                         });
        primary.setProgram(QStringLiteral(JANUS_APP_EXECUTABLE));
        primary.setArguments({QStringLiteral("--language=en_US")});
        primary.setProcessEnvironment(env.buildProcessEnv());
        primary.start();
        QVERIFY(primary.waitForStarted(5000));

        QTRY_VERIFY_WITH_TIMEOUT(
            QFileInfo::exists(env.singleInstanceLockPath())
                && !env.tempLockFiles().isEmpty()
                && !QFileInfo::exists(staleShot)
                && primaryStderr.contains(QStringLiteral("loaded ")),
            15000);
        QVERIFY(QFileInfo::exists(keepClipboard));

        const QString activeShot =
            QDir(env.tempSessionRoot()).absoluteFilePath(
                QStringLiteral("screenshots/active_shot.png"));
        const QString activeDownload =
            QDir(env.tempSessionRoot()).absoluteFilePath(
                QStringLiteral("downloaded/active_dl.jpg"));
        QVERIFY(writeTouchFile(activeShot));
        QVERIFY(writeTouchFile(activeDownload));

        const QString sampleImage =
            QDir(env.root.path()).absoluteFilePath(QStringLiteral("sample.png"));
        QImage img(16, 16, QImage::Format_RGB32);
        img.fill(Qt::green);
        QVERIFY(img.save(sampleImage, "PNG"));

        const CommandOutput secondary = runAppAndWait(
            env, {QStringLiteral("--language=en_US"), sampleImage});
        QVERIFY(secondary.finished);
        QCOMPARE(secondary.exitStatus, QProcess::NormalExit);
        QCOMPARE(secondary.exitCode, 0);
        QVERIFY2(secondary.stdErr.contains(
                     QStringLiteral("forwarded 1 path(s) to primary instance, exiting")),
                 qPrintable(secondary.stdErr));

        QTRY_VERIFY_WITH_TIMEOUT(
            primaryStderr.contains(QStringLiteral("sample.png")),
            15000);
        QVERIFY2(QFileInfo::exists(activeShot),
                 "Secondary exit must not delete primary screenshots session");
        QVERIFY2(QFileInfo::exists(activeDownload),
                 "Secondary exit must not delete primary downloaded session");
        QVERIFY(QFileInfo::exists(keepClipboard));

        const CommandOutput quitCmd = runAppAndWait(
            env, {QStringLiteral("--quit"), QStringLiteral("--language=en_US")});
        QVERIFY(quitCmd.finished);
        QCOMPARE(quitCmd.exitStatus, QProcess::NormalExit);
        QCOMPARE(quitCmd.exitCode, 0);

        QVERIFY2(primary.waitForFinished(15000),
                 qPrintable(QStringLiteral("Primary did not exit on --quit. stderr:\n")
                            + primaryStderr));
        QCOMPARE(primary.exitStatus(), QProcess::NormalExit);
        QCOMPARE(primary.exitCode(), 0);
        QVERIFY2(!QFileInfo::exists(activeShot),
                 "Primary clean exit must clean screenshots/");
        QVERIFY2(!QFileInfo::exists(activeDownload),
                 "Primary clean exit must clean downloaded/");
        QVERIFY(env.tempLockFiles().isEmpty());
        QVERIFY2(QFileInfo::exists(keepClipboard),
                 "TempSessionCleanup must preserve clipboard/");
    }

    void quitWithoutPrimaryExitsCleanlyAndMissingPathWarns() {
        IsolatedLaunchEnv env;
        QVERIFY(env.init());

        const CommandOutput idleQuit = runAppAndWait(
            env, {QStringLiteral("--quit"), QStringLiteral("--language=en_US")});
        QVERIFY(idleQuit.finished);
        QCOMPARE(idleQuit.exitStatus, QProcess::NormalExit);
        QCOMPARE(idleQuit.exitCode, 0);
        QVERIFY2(idleQuit.stdErr.contains(
                     QStringLiteral("quit requested, no primary instance running")),
                 qPrintable(idleQuit.stdErr));

        QString primaryStderr;
        ProcessGuard guard;
        QProcess& primary = guard.createProcess();
        QObject::connect(&primary, &QProcess::readyReadStandardError,
                         &primary, [&primary, &primaryStderr] {
                             primaryStderr += QString::fromUtf8(
                                 primary.readAllStandardError());
                         });
        const QString missingPath =
            QDir(env.root.path()).absoluteFilePath(QStringLiteral("missing_file.png"));
        primary.setProgram(QStringLiteral(JANUS_APP_EXECUTABLE));
        primary.setArguments({QStringLiteral("--language=en_US"), missingPath});
        primary.setProcessEnvironment(env.buildProcessEnv());
        primary.start();
        QVERIFY(primary.waitForStarted(5000));

        QTRY_VERIFY_WITH_TIMEOUT(
            primaryStderr.contains(QStringLiteral("CLI target does not exist"))
                && primaryStderr.contains(QStringLiteral("loaded ")),
            15000);

        const CommandOutput quitCmd = runAppAndWait(
            env, {QStringLiteral("--quit"), QStringLiteral("--language=en_US")});
        QVERIFY(quitCmd.finished);
        QCOMPARE(quitCmd.exitCode, 0);
        QVERIFY(primary.waitForFinished(15000));
        QCOMPARE(primary.exitStatus(), QProcess::NormalExit);
        QCOMPARE(primary.exitCode(), 0);
    }

    void unseededConfigDefaultsCloseToTrayTrueAndRespectsExplicitFalse() {
        // 1. Fresh/unseeded config: launching JanusPic seeds ui/tray/closeToTray = true by default
        //    so closing the viewer window keeps the system tray icon & instant screenshot hotkey alive.
        {
            IsolatedLaunchEnv env;
            QVERIFY(env.init());
            const QString iniPath =
                QDir(env.configDir).absoluteFilePath(QStringLiteral("JanusPic/JanusPic.ini"));
            {
                QSettings ini(iniPath, QSettings::IniFormat);
                ini.remove(QStringLiteral("ui/tray/closeToTray"));
                ini.sync();
                QVERIFY(!ini.contains(QStringLiteral("ui/tray/closeToTray")));
            }

            QString primaryStderr;
            ProcessGuard guard;
            QProcess& primary = guard.createProcess();
            QObject::connect(&primary, &QProcess::readyReadStandardError,
                             &primary, [&primary, &primaryStderr] {
                                 primaryStderr += QString::fromUtf8(
                                     primary.readAllStandardError());
                             });
            primary.setProgram(QStringLiteral(JANUS_APP_EXECUTABLE));
            primary.setArguments({QStringLiteral("--language=en_US")});
            primary.setProcessEnvironment(env.buildProcessEnv());
            primary.start();
            QVERIFY(primary.waitForStarted(5000));
            QTRY_VERIFY_WITH_TIMEOUT(
                QFileInfo::exists(env.singleInstanceLockPath())
                    && primaryStderr.contains(QStringLiteral("loaded ")),
                15000);

            const CommandOutput quitCmd = runAppAndWait(
                env, {QStringLiteral("--quit"), QStringLiteral("--language=en_US")});
            QVERIFY(quitCmd.finished);
            QCOMPARE(quitCmd.exitCode, 0);
            QVERIFY(primary.waitForFinished(15000));

            QSettings verifyIni(iniPath, QSettings::IniFormat);
            QVERIFY(verifyIni.contains(QStringLiteral("ui/tray/closeToTray")));
            QCOMPARE(verifyIni.value(QStringLiteral("ui/tray/closeToTray")).toBool(), true);
        }

        // 2. Negative path: an explicit user preference ui/tray/closeToTray = false is respected.
        {
            IsolatedLaunchEnv env;
            QVERIFY(env.init()); // IsolatedLaunchEnv::init() explicitly writes closeToTray = false
            const QString iniPath =
                QDir(env.configDir).absoluteFilePath(QStringLiteral("JanusPic/JanusPic.ini"));

            QString primaryStderr;
            ProcessGuard guard;
            QProcess& primary = guard.createProcess();
            QObject::connect(&primary, &QProcess::readyReadStandardError,
                             &primary, [&primary, &primaryStderr] {
                                 primaryStderr += QString::fromUtf8(
                                     primary.readAllStandardError());
                             });
            primary.setProgram(QStringLiteral(JANUS_APP_EXECUTABLE));
            primary.setArguments({QStringLiteral("--language=en_US")});
            primary.setProcessEnvironment(env.buildProcessEnv());
            primary.start();
            QVERIFY(primary.waitForStarted(5000));
            QTRY_VERIFY_WITH_TIMEOUT(
                QFileInfo::exists(env.singleInstanceLockPath())
                    && primaryStderr.contains(QStringLiteral("loaded ")),
                15000);

            const CommandOutput quitCmd = runAppAndWait(
                env, {QStringLiteral("--quit"), QStringLiteral("--language=en_US")});
            QVERIFY(quitCmd.finished);
            QCOMPARE(quitCmd.exitCode, 0);
            QVERIFY(primary.waitForFinished(15000));

            QSettings verifyIni(iniPath, QSettings::IniFormat);
            QCOMPARE(verifyIni.value(QStringLiteral("ui/tray/closeToTray")).toBool(), false);
        }
    }
};

QTEST_GUILESS_MAIN(AppLauncherE2ETest)
#include "AppLauncherE2ETest.moc"
