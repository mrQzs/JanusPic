#pragma once

#include "janus/base/janus_base_export.h"

#include <QString>
#include <memory>

class QLockFile;

namespace janus::base {

class ILogger;

struct JANUS_BASE_API TempCleanupStats {
    int removedFiles = 0;
    int removedDirs = 0;
    int skippedFiles = 0;
};

// Coordinates startup and clean-exit cleanup of transient session folders
// (%TEMP%/JanusPic/{screenshots,downloaded}) across concurrent JanusPic
// instances via per-process QLockFile entries under <rootDir>/.locks/.
// Sibling directories (clipboard, browse) are never touched.
class JANUS_BASE_API TempSessionCleanup final {
public:
    explicit TempSessionCleanup(QString rootDir = defaultRootDir(),
                                ILogger* logger = nullptr);
    ~TempSessionCleanup();

    TempSessionCleanup(const TempSessionCleanup&) = delete;
    TempSessionCleanup& operator=(const TempSessionCleanup&) = delete;

    static QString defaultRootDir();

    const QString& rootDir() const { return m_rootDir; }
    const QString& lockPath() const { return m_ownLockPath; }
    bool lockAcquired() const { return m_lockAcquired; }
    const TempCleanupStats& startupStats() const { return m_startupStats; }

    TempCleanupStats cleanupOnExit();

private:
    static bool hasOtherActiveInstance(const QString& locksDir,
                                       const QString& ownLockPath,
                                       ILogger* logger);
    static TempCleanupStats cleanupSubdirs(const QString& rootDir,
                                           ILogger* logger);

    QString m_rootDir;
    QString m_locksDir;
    QString m_ownLockPath;
    ILogger* m_logger = nullptr;
    std::unique_ptr<QLockFile> m_ownLock;
    bool m_lockAcquired = false;
    bool m_cleanedExit = false;
    TempCleanupStats m_startupStats;
};

}  // namespace janus::base
