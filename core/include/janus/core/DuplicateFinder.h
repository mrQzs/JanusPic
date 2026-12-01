#pragma once

#include "janus/core/janus_core_export.h"

#include <QByteArray>
#include <QImage>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <functional>

namespace janus::core {

class IImageSourceRegistry;

enum class DuplicateKeepPolicy {
    HighestResolution = 0,
    LargestFile,
    OldestModified,
    NewestModified,
    ShortestPath,
};

enum class DuplicateMatchKind {
    Exact = 0,
    Similar,
};

struct JANUS_CORE_API DuplicateEntry {
    QString    path;
    qint64     fileSize = 0;
    QSize      resolution;
    qint64     modifiedMs = 0;
    QByteArray sha256;
    quint64    dHash = 0;
    quint8     meanLuma = 0;
    bool       hasDHash = false;
    bool       recommendedKeep = false;
    int        distanceToKeeper = 0;
};

struct JANUS_CORE_API DuplicateGroup {
    DuplicateMatchKind      kind = DuplicateMatchKind::Exact;
    int                     keeperIndex = 0;
    QVector<DuplicateEntry> entries;

    qint64 reclaimableBytes() const noexcept;
};

struct JANUS_CORE_API DuplicateScanOptions {
    QString             rootDir;
    bool                recursive = true;
    bool                includeSimilar = true;
    int                 maxHammingDistance = 6;   // clamped to [0, 16]
    DuplicateKeepPolicy keepPolicy = DuplicateKeepPolicy::HighestResolution;
    int                 maxFiles = 50000;
};

struct JANUS_CORE_API DuplicateScanProgress {
    int     scanned = 0;
    int     total = 0;
    QString currentPath;
};

struct JANUS_CORE_API DuplicateScanResult {
    bool                    ok = false;
    bool                    canceled = false;
    QString                 error;
    int                     totalFilesDiscovered = 0;
    int                     unreadableFiles = 0;
    QVector<DuplicateGroup> groups;

    qint64 totalReclaimableBytes() const noexcept;
};

struct JANUS_CORE_API DuplicateDeleteReport {
    int         movedToTrash = 0;
    int         skippedKeeperGuard = 0;
    int         failed = 0;
    QStringList movedPaths;
    QStringList failedPaths;
    QStringList errors;
};

// 9x8 grayscale horizontal-gradient perceptual hash (64-bit). Returns 0 for null images.
JANUS_CORE_API quint64 computeDHash64(const QImage& image);
JANUS_CORE_API quint64 computeDHash64WithLuma(const QImage& image, quint8* meanLumaOut = nullptr);
JANUS_CORE_API int     hammingDistance64(quint64 a, quint64 b) noexcept;

// Streaming SHA-256 digest of a file on disk. Returns empty QByteArray on read error or cancellation.
JANUS_CORE_API QByteArray computeFileSha256(const QString& filePath,
                                            const std::atomic_bool* cancel = nullptr);

// Deterministic keeper selection for a group under the given retention policy.
JANUS_CORE_API int chooseKeeperIndex(const QVector<DuplicateEntry>& entries,
                                     DuplicateKeepPolicy policy);

// Re-apply a retention policy to existing groups in memory (reorders keeper to index 0).
JANUS_CORE_API void applyKeepPolicy(QVector<DuplicateGroup>& groups, DuplicateKeepPolicy policy);

// Pure grouping algorithm: exact SHA-256 buckets + bounded-diameter dHash clustering.
JANUS_CORE_API QVector<DuplicateGroup> groupDuplicates(const QVector<DuplicateEntry>& entries,
                                                       bool includeSimilar,
                                                       int maxHammingDistance,
                                                       DuplicateKeepPolicy keepPolicy);

// Full directory scan (exact SHA-256 + optional perceptual dHash similarity).
JANUS_CORE_API DuplicateScanResult scanDuplicates(
    const DuplicateScanOptions& options,
    IImageSourceRegistry* sources,
    const std::atomic_bool* cancel = nullptr,
    const std::function<void(const DuplicateScanProgress&)>& onProgress = {});

// Verifies that every duplicate group retains at least one file outside pathsToDelete.
JANUS_CORE_API bool validateDeletePlan(const QVector<DuplicateGroup>& groups,
                                       const QSet<QString>& pathsToDelete,
                                       QString* reason = nullptr);

// Safely moves selected duplicate files to the recycle bin while enforcing the >=1 keeper invariant.
// trashFn defaults to QFile::moveToTrash when empty.
JANUS_CORE_API DuplicateDeleteReport moveDuplicatesToTrash(
    const QVector<DuplicateGroup>& groups,
    const QSet<QString>& pathsToDelete,
    const std::function<bool(const QString&)>& trashFn = {});

}  // namespace janus::core
