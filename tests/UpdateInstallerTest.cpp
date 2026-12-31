#include "UpdateInstaller.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest/QtTest>
#include <atomic>

using janus::ui::UpdateArtifact;
using janus::ui::UpdateInstaller;
using janus::ui::UpdateRelease;

namespace {
QString writeArtifact(const QDir& dir, const QByteArray& bytes) {
    const QString path = dir.absoluteFilePath(QStringLiteral("setup.exe"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) qFatal("cannot write artifact");
    file.write(bytes);
    return path;
}

UpdateRelease releaseFor(const QString& path, const QByteArray& bytes) {
    UpdateRelease release;
    release.version = QStringLiteral("9.9.8");
    release.installer.url = QUrl::fromLocalFile(path);
    release.installer.size = bytes.size();
    release.installer.sha256Hex =
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    release.installer.signature = QStringLiteral("authenticode");
    return release;
}
}  // namespace

class UpdateInstallerTest : public QObject {
    Q_OBJECT
private slots:
    void downloadsHashesAndVerifiesBeforeReady() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QByteArray bytes("fake signed installer bytes");
        const QString source = writeArtifact(QDir(dir.path()), bytes);
        UpdateInstaller installer;
        installer.setAllowLocalFilesForTest(true);
        const QThread* const guiThread = QThread::currentThread();
        std::atomic_bool verifierCalled = false;
        std::atomic_bool verifiedOffGuiThread = false;
        installer.setSignatureVerifierForTest(
            [&verifierCalled, &verifiedOffGuiThread, guiThread](
                    const QString& path, QString*) {
                verifiedOffGuiThread = QThread::currentThread() != guiThread;
                verifierCalled = QFileInfo(path).isFile();
                return verifierCalled.load();
            });
        QSignalSpy ready(&installer, &UpdateInstaller::ready);
        QSignalSpy failed(&installer, &UpdateInstaller::failed);
        installer.download(releaseFor(source, bytes));
        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(failed.count(), 0);
        QVERIFY(verifierCalled.load());
        QVERIFY(verifiedOffGuiThread.load());
        const QString result = ready.takeFirst().at(0).toString();
        QFile output(result); QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), bytes);
        output.close();
        QFile::remove(result);
    }

    void rejectsHashMismatchBeforeSignatureCheck() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QByteArray bytes("download");
        const QString source = writeArtifact(QDir(dir.path()), bytes);
        UpdateRelease release = releaseFor(source, bytes);
        release.installer.sha256Hex = QByteArray(64, '0');
        UpdateInstaller installer;
        installer.setAllowLocalFilesForTest(true);
        std::atomic_bool verifierCalled = false;
        installer.setSignatureVerifierForTest(
            [&verifierCalled](const QString&, QString*) {
                verifierCalled = true;
                return true;
            });
        QSignalSpy failed(&installer, &UpdateInstaller::failed);
        QSignalSpy ready(&installer, &UpdateInstaller::ready);
        installer.download(release);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(ready.count(), 0);
        QVERIFY(!verifierCalled.load());
    }

    void rejectsUntrustedSignature() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QByteArray bytes("unsigned download");
        const QString source = writeArtifact(QDir(dir.path()), bytes);
        UpdateInstaller installer;
        installer.setAllowLocalFilesForTest(true);
        installer.setSignatureVerifierForTest(
            [](const QString&, QString* error) {
                *error = QStringLiteral("untrusted signer");
                return false;
            });
        QSignalSpy failed(&installer, &UpdateInstaller::failed);
        QSignalSpy ready(&installer, &UpdateInstaller::ready);
        installer.download(releaseFor(source, bytes));
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.takeFirst().at(0).toString(),
                 QStringLiteral("untrusted signer"));
        QCOMPARE(ready.count(), 0);
    }

    void localArtifactRequiresExplicitTestGate() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QByteArray bytes("download");
        const QString source = writeArtifact(QDir(dir.path()), bytes);
        UpdateInstaller installer;
        QSignalSpy failed(&installer, &UpdateInstaller::failed);
        installer.download(releaseFor(source, bytes));
        QCOMPARE(failed.count(), 1);
        QVERIFY(!installer.isBusy());
    }

    void launchRequiresVersionBoundInstallerName() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QString path = writeArtifact(QDir(dir.path()), QByteArray("signed-ish"));
        QString error;
        QVERIFY(!UpdateInstaller::launchInstaller(path, &error));
        QVERIFY(error.contains(QStringLiteral("版本")));
    }

    void launchRevalidatesOffGuiThread() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QByteArray bytes("fake signed installer bytes");
        const QString source = writeArtifact(QDir(dir.path()), bytes);
        UpdateInstaller installer;
        installer.setAllowLocalFilesForTest(true);
        installer.setSignatureVerifierForTest(
            [](const QString&, QString*) { return true; });
        QSignalSpy ready(&installer, &UpdateInstaller::ready);
        QSignalSpy failed(&installer, &UpdateInstaller::failed);
        installer.download(releaseFor(source, bytes));
        QTRY_COMPARE(ready.count(), 1);
        const QString result = ready.takeFirst().at(0).toString();

        const QThread* const guiThread = QThread::currentThread();
        std::atomic_bool verifiedOffGuiThread = false;
        std::atomic_bool launcherCalled = false;
        installer.setSignatureVerifierForTest(
            [&verifiedOffGuiThread, guiThread](const QString&, QString*) {
                verifiedOffGuiThread = QThread::currentThread() != guiThread;
                QThread::msleep(150);
                return true;
            });
        installer.setProcessLauncherForTest(
            [&launcherCalled](const QString&) {
                launcherCalled = true;
                return true;
            });
        QSignalSpy launched(&installer, &UpdateInstaller::launched);
        installer.launchInstallerAsync(result);
        QVERIFY(installer.isBusy());
        QTRY_COMPARE(launched.count(), 1);
        QCOMPARE(failed.count(), 0);
        QVERIFY(verifiedOffGuiThread.load());
        QVERIFY(launcherCalled.load());
        QVERIFY(!installer.isBusy());
        QFile::remove(result);
    }

    void launchRejectsPostDownloadReplacement() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QByteArray bytes("fake signed installer bytes");
        const QString source = writeArtifact(QDir(dir.path()), bytes);
        UpdateInstaller installer;
        installer.setAllowLocalFilesForTest(true);
        installer.setSignatureVerifierForTest(
            [](const QString&, QString*) { return true; });
        QSignalSpy ready(&installer, &UpdateInstaller::ready);
        QSignalSpy failed(&installer, &UpdateInstaller::failed);
        installer.download(releaseFor(source, bytes));
        QTRY_COMPARE(ready.count(), 1);
        const QString result = ready.takeFirst().at(0).toString();

        QFile replacement(result);
        QVERIFY(replacement.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(replacement.write(QByteArray(bytes.size(), 'x')),
                 qint64(bytes.size()));
        replacement.close();

        std::atomic_bool signatureChecked = false;
        std::atomic_bool launcherCalled = false;
        installer.setSignatureVerifierForTest(
            [&signatureChecked](const QString&, QString*) {
                signatureChecked = true;
                return true;
            });
        installer.setProcessLauncherForTest(
            [&launcherCalled](const QString&) {
                launcherCalled = true;
                return true;
            });
        QSignalSpy launched(&installer, &UpdateInstaller::launched);
        installer.launchInstallerAsync(result);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(launched.count(), 0);
        QVERIFY(!signatureChecked.load());
        QVERIFY(!launcherCalled.load());
        QVERIFY(!QFileInfo::exists(result));
    }

    void silentInstallerArgumentsIncludeVerySilentDirAndConditionalRelaunch() {
        const QStringList exitArgs =
            UpdateInstaller::buildSilentInstallerArguments(QStringLiteral("D:/Apps/JanusPic"), false);
        QVERIFY(exitArgs.contains(QStringLiteral("/SP-")));
        QVERIFY(exitArgs.contains(QStringLiteral("/VERYSILENT")));
        QVERIFY(exitArgs.contains(QStringLiteral("/SUPPRESSMSGBOXES")));
        QVERIFY(exitArgs.contains(QStringLiteral("/NORESTART")));
        QVERIFY(exitArgs.contains(QStringLiteral("/CLOSEAPPLICATIONS")));
        QVERIFY(exitArgs.contains(QStringLiteral("/DIR=D:\\Apps\\JanusPic")));
        QVERIFY(!exitArgs.contains(QStringLiteral("/JANUSRELAUNCH=1")));

        const QStringList restartArgs =
            UpdateInstaller::buildSilentInstallerArguments(QStringLiteral("D:/Apps/JanusPic"), true);
        QVERIFY(restartArgs.contains(QStringLiteral("/JANUSRELAUNCH=1")));
    }

#ifdef Q_OS_WIN
    void stagesPortableZipAndAppliesTransactionalSwapAndRejectsZipSlip() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QString appDir = QDir(dir.path()).filePath(QStringLiteral("portable_app"));
        QVERIFY(QDir().mkpath(QDir(appDir).filePath(QStringLiteral("plugins"))));
        {
            QFile oldExe(QDir(appDir).filePath(QStringLiteral("JanusPic.exe")));
            QVERIFY(oldExe.open(QIODevice::WriteOnly));
            oldExe.write("OLD_EXE_1_1_0");
            QFile userIni(QDir(appDir).filePath(QStringLiteral("user_custom.ini")));
            QVERIFY(userIni.open(QIODevice::WriteOnly));
            userIni.write("KEEP_USER_DATA=1");
        }
        QVERIFY(!UpdateInstaller::isInstalledDeployment(appDir));

        // Build a real portable .zip containing wrapped folder JanusPic-9.9.8-portable-x64/...
        const QString zipBuildSrc = QDir(dir.path()).filePath(QStringLiteral("zip_src/JanusPic-9.9.8-portable-x64"));
        QVERIFY(QDir().mkpath(QDir(zipBuildSrc).filePath(QStringLiteral("plugins"))));
        const QByteArray newExeBytes("NEW_PORTABLE_EXE_9_9_8");
        {
            QFile f1(QDir(zipBuildSrc).filePath(QStringLiteral("JanusPic.exe")));
            QVERIFY(f1.open(QIODevice::WriteOnly));
            f1.write(newExeBytes);
            QFile f2(QDir(zipBuildSrc).filePath(QStringLiteral("JanusAiWorker.exe")));
            QVERIFY(f2.open(QIODevice::WriteOnly));
            f2.write("NEW_WORKER_9_9_8");
            QFile f3(QDir(zipBuildSrc).filePath(QStringLiteral("plugins/core_plugin.dll")));
            QVERIFY(f3.open(QIODevice::WriteOnly));
            f3.write("NEW_PLUGIN_9_9_8");
        }
        const QString validZipPath = QDir(dir.path()).filePath(QStringLiteral("valid_portable.zip"));
        QCOMPARE(QProcess::execute(
                     QStringLiteral("powershell.exe"),
                     {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                      QStringLiteral("-Command"),
                      QStringLiteral("Compress-Archive -LiteralPath '%1' -DestinationPath '%2' -Force")
                          .arg(QDir::toNativeSeparators(zipBuildSrc),
                               QDir::toNativeSeparators(validZipPath))}),
                 0);
        QFile zipFile(validZipPath);
        QVERIFY(zipFile.open(QIODevice::ReadOnly));
        const QByteArray zipBytes = zipFile.readAll();
        zipFile.close();

        UpdateRelease rel;
        rel.version = QStringLiteral("9.9.8");
        rel.portable.url = QUrl::fromLocalFile(validZipPath);
        rel.portable.size = zipBytes.size();
        rel.portable.sha256Hex =
            QCryptographicHash::hash(zipBytes, QCryptographicHash::Sha256).toHex();
        rel.portable.signature = QStringLiteral("cms-detached");
        QVERIFY(UpdateInstaller::hasUsableSeamlessArtifact(rel, appDir));

        UpdateInstaller installer;
        installer.setAllowLocalFilesForTest(true);
        installer.setPortableVerifierForTest([](const QString& exePath, QString*) {
            return QFileInfo(exePath).isFile();
        });
        QSignalSpy stagedSpy(&installer, &UpdateInstaller::stagedReady);
        QSignalSpy failedSpy(&installer, &UpdateInstaller::failed);
        installer.stageForAppDirectory(rel, appDir);
        QTRY_COMPARE_WITH_TIMEOUT(stagedSpy.count(), 1, 15000);
        QCOMPARE(failedSpy.count(), 0);

        const auto plan = qvariant_cast<janus::ui::StagedSeamlessUpdate>(stagedSpy.takeFirst().at(0));
        QVERIFY(plan.isValid());
        QCOMPARE(plan.kind, janus::ui::StagedSeamlessUpdate::Kind::PortableDirectorySwap);
        QCOMPARE(plan.expectedSha256,
                 QCryptographicHash::hash(newExeBytes, QCryptographicHash::Sha256).toHex().toLower());

        // Apply the real synchronous directory swap script and verify upgrade + user data preservation!
        QString swapErr;
        QVERIFY2(UpdateInstaller::applyPortableDirectorySwapSync(plan.payloadPath, appDir, &swapErr),
                 qPrintable(swapErr));
        {
            QFile upgradedExe(QDir(appDir).filePath(QStringLiteral("JanusPic.exe")));
            QVERIFY(upgradedExe.open(QIODevice::ReadOnly));
            QCOMPARE(upgradedExe.readAll(), newExeBytes);

            QFile keptIni(QDir(appDir).filePath(QStringLiteral("user_custom.ini")));
            QVERIFY(keptIni.open(QIODevice::ReadOnly));
            QCOMPARE(keptIni.readAll(), QByteArray("KEEP_USER_DATA=1"));

            QVERIFY(QFileInfo::exists(QDir(appDir).filePath(QStringLiteral("plugins/core_plugin.dll"))));
        }

        // Negative 1: Malicious Zip-Slip archive ("../escaped_evil.dll") MUST fail closed!
        const QString slipZipPath = QDir(dir.path()).filePath(QStringLiteral("zipslip.zip"));
        QCOMPARE(QProcess::execute(
                     QStringLiteral("powershell.exe"),
                     {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                      QStringLiteral("-Command"),
                      QStringLiteral(
                          "Add-Type -AssemblyName System.IO.Compression.FileSystem;"
                          "$fs = [IO.File]::Open('%1', [IO.FileMode]::Create);"
                          "$za = New-Object System.IO.Compression.ZipArchive($fs, [IO.Compression.ZipArchiveMode]::Create);"
                          "$e = $za.CreateEntry('../escaped_evil.dll');"
                          "$sw = New-Object IO.StreamWriter($e.Open()); $sw.Write('evil'); $sw.Dispose();"
                          "$za.Dispose(); $fs.Dispose()")
                          .arg(QDir::toNativeSeparators(slipZipPath))}),
                 0);
        QFile slipFile(slipZipPath);
        QVERIFY(slipFile.open(QIODevice::ReadOnly));
        const QByteArray slipBytes = slipFile.readAll();
        slipFile.close();

        UpdateRelease slipRel;
        slipRel.version = QStringLiteral("9.9.9");
        slipRel.portable.url = QUrl::fromLocalFile(slipZipPath);
        slipRel.portable.size = slipBytes.size();
        slipRel.portable.sha256Hex =
            QCryptographicHash::hash(slipBytes, QCryptographicHash::Sha256).toHex();
        slipRel.portable.signature = QStringLiteral("cms-detached");

        UpdateInstaller slipInstaller;
        slipInstaller.setAllowLocalFilesForTest(true);
        slipInstaller.setPortableVerifierForTest([](const QString&, QString*) { return true; });
        QSignalSpy slipStaged(&slipInstaller, &UpdateInstaller::stagedReady);
        QSignalSpy slipFailed(&slipInstaller, &UpdateInstaller::failed);
        slipInstaller.stageForAppDirectory(slipRel, appDir);
        QTRY_COMPARE_WITH_TIMEOUT(slipFailed.count(), 1, 15000);
        QCOMPARE(slipStaged.count(), 0);

        // Negative 2: Post-stage tampering of staged JanusPic.exe MUST be caught by executeSeamlessExitPlan!
        const QString fakeStaged = QDir(dir.path()).filePath(QStringLiteral("tampered_staged"));
        QVERIFY(QDir().mkpath(fakeStaged));
        {
            QFile tf(QDir(fakeStaged).filePath(QStringLiteral("JanusPic.exe")));
            QVERIFY(tf.open(QIODevice::WriteOnly));
            tf.write(QByteArray(newExeBytes.size(), 'X')); // same size, wrong SHA-256!
        }
        janus::ui::StagedSeamlessUpdate tamperedPlan = plan;
        tamperedPlan.payloadPath = fakeStaged;
        bool swapInvoked = false;
        QString tamperErr;
        QVERIFY(!UpdateInstaller::executeSeamlessExitPlan(
            tamperedPlan, 0, &tamperErr,
            [](const QString&, QString*) { return true; },
            [&swapInvoked](const janus::ui::StagedSeamlessUpdate&, qint64) {
                swapInvoked = true;
                return true;
            }));
        QVERIFY(!swapInvoked);
        QVERIFY(!QFileInfo::exists(fakeStaged));
    }
#endif

#ifdef Q_OS_MACOS
    void stagesMacAppBundleZipAppliesAtomicSwapAndRejectsSymlinkEscape() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QString installParent = QDir(dir.path()).filePath(QStringLiteral("Apps"));
        const QString liveApp = QDir(installParent).filePath(QStringLiteral("JanusPic.app"));
        const QString liveMacOsDir = QDir(liveApp).filePath(QStringLiteral("Contents/MacOS"));
        QVERIFY(QDir().mkpath(liveMacOsDir));
        {
            QFile oldBin(QDir(liveMacOsDir).filePath(QStringLiteral("JanusPic")));
            QVERIFY(oldBin.open(QIODevice::WriteOnly));
            oldBin.write("OLD_MAC_BIN_1_1_0");
            oldBin.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
            QFile oldPlist(QDir(liveApp).filePath(QStringLiteral("Contents/Info.plist")));
            QVERIFY(oldPlist.open(QIODevice::WriteOnly));
            oldPlist.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
                           "<plist version=\"1.0\"><dict>"
                           "<key>CFBundleIdentifier</key><string>com.janus.JanusPic</string>"
                           "<key>CFBundleShortVersionString</key><string>1.1.0</string>"
                           "</dict></plist>");
        }

        // Build a real macOS .app.zip via /usr/bin/ditto including an internal relative symlink
        // (Contents/PlugIns/plugins -> ../Resources/plugins) just like scripts/bundle-macos-app.py!
        const QString srcRoot = QDir(dir.path()).filePath(QStringLiteral("build_bundle"));
        const QString srcApp = QDir(srcRoot).filePath(QStringLiteral("JanusPic.app"));
        QVERIFY(QDir().mkpath(QDir(srcApp).filePath(QStringLiteral("Contents/MacOS"))));
        QVERIFY(QDir().mkpath(QDir(srcApp).filePath(QStringLiteral("Contents/PlugIns"))));
        QVERIFY(QDir().mkpath(QDir(srcApp).filePath(QStringLiteral("Contents/Resources/plugins/com.janus.core"))));
        const QByteArray newBinBytes("NEW_MAC_BIN_1_2_0_PAYLOAD");
        {
            QFile fBin(QDir(srcApp).filePath(QStringLiteral("Contents/MacOS/JanusPic")));
            QVERIFY(fBin.open(QIODevice::WriteOnly));
            fBin.write(newBinBytes);
            fBin.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

            QFile fPlist(QDir(srcApp).filePath(QStringLiteral("Contents/Info.plist")));
            QVERIFY(fPlist.open(QIODevice::WriteOnly));
            fPlist.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
                         "<plist version=\"1.0\"><dict>"
                         "<key>CFBundleIdentifier</key><string>com.janus.JanusPic</string>"
                         "<key>CFBundleShortVersionString</key><string>9.9.8</string>"
                         "</dict></plist>");

            QFile fPlug(QDir(srcApp).filePath(
                QStringLiteral("Contents/Resources/plugins/com.janus.core/libcore.dylib")));
            QVERIFY(fPlug.open(QIODevice::WriteOnly));
            fPlug.write("MAC_PLUGIN_9_9_8");
        }
        QCOMPARE(QProcess::execute(
                     QStringLiteral("/bin/ln"),
                     {QStringLiteral("-s"), QStringLiteral("../Resources/plugins"),
                      QDir(srcApp).filePath(QStringLiteral("Contents/PlugIns/plugins"))}),
                 0);

        const QString validAppZip = QDir(dir.path()).filePath(QStringLiteral("JanusPic-9.9.8-darwin.app.zip"));
        QCOMPARE(QProcess::execute(
                     QStringLiteral("/usr/bin/ditto"),
                     {QStringLiteral("-c"), QStringLiteral("-k"),
                      QStringLiteral("--sequesterRsrc"), QStringLiteral("--keepParent"),
                      srcApp, validAppZip}),
                 0);
        QFile zf(validAppZip);
        QVERIFY(zf.open(QIODevice::ReadOnly));
        const QByteArray zipBytes = zf.readAll();
        zf.close();

        UpdateRelease rel;
        rel.version = QStringLiteral("9.9.8");
#if defined(Q_PROCESSOR_ARM_64)
        UpdateArtifact& macSlot = rel.darwinArm64App;
#else
        UpdateArtifact& macSlot = rel.darwinX64App;
#endif
        macSlot.url = QUrl::fromLocalFile(validAppZip);
        macSlot.size = zipBytes.size();
        macSlot.sha256Hex = QCryptographicHash::hash(zipBytes, QCryptographicHash::Sha256).toHex();
        macSlot.signature = QStringLiteral("codesign");

        // Passing Contents/MacOS (QCoreApplication::applicationDirPath() runtime form) must resolve to JanusPic.app!
        QVERIFY(UpdateInstaller::hasUsableSeamlessArtifact(rel, liveMacOsDir));

        UpdateInstaller installer;
        installer.setAllowLocalFilesForTest(true);
        installer.setPortableVerifierForTest([](const QString& exePath, QString*) {
            return QFileInfo(exePath).isFile();
        });
        QSignalSpy stagedSpy(&installer, &UpdateInstaller::stagedReady);
        QSignalSpy failedSpy(&installer, &UpdateInstaller::failed);
        installer.stageForAppDirectory(rel, liveMacOsDir);
        QTRY_COMPARE_WITH_TIMEOUT(stagedSpy.count(), 1, 15000);
        QCOMPARE(failedSpy.count(), 0);

        const auto plan = qvariant_cast<janus::ui::StagedSeamlessUpdate>(stagedSpy.takeFirst().at(0));
        QVERIFY(plan.isValid());
        QCOMPARE(plan.targetAppDir, QFileInfo(liveApp).absoluteFilePath());
        QVERIFY(plan.payloadPath.endsWith(QStringLiteral("JanusPic.app")));
        QCOMPARE(plan.expectedSha256,
                 QCryptographicHash::hash(newBinBytes, QCryptographicHash::Sha256).toHex().toLower());

        QString swapErr;
        QVERIFY2(UpdateInstaller::applyPortableDirectorySwapSync(plan.payloadPath, liveMacOsDir, &swapErr),
                 qPrintable(swapErr));
        {
            QFile upgradedBin(QDir(liveApp).filePath(QStringLiteral("Contents/MacOS/JanusPic")));
            QVERIFY(upgradedBin.open(QIODevice::ReadOnly));
            QCOMPARE(upgradedBin.readAll(), newBinBytes);
            QVERIFY(QFileInfo(QDir(liveApp).filePath(QStringLiteral("Contents/PlugIns/plugins"))).isSymLink());
            QVERIFY(QFileInfo::exists(QDir(liveApp).filePath(
                QStringLiteral("Contents/PlugIns/plugins/com.janus.core/libcore.dylib"))));
        }

        // Negative: Symlink inside .app escaping outside JanusPic.app (../../../../etc/hosts) MUST fail closed!
        const QString evilRoot = QDir(dir.path()).filePath(QStringLiteral("evil_bundle"));
        const QString evilApp = QDir(evilRoot).filePath(QStringLiteral("JanusPic.app"));
        QVERIFY(QDir().mkpath(QDir(evilApp).filePath(QStringLiteral("Contents/MacOS"))));
        {
            QFile eb(QDir(evilApp).filePath(QStringLiteral("Contents/MacOS/JanusPic")));
            QVERIFY(eb.open(QIODevice::WriteOnly));
            eb.write("EVIL_BIN");
        }
        QCOMPARE(QProcess::execute(
                     QStringLiteral("/bin/ln"),
                     {QStringLiteral("-s"), QStringLiteral("../../../../etc/hosts"),
                      QDir(evilApp).filePath(QStringLiteral("Contents/escape_link"))}),
                 0);
        const QString evilZip = QDir(dir.path()).filePath(QStringLiteral("evil.app.zip"));
        QCOMPARE(QProcess::execute(
                     QStringLiteral("/usr/bin/ditto"),
                     {QStringLiteral("-c"), QStringLiteral("-k"), QStringLiteral("--keepParent"),
                      evilApp, evilZip}),
                 0);
        QFile ezf(evilZip);
        QVERIFY(ezf.open(QIODevice::ReadOnly));
        const QByteArray evilBytes = ezf.readAll();
        ezf.close();

        UpdateRelease evilRel;
        evilRel.version = QStringLiteral("9.9.9");
#if defined(Q_PROCESSOR_ARM_64)
        UpdateArtifact& evilSlot = evilRel.darwinArm64App;
#else
        UpdateArtifact& evilSlot = evilRel.darwinX64App;
#endif
        evilSlot.url = QUrl::fromLocalFile(evilZip);
        evilSlot.size = evilBytes.size();
        evilSlot.sha256Hex = QCryptographicHash::hash(evilBytes, QCryptographicHash::Sha256).toHex();
        evilSlot.signature = QStringLiteral("codesign");

        UpdateInstaller evilInstaller;
        evilInstaller.setAllowLocalFilesForTest(true);
        evilInstaller.setPortableVerifierForTest([](const QString&, QString*) { return true; });
        QSignalSpy evilStaged(&evilInstaller, &UpdateInstaller::stagedReady);
        QSignalSpy evilFailed(&evilInstaller, &UpdateInstaller::failed);
        evilInstaller.stageForAppDirectory(evilRel, liveMacOsDir);
        QTRY_COMPARE_WITH_TIMEOUT(evilFailed.count(), 1, 15000);
        QCOMPARE(evilStaged.count(), 0);
    }
#endif
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(UpdateInstaller, UpdateInstallerTest)
#include "UpdateInstallerTest.moc"
