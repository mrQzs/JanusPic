#include "UpdateInstaller.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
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
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(UpdateInstaller, UpdateInstallerTest)
#include "UpdateInstallerTest.moc"
