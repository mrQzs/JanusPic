// SPDX-License-Identifier: GPL-3.0-or-later
#include "janus/core/ExactImageBackingStore.h"
#include "janus/base/PathSemantics.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUuid>
#include <limits>
#include <new>
#include <utility>

namespace janus::core {
namespace {
using Store = ExactImageBackingStore;
using Error = ExactImageBacking::Error;
constexpr auto RootLock = "root.lock";
constexpr auto SessionLock = "session.lock";
constexpr auto Marker = "owner-v1";
constexpr int MaximumCleanupSessions = 64;
constexpr int MaximumCleanupFiles = 4096;

bool canceled(const std::atomic_bool* cancel) noexcept {
    return cancel && cancel->load(std::memory_order_relaxed);
}
Store::CreateResult failure(Error error) {
    return {{}, error, error == Error::Canceled ? QStringLiteral("Exact-image store creation canceled.")
        : error == Error::InvalidInput ? QStringLiteral("Invalid exact-image store policy.")
        : error == Error::OutOfMemory ? QStringLiteral("Exact-image store allocation failed.")
        : QStringLiteral("The exact-image store could not be locked or created.")};
}
bool linked(const QFileInfo& info) { return info.isSymbolicLink() || info.isJunction(); }
bool plainDirectory(const QString& path) {
    const QFileInfo info(path);
    return info.isDir() && !linked(info);
}
bool sessionName(const QString& name) {
    // No destructible function-static Qt objects: the default store can be
    // destroyed during process shutdown, after objects first used in create().
    if (name.size() != 44 || !name.startsWith(QLatin1String("session-"))) return false;
    for (int i = 8; i < name.size(); ++i) {
        const auto ch = name.at(i).unicode();
        if (i == 16 || i == 21 || i == 26 || i == 31) {
            if (ch != '-') return false;
        } else if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return false;
    }
    return true;
}
bool pixelName(const QString& name) {
    if (name.size() != 18 || !name.startsWith(QLatin1String("janus-exact-"))) return false;
    for (int i = 12; i < name.size(); ++i) {
        const auto ch = name.at(i).unicode();
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')))
            return false;
    }
    return true;
}
QByteArray markerContents(const QString& name) {
    return QByteArrayLiteral("JanusPic exact-image session v1\n") + name.toUtf8() + '\n';
}
bool directChild(const QString& root, const QString& path) {
    const QFileInfo info(path);
    return plainDirectory(path) && info.dir().canonicalPath() == root
        && info.canonicalFilePath() == QDir(root).filePath(info.fileName());
}
bool ownedSession(const QString& root, const QString& path) {
    if (!directChild(root, path) || !sessionName(QFileInfo(path).fileName())) return false;
    const QString markerPath = QDir(path).filePath(QLatin1String(Marker));
    const QFileInfo info(markerPath);
    if (!info.isFile() || linked(info) || info.size() > 128) return false;
    QFile file(markerPath);
    return file.open(QIODevice::ReadOnly)
        && file.readAll() == markerContents(QFileInfo(path).fileName());
}
// Validate the entire bounded, flat directory before deleting anything. Unknown
// entries and links make it ineligible. Never recurse into another directory.
bool knownFiles(const QString& path, QStringList& pixels) {
    QDirIterator entries(path, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    int count = 0;
    while (entries.hasNext()) {
        entries.next();
        if (++count > MaximumCleanupFiles) return false;
        const auto info = entries.fileInfo();
        if (!info.isFile() || linked(info)) return false;
        const QString name = info.fileName();
        if (pixelName(name)) pixels.append(info.absoluteFilePath());
        else if (name != QLatin1String(SessionLock) && name != QLatin1String(Marker)) return false;
    }
    return true;
}
bool removeOwnedFiles(const QString& root, const QString& path, const std::atomic_bool* cancel = nullptr) {
    if (!ownedSession(root, path)) return false;
    QStringList pixels;
    if (!knownFiles(path, pixels)) return false;
    for (const QString& file : pixels)
        if (canceled(cancel) || !QFile::remove(file)) return false;
    return true;
}
// Caller holds root.lock, so another cooperating process cannot create or tear
// down a session between directory creation and taking its session lock.
void cleanStale(const QString& root, const std::atomic_bool* cancel) {
    QDirIterator entries(root, QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    int visited = 0;
    while (entries.hasNext() && visited < MaximumCleanupSessions && !canceled(cancel)) {
        const QString path = entries.next();
        ++visited;
        if (!sessionName(entries.fileName())) continue;
        if (!ownedSession(root, path)) continue;
        QStringList ignored;
        if (!knownFiles(path, ignored)) continue;
        QLockFile lock(QDir(path).filePath(QLatin1String(SessionLock)));
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) continue;
        if (!removeOwnedFiles(root, path, cancel)) continue;
        if (!QFile::remove(QDir(path).filePath(QLatin1String(Marker)))) continue;
        lock.unlock();
        QDir(root).rmdir(QFileInfo(path).fileName());
    }
}
bool absent(const QString& path) {
    const QFileInfo info(path);
    return !info.exists() && !linked(info);
}
} // namespace

struct ExactImageBackingStore::Impl {
    struct Orphan { QString path; qint64 bytes = 0; };
    QString root, directory;
    qint64 maximumBytes = 0, minimumFreeBytes = 0;
    std::unique_ptr<QLockFile> sessionLock;
    mutable QMutex mutex;
    qint64 reserved = 0, retained = 0;
    QList<Orphan> orphans;

    ~Impl() {
        // Nonblocking best effort at teardown. If root is busy, leave this
        // marked directory for the next process, after releasing our lock.
        try {
            if (directory.isEmpty() || !sessionLock || !sessionLock->isLocked()) return;
            QLockFile rootLock(QDir(root).filePath(QLatin1String(RootLock)));
            rootLock.setStaleLockTime(0);
            if (!rootLock.tryLock(0) || !removeOwnedFiles(root, directory)) return;
            if (!QFile::remove(QDir(directory).filePath(QLatin1String(Marker)))) return;
            sessionLock->unlock();
            QDir(root).rmdir(QFileInfo(directory).fileName());
        } catch (...) { /* No broad deletion or exception from lease teardown. */ }
    }
    void reap() { // mutex held
        for (auto it = orphans.begin(); it != orphans.end();) {
            if (QFile::remove(it->path) || absent(it->path)) {
                reserved -= it->bytes; retained -= it->bytes;
                it = orphans.erase(it);
            } else ++it;
        }
    }
    void retire(const QString& path, qint64 bytes) noexcept {
        QMutexLocker guard(&mutex);
        try {
            if (path.isEmpty() || QFile::remove(path) || absent(path)) { reserved -= bytes; return; }
            // Never refund a file that is still present. Allocation failure can
            // sacrifice retry bookkeeping, but must retain its quota charge.
            retained += bytes;
            orphans.append({path, bytes});
        } catch (...) { /* Keep reserved bytes charged until this store dies. */ }
    }
};

ExactImageBackingStore::ExactImageBackingStore(std::shared_ptr<Impl> impl) : d(std::move(impl)) {}
ExactImageBackingStore::~ExactImageBackingStore() = default;
const QString& ExactImageBackingStore::rootDirectory() const noexcept { return d->root; }
const QString& ExactImageBackingStore::sessionDirectory() const noexcept { return d->directory; }
ExactImageBackingStore::Statistics ExactImageBackingStore::statistics() const noexcept {
    QMutexLocker guard(&d->mutex);
    return {d->reserved, d->retained, d->maximumBytes};
}
ExactImageBackingStore::Reservation::Reservation(std::shared_ptr<Impl> impl, qint64 count)
    : d(std::move(impl)), bytes(count) {}
ExactImageBackingStore::Reservation::~Reservation() { if (bytes) d->retire(path, bytes); }
const QString& ExactImageBackingStore::Reservation::directory() const noexcept { return d->directory; }
void ExactImageBackingStore::Reservation::setFilePath(const QString& value) { path = value; }

ExactImageBackingStore::CreateResult ExactImageBackingStore::create(
        const Options& options, const std::atomic_bool* cancel) noexcept {
    try {
        if (canceled(cancel)) return failure(Error::Canceled);
        if (options.maximumBytes <= 0 || options.minimumFreeBytes < 0
            || options.minimumFreeBytes > std::numeric_limits<qint64>::max() - options.maximumBytes)
            return failure(Error::InvalidInput);
        QString root = options.rootDirectory;
        if (root.isEmpty()) {
            const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
            if (cache.isEmpty()) return failure(Error::Io);
            root = QDir(cache).absoluteFilePath(QStringLiteral("JanusPic/exact-images-v1"));
        }
        root = QDir(root).absolutePath();
        if (linked(QFileInfo(root)) || (!QDir().mkpath(root)) || !plainDirectory(root))
            return failure(Error::Io);
        root = QFileInfo(root).canonicalFilePath();
        QLockFile rootLock(QDir(root).filePath(QLatin1String(RootLock)));
        rootLock.setStaleLockTime(0);
        if (!rootLock.tryLock(250)) return failure(Error::Io);
        cleanStale(root, cancel);
        if (canceled(cancel)) return failure(Error::Canceled);
        auto impl = std::make_shared<Impl>();
        impl->root = root; impl->maximumBytes = options.maximumBytes;
        impl->minimumFreeBytes = options.minimumFreeBytes;
        const QString name = QStringLiteral("session-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        impl->directory = QDir(root).filePath(name);
        if (!QDir(root).mkdir(name) || !directChild(root, impl->directory)) return failure(Error::Io);
        impl->sessionLock = std::make_unique<QLockFile>(QDir(impl->directory).filePath(QLatin1String(SessionLock)));
        impl->sessionLock->setStaleLockTime(0);
        if (!impl->sessionLock->tryLock(0)) {
            QDir(root).rmdir(name); return failure(Error::Io);
        }
        QFile marker(QDir(impl->directory).filePath(QLatin1String(Marker)));
        const auto contents = markerContents(name);
        if (!marker.open(QIODevice::WriteOnly | QIODevice::NewOnly)
            || marker.write(contents) != contents.size() || !marker.flush()) {
            marker.close(); marker.remove(); impl->sessionLock->unlock();
            QDir(root).rmdir(name); return failure(Error::Io);
        }
        marker.close();
        // Release root lock before any error could destroy a complete Impl,
        // whose destructor acquires it for the inverse transition.
        rootLock.unlock();
        if (canceled(cancel)) return failure(Error::Canceled);
        return {std::shared_ptr<ExactImageBackingStore>(new ExactImageBackingStore(std::move(impl))), Error::None, {}};
    } catch (const std::bad_alloc&) { return failure(Error::OutOfMemory); }
      catch (...) { return failure(Error::Io); }
}

ExactImageBackingStore::CreateResult ExactImageBackingStore::defaultStore(const std::atomic_bool* cancel) noexcept {
    static QMutex mutex;
    static std::shared_ptr<ExactImageBackingStore> store;
    QMutexLocker guard(&mutex);
    if (canceled(cancel)) return failure(Error::Canceled);
    if (store) return {store, Error::None, {}};
    auto result = create(Options{}, cancel);
    if (result.succeeded()) store = result.store;
    return result;
}

ExactImageBackingStore::ReservationResult ExactImageBackingStore::reserve(
        qint64 bytes, const std::atomic_bool* cancel) noexcept {
    try {
        if (canceled(cancel)) return {{}, Error::Canceled};
        if (bytes <= 0) return {{}, Error::InvalidInput};
        QMutexLocker guard(&d->mutex);
        d->reap();
        if (bytes > d->maximumBytes || d->reserved > d->maximumBytes - bytes)
            return {{}, Error::LimitExceeded};
        // Conservative: reserved bytes include already-written files. This
        // double counts those against free space, ensuring simultaneous writers
        // never spend another pending writer's promised space.
        const QStorageInfo disk(d->directory);
        if (!disk.isValid() || !disk.isReady()
            || janus::base::PathSemantics::isVolumeReadOnly(d->directory)
            || disk.bytesAvailable() < 0)
            return {{}, Error::Io};
        if (disk.bytesAvailable() < d->minimumFreeBytes + d->reserved + bytes)
            return {{}, Error::LimitExceeded};
        if (canceled(cancel)) return {{}, Error::Canceled};
        // Until control-block allocation succeeds, destruction must not take
        // this mutex again or refund an admission that has not happened yet.
        auto reservation = std::shared_ptr<Reservation>(new Reservation(d, 0));
        d->reserved += bytes;
        reservation->bytes = bytes;
        return {std::move(reservation), Error::None};
    } catch (const std::bad_alloc&) { return {{}, Error::OutOfMemory}; }
      catch (...) { return {{}, Error::Io}; }
}

} // namespace janus::core
