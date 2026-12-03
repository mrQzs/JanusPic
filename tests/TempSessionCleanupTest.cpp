#include "janus/base/TempSessionCleanup.h"
#include "janus/base/Logger.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <optional>
#include <vector>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {

bool writeFile(const QString& path, const QByteArray& data = QByteArrayLiteral("data")) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    const qint64 written = f.write(data);
    f.close();
    return written == data.size();
}

struct RecordingLogger final : public janus::base::ILogger {
    struct Entry {
        Level level;
        QString category;
        QString message;
    };
    std::vector<Entry> entries;
    void log(Level level, const QString& category, const QString& message) override {
        entries.push_back({level, category, message});
    }
};

}  // namespace

class TempSessionCleanupTest : public QObject {
    Q_OBJECT
private slots:
    void cleansStartupLeftoversAndOnCleanExit();
    void doesNotCleanWhilePeerInstanceActive();
    void reclaimsStaleLockFromDeadPid();
    void skipsLockedFilesAndRemovesReadOnlyFiles();
    void removesReadOnlySubdirectoryWithReadOnlyFile();
    void doesNotFollowJunctions();
};

void TempSessionCleanupTest::cleansStartupLeftoversAndOnCleanExit() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path();

    QVERIFY(writeFile(root + QStringLiteral("/screenshots/old1.png")));
    QVERIFY(writeFile(root + QStringLiteral("/screenshots/nested/old2.png")));
    QVERIFY(writeFile(root + QStringLiteral("/downloaded/old3.jpg")));
    QVERIFY(writeFile(root + QStringLiteral("/clipboard/keep_clip.png")));
    QVERIFY(writeFile(root + QStringLiteral("/browse/keep_archive.jpg")));

    RecordingLogger logger;
    {
        janus::base::TempSessionCleanup cleanup(root, &logger);
        QVERIFY(cleanup.lockAcquired());
        QCOMPARE(cleanup.startupStats().removedFiles, 3);
        QCOMPARE(cleanup.startupStats().skippedFiles, 0);

        QVERIFY(!QFileInfo::exists(root + QStringLiteral("/screenshots/old1.png")));
        QVERIFY(!QFileInfo::exists(root + QStringLiteral("/screenshots/nested/old2.png")));
        QVERIFY(!QFileInfo::exists(root + QStringLiteral("/downloaded/old3.jpg")));
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/clipboard/keep_clip.png")));
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/browse/keep_archive.jpg")));

        // Files created during the session are cleaned on clean exit.
        QVERIFY(writeFile(root + QStringLiteral("/screenshots/session.png")));
        QVERIFY(writeFile(root + QStringLiteral("/downloaded/session.webp")));
    }

    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/screenshots/session.png")));
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/downloaded/session.webp")));
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/clipboard/keep_clip.png")));
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/browse/keep_archive.jpg")));
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/.locks")));
}

void TempSessionCleanupTest::doesNotCleanWhilePeerInstanceActive() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path();

    std::optional<janus::base::TempSessionCleanup> c1(std::in_place, root);
    QVERIFY(c1->lockAcquired());

    const QString shot = root + QStringLiteral("/screenshots/active.png");
    const QString dl = root + QStringLiteral("/downloaded/active.jpg");
    QVERIFY(writeFile(shot));
    QVERIFY(writeFile(dl));

    std::optional<janus::base::TempSessionCleanup> c2(std::in_place, root);
    QVERIFY(c2->lockAcquired());
    QCOMPARE(c2->startupStats().removedFiles, 0);
    QVERIFY(QFileInfo::exists(shot));
    QVERIFY(QFileInfo::exists(dl));

    // Destroying c1 while c2 is active must preserve files.
    c1.reset();
    QVERIFY(QFileInfo::exists(shot));
    QVERIFY(QFileInfo::exists(dl));

    // Destroying the last active instance c2 cleans them up.
    c2.reset();
    QVERIFY(!QFileInfo::exists(shot));
    QVERIFY(!QFileInfo::exists(dl));
}

void TempSessionCleanupTest::reclaimsStaleLockFromDeadPid() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path();

    // Capture authentic QLockFile format lines 2..N from a temporary lock, then
    // write a lock with a non-existent PID so QLockFile treats it as stale.
    QByteArray liveFormat;
    {
        janus::base::TempSessionCleanup probe(root);
        QVERIFY(probe.lockAcquired());
        QFile f(probe.lockPath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        liveFormat = f.readAll();
        f.close();
    }
    const int firstNl = liveFormat.indexOf('\n');
    QVERIFY(firstNl > 0);
    const QByteArray stalePayload = QByteArrayLiteral("99999999") + liveFormat.mid(firstNl);

    const QString staleLockPath = root + QStringLiteral("/.locks/inst-deadpid.lock");
    QVERIFY(writeFile(staleLockPath, stalePayload));
    const QString leftover = root + QStringLiteral("/screenshots/stale_leftover.png");
    QVERIFY(writeFile(leftover));

    {
        janus::base::TempSessionCleanup cleanup(root);
        QVERIFY(cleanup.lockAcquired());
        QVERIFY(!QFileInfo::exists(staleLockPath));
        QVERIFY(!QFileInfo::exists(leftover));
        QCOMPARE(cleanup.startupStats().removedFiles, 1);
    }
}

void TempSessionCleanupTest::skipsLockedFilesAndRemovesReadOnlyFiles() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path();

    const QString readOnlyFile = root + QStringLiteral("/screenshots/readonly.png");
    const QString unlockedFile = root + QStringLiteral("/screenshots/unlocked.png");
    const QString lockedFile = root + QStringLiteral("/downloaded/in_use.png");
    QVERIFY(writeFile(readOnlyFile));
    QVERIFY(writeFile(unlockedFile));
    QVERIFY(writeFile(lockedFile));

    QVERIFY(QFile::setPermissions(readOnlyFile,
                                  QFileDevice::ReadOwner | QFileDevice::ReadUser));

#ifdef Q_OS_WIN
    const std::wstring lockedWide = QDir::toNativeSeparators(lockedFile).toStdWString();
    HANDLE h = CreateFileW(lockedWide.c_str(), GENERIC_WRITE, 0, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    QVERIFY(h != INVALID_HANDLE_VALUE);
#endif

    RecordingLogger logger;
    janus::base::TempCleanupStats exitStats;
    {
        janus::base::TempSessionCleanup cleanup(root, &logger);
        QVERIFY(cleanup.lockAcquired());
        QVERIFY(!QFileInfo::exists(readOnlyFile));
        QVERIFY(!QFileInfo::exists(unlockedFile));
#ifdef Q_OS_WIN
        QVERIFY(QFileInfo::exists(lockedFile));
        QCOMPARE(cleanup.startupStats().removedFiles, 2);
        QCOMPARE(cleanup.startupStats().skippedFiles, 1);
#endif
        exitStats = cleanup.cleanupOnExit();
    }

#ifdef Q_OS_WIN
    QCOMPARE(exitStats.skippedFiles, 1);
    CloseHandle(h);
    QVERIFY(QFile::remove(lockedFile));
#endif
}

void TempSessionCleanupTest::removesReadOnlySubdirectoryWithReadOnlyFile() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path();

    const QString roDir = root + QStringLiteral("/screenshots/ro_dir");
    const QString insideFile = roDir + QStringLiteral("/inside.txt");
    QVERIFY(writeFile(insideFile, QByteArrayLiteral("readonly nested")));
    QVERIFY(QFile::setPermissions(insideFile,
                                  QFileDevice::ReadOwner | QFileDevice::ReadUser));

#ifdef Q_OS_WIN
    const std::wstring nativeFile = QDir::toNativeSeparators(insideFile).toStdWString();
    const DWORD fileAttrs = GetFileAttributesW(nativeFile.c_str());
    QVERIFY(fileAttrs != INVALID_FILE_ATTRIBUTES);
    QVERIFY(SetFileAttributesW(nativeFile.c_str(), fileAttrs | FILE_ATTRIBUTE_READONLY));

    const std::wstring nativeDir = QDir::toNativeSeparators(roDir).toStdWString();
    const DWORD dirAttrs = GetFileAttributesW(nativeDir.c_str());
    QVERIFY(dirAttrs != INVALID_FILE_ATTRIBUTES);
    QVERIFY(SetFileAttributesW(nativeDir.c_str(), dirAttrs | FILE_ATTRIBUTE_READONLY));
    QVERIFY((GetFileAttributesW(nativeDir.c_str()) & FILE_ATTRIBUTE_READONLY) != 0);
#else
    QVERIFY(QFile::setPermissions(roDir,
                                  QFileDevice::ReadOwner | QFileDevice::ExeOwner
                                      | QFileDevice::ReadUser | QFileDevice::ExeUser));
#endif

    RecordingLogger logger;
    {
        janus::base::TempSessionCleanup cleanup(root, &logger);
        QVERIFY(cleanup.lockAcquired());
        QCOMPARE(cleanup.startupStats().removedFiles, 1);
        QCOMPARE(cleanup.startupStats().removedDirs, 1);
        QCOMPARE(cleanup.startupStats().skippedFiles, 0);
    }

    QVERIFY(!QFileInfo::exists(insideFile));
    QVERIFY(!QFileInfo::exists(roDir));
}

void TempSessionCleanupTest::doesNotFollowJunctions() {
    QTemporaryDir tmp;
    QTemporaryDir externalTarget;
    QVERIFY(tmp.isValid());
    QVERIFY(externalTarget.isValid());

    const QString root = tmp.path();
    const QString keepOutside = externalTarget.path() + QStringLiteral("/keep.txt");
    QVERIFY(writeFile(keepOutside, QByteArrayLiteral("do not delete")));

    const QString shotsDir = root + QStringLiteral("/screenshots");
    QVERIFY(QDir().mkpath(shotsDir));
    const QString junctionPath = shotsDir + QStringLiteral("/junction_dir");

#ifdef Q_OS_WIN
    QProcess proc;
    proc.start(QStringLiteral("cmd.exe"),
               {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"),
                QDir::toNativeSeparators(junctionPath),
                QDir::toNativeSeparators(externalTarget.path())});
    QVERIFY(proc.waitForFinished(5000));
    if (proc.exitCode() != 0) {
        QSKIP("NTFS junction creation unavailable in current environment");
    }
    QVERIFY(QFileInfo(junctionPath).isJunction());
#else
    if (!QFile::link(externalTarget.path(), junctionPath)) {
        QSKIP("Symlink creation unavailable");
    }
#endif

    {
        janus::base::TempSessionCleanup cleanup(root);
        QVERIFY(cleanup.lockAcquired());
    }
    QVERIFY(QFileInfo::exists(keepOutside));
#ifdef Q_OS_WIN
    // Clean up junction cleanly without removing target contents.
    RemoveDirectoryW(QDir::toNativeSeparators(junctionPath).toStdWString().c_str());
#endif
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(TempSessionCleanup, TempSessionCleanupTest)
#include "TempSessionCleanupTest.moc"
