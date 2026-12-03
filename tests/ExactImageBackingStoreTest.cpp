#include "janus/core/ExactImageBackingStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QUuid>
#include <atomic>
#include <barrier>
#include <cstring>
#include <filesystem>
#include <future>
#include <limits>
#include <thread>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using Backing = janus::core::ExactImageBacking;
using Store = janus::core::ExactImageBackingStore;
using Error = Backing::Error;

namespace {
QImage sourceImage(int width = 257, int height = 101) {
    QImage image(width, height, QImage::Format_RGBA64);
    image.fill(QColor::fromRgba64(49123, 12345, 57213, 27413));
    image.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    image.setText(QStringLiteral("meaning"), QStringLiteral("original precision ✓"));
    image.setDevicePixelRatio(1.5);
    return image;
}
Store::Options policy(const QString& root, qint64 maximum = 64 * 1024 * 1024) {
    Store::Options result;
    result.rootDirectory = root; result.maximumBytes = maximum; result.minimumFreeBytes = 0;
    return result;
}
Backing::CreateOptions use(const std::shared_ptr<Store>& store) {
    Backing::CreateOptions result; result.store = store; return result;
}
qint64 fileBytes(const QImage& image) {
    QTemporaryDir directory;
    Backing::CreateOptions options; options.directory = directory.path();
    const auto created = Backing::create(image, options);
    return created.succeeded() ? created.backing->storedBytes() : -1;
}
bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
QStringList pixelFiles(const QString& directory) {
    return QDir(directory).entryList({QStringLiteral("janus-exact-*")}, QDir::Files);
}
// A real process lock is essential: killing this helper leaves a genuine
// abandoned session instead of faking Qt's platform-dependent lock contents.
int child(const QString& root) {
    auto store = Store::create(policy(root));
    if (!store.succeeded()) return 2;
    auto created = Backing::create(sourceImage(), use(store.store));
    if (!created.succeeded()) return 3;
    QFile output;
    if (!output.open(stdout, QIODevice::WriteOnly)) return 4;
    output.write(store.store->sessionDirectory().toUtf8() + '\n'); output.flush();
    while (true) QThread::msleep(100);
}
QString startChild(QProcess& process, const QString& root) {
    QStringList childArgs;
#ifdef JANUS_SUITE_BUILD
    childArgs << QStringLiteral("--suite") << QStringLiteral("ExactImageBackingStore");
#endif
    childArgs << QStringLiteral("--store-child") << root;
    process.start(QCoreApplication::applicationFilePath(), childArgs);
    if (!process.waitForStarted(5000)) return {};
    QElapsedTimer timer; timer.start();
    while (!process.canReadLine() && timer.elapsed() < 5000) process.waitForReadyRead(100);
    return QString::fromUtf8(process.readLine()).trimmed();
}
struct ProcessGuard {
    QProcess process;
    ~ProcessGuard() { if (process.state() != QProcess::NotRunning) { process.kill(); process.waitForFinished(5000); } }
};
struct LinkGuard {
    QString path;
    ~LinkGuard() { if (!path.isEmpty()) QDir().rmdir(path); }
};
} // namespace

class ExactImageBackingStoreTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void defaultStoreIsSharedAndSeparateFromSystemTemp() {
        const auto first = Store::defaultStore();
        const auto second = Store::defaultStore();
        QVERIFY2(first.succeeded(), qPrintable(first.message));
        QCOMPARE(first.store, second.store);
        QCOMPARE(first.store->statistics().maximumBytes, qint64(4ll * 1024 * 1024 * 1024));
        QVERIFY(first.store->rootDirectory().endsWith(QStringLiteral("/JanusPic/exact-images-v1")));
        auto created = Backing::create(sourceImage());
        QVERIFY(created.succeeded());
        QCOMPARE(QFileInfo(created.backing->filePath()).absolutePath(), first.store->sessionDirectory());
        QCOMPARE(first.store->statistics().reservedBytes, created.backing->storedBytes());
        created.backing.reset();
        QCOMPARE(first.store->statistics().reservedBytes, qint64(0));
    }
    void leasesKeepFileDirectoryAndLockUntilLastReader() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        auto createdStore = Store::create(policy(directory.path())); QVERIFY(createdStore.succeeded());
        const QString session = createdStore.store->sessionDirectory();
        const QImage image = sourceImage();
        auto created = Backing::create(image, use(createdStore.store)); QVERIFY(created.succeeded());
        const QString file = created.backing->filePath();
        auto reader = created.backing->openReader(); QVERIFY(reader.succeeded());
        auto alias = created.backing;
        created.backing.reset(); createdStore.store.reset(); alias.reset();
        QVERIFY(QFileInfo::exists(file));
        QLockFile contender(QDir(session).filePath(QStringLiteral("session.lock")));
        contender.setStaleLockTime(0); QVERIFY(!contender.tryLock(0));
        const auto roi = reader.reader->readRegion({3, 7, 17, 13}); QVERIFY(roi.succeeded());
        QCOMPARE(roi.image.pixelColor(0, 0), image.pixelColor(3, 7));
        reader.reader.reset();
        QVERIFY(!QFileInfo::exists(file));
        QVERIFY(!QFileInfo::exists(session));
        QVERIFY(QFileInfo::exists(directory.path()));
    }
    void byteQuotaIncludesMetadataAndReaderLeases() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const QImage image = sourceImage(); const auto bytes = fileBytes(image); QVERIFY(bytes > image.sizeInBytes());
        auto store = Store::create(policy(directory.path(), bytes)); QVERIFY(store.succeeded());
        const auto key = image.cacheKey(); const auto* bits = image.constBits();
        auto created = Backing::create(image, use(store.store)); QVERIFY(created.succeeded());
        QCOMPARE(store.store->statistics().reservedBytes, bytes);
        auto reader = created.backing->openReader(); QVERIFY(reader.succeeded());
        created.backing.reset();
        QCOMPARE(Backing::create(image, use(store.store)).error, Error::LimitExceeded);
        QCOMPARE(image.cacheKey(), key); QCOMPARE(image.constBits(), bits);
        reader.reader.reset();
        QCOMPARE(store.store->statistics().reservedBytes, qint64(0));
        QVERIFY(Backing::create(image, use(store.store)).succeeded());
        auto small = Store::create(policy(directory.filePath(QStringLiteral("smaller")), bytes - 1));
        QVERIFY(small.succeeded());
        QCOMPARE(Backing::create(image, use(small.store)).error, Error::LimitExceeded);
        QVERIFY(pixelFiles(small.store->sessionDirectory()).isEmpty());
        QCOMPARE(small.store->statistics().reservedBytes, qint64(0));
    }
    void concurrentAdmissionsCannotOversubscribe() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const QImage image = sourceImage(513, 511); const auto bytes = fileBytes(image); QVERIFY(bytes > 0);
        auto store = Store::create(policy(directory.path(), 2 * bytes)); QVERIFY(store.succeeded());
        constexpr int workers = 8;
        std::barrier start(workers);
        std::vector<std::future<Backing::CreateResult>> futures;
        for (int i = 0; i < workers; ++i) futures.push_back(std::async(std::launch::async, [&] {
            start.arrive_and_wait(); return Backing::create(image, use(store.store));
        }));
        std::vector<Backing::CreateResult> results;
        int successes = 0;
        for (auto& future : futures) {
            results.push_back(future.get());
            if (results.back().succeeded()) ++successes;
            else QCOMPARE(results.back().error, Error::LimitExceeded);
        }
        QCOMPARE(successes, 2);
        QCOMPARE(store.store->statistics().reservedBytes, 2 * bytes);
        QCOMPARE(pixelFiles(store.store->sessionDirectory()).size(), 2);
        results.clear();
        QCOMPARE(store.store->statistics().reservedBytes, qint64(0));
        QVERIFY(pixelFiles(store.store->sessionDirectory()).isEmpty());
    }
    void customDirectoryBypassesManagedPolicyAndCleanup() {
        QTemporaryDir directory; QTemporaryDir managed;
        QVERIFY(directory.isValid()); QVERIFY(managed.isValid());
        auto store = Store::create(policy(managed.path(), 1)); QVERIFY(store.succeeded());
        const QString sentinel = directory.filePath(QStringLiteral("janus-exact-ABCDEF"));
        QVERIFY(writeFile(sentinel, "not owned"));
        Backing::CreateOptions options = use(store.store); options.directory = directory.path();
        auto created = Backing::create(sourceImage(), options); QVERIFY(created.succeeded());
        QCOMPARE(QFileInfo(created.backing->filePath()).absolutePath(), directory.path());
        QCOMPARE(store.store->statistics().reservedBytes, qint64(0));
        created.backing.reset();
        QVERIFY(QFileInfo::exists(sentinel));
        QVERIFY(pixelFiles(store.store->sessionDirectory()).isEmpty());
    }
    void invalidPolicyAndFreeSpaceRejectionLeaveCallerUntouched() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        auto options = policy(directory.path(), 0);
        QCOMPARE(Store::create(options).error, Error::InvalidInput);
        options.maximumBytes = 1024; options.minimumFreeBytes = -1;
        QCOMPARE(Store::create(options).error, Error::InvalidInput);
        options.minimumFreeBytes = std::numeric_limits<qint64>::max();
        QCOMPARE(Store::create(options).error, Error::InvalidInput);
        options = policy(directory.path()); options.minimumFreeBytes = std::numeric_limits<qint64>::max() - options.maximumBytes;
        auto store = Store::create(options); QVERIFY(store.succeeded());
        const QImage image = sourceImage(); const auto key = image.cacheKey();
        QCOMPARE(Backing::create(image, use(store.store)).error, Error::LimitExceeded);
        QCOMPARE(image.cacheKey(), key);
        QCOMPARE(store.store->statistics().reservedBytes, qint64(0));
        QVERIFY(pixelFiles(store.store->sessionDirectory()).isEmpty());
        const QString blocked = directory.filePath(QStringLiteral("file")); QVERIFY(writeFile(blocked, "keep"));
        QCOMPARE(Store::create(policy(blocked)).error, Error::Io);
        QFile file(blocked); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("keep"));
    }
    void cancellationCleansPartialFileAndReservation() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        auto store = Store::create(policy(directory.path(), 128ll * 1024 * 1024)); QVERIFY(store.succeeded());
        const QImage image = sourceImage(4096, 2048); const auto key = image.cacheKey(); const auto* bits = image.constBits();
        std::atomic_bool cancel{true};
        QCOMPARE(Store::create(policy(directory.path()), &cancel).error, Error::Canceled);
        QCOMPARE(Backing::create(image, use(store.store), &cancel).error, Error::Canceled);
        cancel = false;
        auto future = std::async(std::launch::async, [&] { return Backing::create(image, use(store.store), &cancel); });
        QElapsedTimer timer; timer.start();
        while (pixelFiles(store.store->sessionDirectory()).isEmpty() && timer.elapsed() < 5000
               && future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            QThread::msleep(1);
        const bool observed = !pixelFiles(store.store->sessionDirectory()).isEmpty();
        const bool running = future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready;
        cancel = true;
        const auto result = future.get();
        QVERIFY2(observed && running, "The test must cancel an in-progress write, not a completed/no-op request.");
        QCOMPARE(result.error, Error::Canceled);
        QCOMPARE(store.store->statistics().reservedBytes, qint64(0));
        QVERIFY(pixelFiles(store.store->sessionDirectory()).isEmpty());
        QCOMPARE(image.cacheKey(), key); QCOMPARE(image.constBits(), bits);
    }
    void liveLockProtectedAndDeadProcessCleaned() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        ProcessGuard child;
        const QString abandoned = startChild(child.process, directory.path());
        QVERIFY2(!abandoned.isEmpty(), qPrintable(child.process.readAllStandardError()));
        QVERIFY(!pixelFiles(abandoned).isEmpty());
        auto liveNeighbor = Store::create(policy(directory.path())); QVERIFY(liveNeighbor.succeeded());
        QVERIFY(QFileInfo::exists(abandoned));
        child.process.kill(); QVERIFY(child.process.waitForFinished(5000));
        auto cleaner = Store::create(policy(directory.path())); QVERIFY(cleaner.succeeded());
        QVERIFY(!QFileInfo::exists(abandoned));
        QVERIFY(QFileInfo::exists(liveNeighbor.store->sessionDirectory()));
    }
    void unknownEntryPreventsStaleDirectoryDeletion() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        ProcessGuard child;
        const QString abandoned = startChild(child.process, directory.path()); QVERIFY(!abandoned.isEmpty());
        child.process.kill(); QVERIFY(child.process.waitForFinished(5000));
        const QString unknown = QDir(abandoned).filePath(QStringLiteral("keep-me.txt")); QVERIFY(writeFile(unknown, "user file"));
        auto cleaner = Store::create(policy(directory.path())); QVERIFY(cleaner.succeeded());
        QVERIFY(QFileInfo::exists(unknown)); QVERIFY(!pixelFiles(abandoned).isEmpty());
        // Once the unrelated entry is deliberately removed by its owner, the
        // next creation may safely reap the dead, marked flat session.
        QVERIFY(QFile::remove(unknown));
        auto next = Store::create(policy(directory.path())); QVERIFY(next.succeeded());
        QVERIFY(!QFileInfo::exists(abandoned));
    }
    void unmarkedAndMalformedNamesAreNeverCleaned() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const QString unmarked = directory.filePath(QStringLiteral("session-") + QUuid::createUuid().toString(QUuid::WithoutBraces));
        QVERIFY(QDir().mkdir(unmarked));
        const QString file = QDir(unmarked).filePath(QStringLiteral("janus-exact-ABCDEF")); QVERIFY(writeFile(file, "keep"));
        const QString malformed = directory.filePath(QStringLiteral("session-other-application")); QVERIFY(QDir().mkdir(malformed));
        const QString other = QDir(malformed).filePath(QStringLiteral("owner-v1")); QVERIFY(writeFile(other, "keep"));
        auto store = Store::create(policy(directory.path())); QVERIFY(store.succeeded());
        QVERIFY(QFileInfo::exists(file)); QVERIFY(QFileInfo::exists(other));
    }
    void linkedSessionCannotDeleteOutsideRoot() {
        QTemporaryDir directory; QTemporaryDir outside;
        QVERIFY(directory.isValid()); QVERIFY(outside.isValid());
        const QString name = QStringLiteral("session-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString path = directory.filePath(name);
        QVERIFY(writeFile(outside.filePath(QStringLiteral("owner-v1")), QByteArray("JanusPic exact-image session v1\n") + name.toUtf8() + '\n'));
        const QString sentinel = outside.filePath(QStringLiteral("janus-exact-ABCDEF")); QVERIFY(writeFile(sentinel, "outside"));
        std::error_code error;
        std::filesystem::create_directory_symlink(std::filesystem::path(outside.path().toStdWString()),
                                                 std::filesystem::path(path.toStdWString()), error);
#ifdef Q_OS_WIN
        if (error) {
            // Directory junctions exercise the same no-follow safety rule and
            // do not need the Windows symbolic-link privilege/Developer Mode.
            QProcess junction;
            junction.start(QStringLiteral("cmd.exe"), {QStringLiteral("/d"), QStringLiteral("/c"),
                QStringLiteral("mklink"), QStringLiteral("/J"), QDir::toNativeSeparators(path),
                QDir::toNativeSeparators(outside.path())});
            QVERIFY(junction.waitForFinished(5000));
            QCOMPARE(junction.exitCode(), 0);
        }
#else
        if (error) QSKIP("This host does not permit directory symlinks.");
#endif
        LinkGuard link{path};
        auto store = Store::create(policy(directory.path())); QVERIFY(store.succeeded());
        QVERIFY(QFileInfo::exists(sentinel));
        QVERIFY(QFileInfo(path).isSymbolicLink() || QFileInfo(path).isJunction());
        QCOMPARE(Store::create(policy(path)).error, Error::Io);
    }
    void unlinkFailureRetainsChargeUntilSuccessfulRetry() {
#ifdef Q_OS_WIN
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const QImage image = sourceImage(); const auto bytes = fileBytes(image); QVERIFY(bytes > 0);
        auto store = Store::create(policy(directory.path(), bytes)); QVERIFY(store.succeeded());
        auto created = Backing::create(image, use(store.store)); QVERIFY(created.succeeded());
        const QString file = created.backing->filePath();
        HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(file).utf16()), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(handle != INVALID_HANDLE_VALUE);
        struct HandleGuard { HANDLE value; ~HandleGuard() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); } } held{handle};
        created.backing.reset();
        QVERIFY(QFileInfo::exists(file));
        QCOMPARE(store.store->statistics().reservedBytes, bytes);
        QCOMPARE(store.store->statistics().retainedBytes, bytes);
        QCOMPARE(Backing::create(image, use(store.store)).error, Error::LimitExceeded);
        CloseHandle(held.value); held.value = INVALID_HANDLE_VALUE;
        auto retry = Backing::create(image, use(store.store)); QVERIFY(retry.succeeded());
        QVERIFY(!QFileInfo::exists(file));
        QCOMPARE(store.store->statistics().reservedBytes, bytes);
        QCOMPARE(store.store->statistics().retainedBytes, qint64(0));
        retry.backing.reset(); QCOMPARE(store.store->statistics().reservedBytes, qint64(0));
#else
        QSKIP("Windows sharing modes provide deterministic unlink failure for this test.");
#endif
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(ExactImageBackingStore) {
    QCoreApplication app(argc, argv);
    if (app.arguments().size() == 3 && app.arguments().at(1) == QStringLiteral("--store-child"))
        return child(app.arguments().at(2));
    ExactImageBackingStoreTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "ExactImageBackingStoreTest.moc"
