#include "janus/base/TempSessionCleanup.h"
#include "janus/base/Logger.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QLockFile>
#include <QUuid>

#include <array>
#include <string>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace janus::base {
namespace {

constexpr int kMaxCleanupDepth = 16;

void cleanupDirRecursive(const QString& dirPath,
                         TempCleanupStats& stats,
                         int depth) {
    if (depth > kMaxCleanupDepth) return;
    const QFileInfo dirInfo(dirPath);
    if (!dirInfo.exists() || !dirInfo.isDir()
        || dirInfo.isSymbolicLink() || dirInfo.isJunction()) {
        return;
    }

    QDir dir(dirPath);
    const QFileInfoList entries = dir.entryInfoList(
        QDir::Files | QDir::Dirs | QDir::Hidden | QDir::System
            | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const QFileInfo& fi : entries) {
        if (fi.isSymbolicLink() || fi.isJunction()) continue;
        const QString entryPath = fi.absoluteFilePath();
        if (fi.isDir()) {
            cleanupDirRecursive(entryPath, stats, depth + 1);
            if (dir.rmdir(fi.fileName())) {
                ++stats.removedDirs;
            } else {
                // Retry once after clearing read-only permissions/attributes.
                QFile::setPermissions(entryPath,
                                      fi.permissions()
                                          | QFileDevice::WriteOwner
                                          | QFileDevice::WriteUser);
#ifdef Q_OS_WIN
                const std::wstring nativePath = QDir::toNativeSeparators(entryPath).toStdWString();
                const DWORD attrs = GetFileAttributesW(nativePath.c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
                    SetFileAttributesW(nativePath.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
                }
#endif
                if (dir.rmdir(fi.fileName())) ++stats.removedDirs;
            }
            continue;
        }
        if (QFile::remove(entryPath)) {
            ++stats.removedFiles;
            continue;
        }
        // Retry once after clearing read-only attributes.
        QFile::setPermissions(entryPath,
                              fi.permissions()
                                  | QFileDevice::WriteOwner
                                  | QFileDevice::WriteUser);
        if (QFile::remove(entryPath)) {
            ++stats.removedFiles;
            continue;
        }
        ++stats.skippedFiles;
    }
}

void logStats(ILogger* logger,
              const char* phase,
              const TempCleanupStats& stats) {
    if (!logger) return;
    if (stats.skippedFiles > 0) {
        logger->warn(
            QStringLiteral("janus.temp"),
            QStringLiteral("%1 temp cleanup removed %2 file(s), %3 dir(s), skipped %4 locked file(s)")
                .arg(QLatin1String(phase))
                .arg(stats.removedFiles)
                .arg(stats.removedDirs)
                .arg(stats.skippedFiles));
    } else if (stats.removedFiles > 0 || stats.removedDirs > 0) {
        logger->info(
            QStringLiteral("janus.temp"),
            QStringLiteral("%1 temp cleanup removed %2 file(s), %3 dir(s)")
                .arg(QLatin1String(phase))
                .arg(stats.removedFiles)
                .arg(stats.removedDirs));
    }
}

}  // namespace

QString TempSessionCleanup::defaultRootDir() {
    return QDir::cleanPath(QDir::tempPath() + QStringLiteral("/JanusPic"));
}

TempSessionCleanup::TempSessionCleanup(QString rootDir, ILogger* logger)
    : m_rootDir(rootDir.isEmpty() ? defaultRootDir() : QDir::cleanPath(std::move(rootDir))),
      m_logger(logger) {
    const QFileInfo rootInfo(m_rootDir);
    if (rootInfo.exists()
        && (!rootInfo.isDir() || rootInfo.isSymbolicLink() || rootInfo.isJunction())) {
        if (m_logger) {
            m_logger->warn(QStringLiteral("janus.temp"),
                           QStringLiteral("refusing temp cleanup on unsafe root: %1")
                               .arg(m_rootDir));
        }
        return;
    }

    m_locksDir = QDir(m_rootDir).filePath(QStringLiteral(".locks"));
    if (!QDir().mkpath(m_locksDir)) {
        if (m_logger) {
            m_logger->warn(QStringLiteral("janus.temp"),
                           QStringLiteral("failed to create temp lock directory: %1")
                               .arg(m_locksDir));
        }
        return;
    }

    const QString lockName = QStringLiteral("inst-%1.lock")
                                 .arg(QUuid::createUuid().toString(QUuid::Id128));
    m_ownLockPath = QDir(m_locksDir).filePath(lockName);
    m_ownLock = std::make_unique<QLockFile>(m_ownLockPath);
    m_ownLock->setStaleLockTime(0);
    m_lockAcquired = m_ownLock->tryLock(0);
    if (!m_lockAcquired) {
        if (m_logger) {
            m_logger->warn(QStringLiteral("janus.temp"),
                           QStringLiteral("failed to acquire session temp lock %1 (error %2)")
                               .arg(m_ownLockPath)
                               .arg(int(m_ownLock->error())));
        }
        m_ownLock.reset();
        return;
    }

    if (!hasOtherActiveInstance(m_locksDir, m_ownLockPath, m_logger)) {
        m_startupStats = cleanupSubdirs(m_rootDir, m_logger);
        logStats(m_logger, "startup", m_startupStats);
    }
}

TempSessionCleanup::~TempSessionCleanup() {
    cleanupOnExit();
}

TempCleanupStats TempSessionCleanup::cleanupOnExit() {
    if (m_cleanedExit) return {};
    m_cleanedExit = true;

    TempCleanupStats stats;
    // Check peer liveness and clean BEFORE releasing our lock so a concurrently
    // starting process observes us as active until cleanup finishes.
    if (m_lockAcquired && !hasOtherActiveInstance(m_locksDir, m_ownLockPath, m_logger)) {
        stats = cleanupSubdirs(m_rootDir, m_logger);
        logStats(m_logger, "exit", stats);
    }

    if (m_ownLock) {
        if (m_lockAcquired) m_ownLock->unlock();
        m_ownLock.reset();
        m_lockAcquired = false;
    }
    if (!m_ownLockPath.isEmpty()) {
        QFile::remove(m_ownLockPath);
    }
    if (!m_locksDir.isEmpty()) {
        QDir().rmdir(m_locksDir);
    }
    return stats;
}

bool TempSessionCleanup::hasOtherActiveInstance(const QString& locksDir,
                                                const QString& ownLockPath,
                                                ILogger* logger) {
    const QFileInfo locksInfo(locksDir);
    if (!locksInfo.exists() || !locksInfo.isDir()
        || locksInfo.isSymbolicLink() || locksInfo.isJunction()) {
        return false;
    }

    QDir dir(locksDir);
    const QString ownCanonical = QFileInfo(ownLockPath).absoluteFilePath();
    const QFileInfoList entries = dir.entryInfoList(
        {QStringLiteral("inst-*.lock")},
        QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const QFileInfo& fi : entries) {
        if (fi.isSymbolicLink() || fi.isJunction()) continue;
        const QString path = fi.absoluteFilePath();
        if (path == ownCanonical) continue;

        QLockFile probe(path);
        probe.setStaleLockTime(0);
        if (!probe.tryLock(0)) {
            if (probe.error() == QLockFile::LockFailedError) {
                return true;
            }
            if (logger) {
                logger->warn(QStringLiteral("janus.temp"),
                             QStringLiteral("lock probe error (%1) on %2; preserving temp dirs")
                                 .arg(int(probe.error()))
                                 .arg(path));
            }
            return true;
        }
        // Dead-PID stale lock reclaimed: release and remove so future sessions stay clean.
        probe.unlock();
        QFile::remove(path);
    }
    return false;
}

TempCleanupStats TempSessionCleanup::cleanupSubdirs(const QString& rootDir,
                                                  ILogger* /*logger*/) {
    TempCleanupStats stats;
    const QFileInfo rootInfo(rootDir);
    if (!rootInfo.exists() || !rootInfo.isDir()
        || rootInfo.isSymbolicLink() || rootInfo.isJunction()) {
        return stats;
    }

    static constexpr std::array<const char*, 2> kTargets{"screenshots", "downloaded"};
    const QDir root(rootDir);
    for (const char* sub : kTargets) {
        cleanupDirRecursive(root.filePath(QLatin1String(sub)), stats, 0);
    }
    return stats;
}

}  // namespace janus::base
