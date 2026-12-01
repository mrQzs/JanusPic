#include "janus/core/DuplicateFinder.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <vector>

namespace janus::core {
namespace {

constexpr int kFlatLumaTolerance = 12;

bool isCanceled(const std::atomic_bool* cancel) noexcept {
    return cancel && cancel->load(std::memory_order_relaxed);
}

QString normalizePathKey(const QString& path) {
    QString norm = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    norm = norm.toLower();
#endif
    return norm;
}

qint64 pixelArea(const QSize& s) noexcept {
    if (s.width() <= 0 || s.height() <= 0) return 0;
    return qint64(s.width()) * qint64(s.height());
}

bool entryBetterKeeper(const DuplicateEntry& a, const DuplicateEntry& b,
                       DuplicateKeepPolicy policy) {
    const qint64 areaA = pixelArea(a.resolution);
    const qint64 areaB = pixelArea(b.resolution);
    switch (policy) {
    case DuplicateKeepPolicy::HighestResolution:
        if (areaA != areaB) return areaA > areaB;
        if (a.fileSize != b.fileSize) return a.fileSize > b.fileSize;
        if (a.modifiedMs != b.modifiedMs) return a.modifiedMs < b.modifiedMs;
        return a.path < b.path;
    case DuplicateKeepPolicy::LargestFile:
        if (a.fileSize != b.fileSize) return a.fileSize > b.fileSize;
        if (areaA != areaB) return areaA > areaB;
        if (a.modifiedMs != b.modifiedMs) return a.modifiedMs < b.modifiedMs;
        return a.path < b.path;
    case DuplicateKeepPolicy::OldestModified:
        if (a.modifiedMs != b.modifiedMs) return a.modifiedMs < b.modifiedMs;
        if (areaA != areaB) return areaA > areaB;
        if (a.fileSize != b.fileSize) return a.fileSize > b.fileSize;
        return a.path < b.path;
    case DuplicateKeepPolicy::NewestModified:
        if (a.modifiedMs != b.modifiedMs) return a.modifiedMs > b.modifiedMs;
        if (areaA != areaB) return areaA > areaB;
        if (a.fileSize != b.fileSize) return a.fileSize > b.fileSize;
        return a.path < b.path;
    case DuplicateKeepPolicy::ShortestPath:
        if (a.path.size() != b.path.size()) return a.path.size() < b.path.size();
        if (areaA != areaB) return areaA > areaB;
        return a.path < b.path;
    }
    return a.path < b.path;
}

bool dHashVisuallySimilar(const DuplicateEntry& a, const DuplicateEntry& b, int maxDist) noexcept {
    if (!a.hasDHash || !b.hasDHash) return false;
    const int dist = hammingDistance64(a.dHash, b.dHash);
    if (dist > maxDist) return false;
    // Flat/solid-color frames all yield dHash==0; require matching mean luminance so
    // pure black and pure white are never grouped as visually identical.
    if (a.dHash == 0 && b.dHash == 0) {
        return std::abs(int(a.meanLuma) - int(b.meanLuma)) <= kFlatLumaTolerance;
    }
    return true;
}

void finalizeGroupOrdering(DuplicateGroup& group, DuplicateKeepPolicy policy) {
    if (group.entries.isEmpty()) return;
    const int best = chooseKeeperIndex(group.entries, policy);
    if (best > 0) std::swap(group.entries[0], group.entries[best]);
    const DuplicateEntry& keeper = group.entries[0];

    bool allSameSha = !keeper.sha256.isEmpty();
    for (int i = 0; i < group.entries.size(); ++i) {
        auto& e = group.entries[i];
        e.recommendedKeep = (i == 0);
        if (i == 0) {
            e.distanceToKeeper = 0;
        } else if (!keeper.sha256.isEmpty() && e.sha256 == keeper.sha256) {
            e.distanceToKeeper = 0;
        } else if (keeper.hasDHash && e.hasDHash) {
            e.distanceToKeeper = hammingDistance64(keeper.dHash, e.dHash);
            allSameSha = false;
        } else {
            e.distanceToKeeper = 0;
            allSameSha = false;
        }
    }

    if (group.entries.size() > 2) {
        std::sort(group.entries.begin() + 1, group.entries.end(),
                  [](const DuplicateEntry& a, const DuplicateEntry& b) {
                      if (a.distanceToKeeper != b.distanceToKeeper)
                          return a.distanceToKeeper < b.distanceToKeeper;
                      if (a.fileSize != b.fileSize) return a.fileSize > b.fileSize;
                      return a.path < b.path;
                  });
    }
    group.keeperIndex = 0;
    group.kind = allSameSha ? DuplicateMatchKind::Exact : DuplicateMatchKind::Similar;
}

QSet<QString> supportedExtensionSet(IImageSourceRegistry* sources) {
    QSet<QString> exts;
    if (sources) {
        for (const QString& e : sources->supportedExtensions()) {
            const QString low = e.trimmed().toLower();
            if (!low.isEmpty()) exts.insert(low);
        }
    }
    if (exts.isEmpty()) {
        for (const char* def : {"jpg", "jpeg", "png", "webp", "bmp", "gif",
                                "tif", "tiff", "tga", "dds", "heic", "avif", "jxl"}) {
            exts.insert(QLatin1String(def));
        }
    }
    return exts;
}

}  // namespace

qint64 DuplicateGroup::reclaimableBytes() const noexcept {
    qint64 sum = 0;
    for (int i = 0; i < entries.size(); ++i) {
        if (i != keeperIndex) sum += std::max<qint64>(0, entries[i].fileSize);
    }
    return sum;
}

qint64 DuplicateScanResult::totalReclaimableBytes() const noexcept {
    qint64 sum = 0;
    for (const auto& g : groups) sum += g.reclaimableBytes();
    return sum;
}

quint64 computeDHash64WithLuma(const QImage& image, quint8* meanLumaOut) {
    if (image.isNull()) {
        if (meanLumaOut) *meanLumaOut = 0;
        return 0;
    }
    const QImage g = image.convertToFormat(QImage::Format_Grayscale8)
                          .scaled(9, 8, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (g.isNull() || g.width() < 9 || g.height() < 8) {
        if (meanLumaOut) *meanLumaOut = 0;
        return 0;
    }
    quint64 h = 0;
    int lumaSum = 0;
    for (int y = 0; y < 8; ++y) {
        const uchar* line = g.constScanLine(y);
        for (int x = 0; x < 9; ++x) lumaSum += line[x];
        for (int x = 0; x < 8; ++x) {
            h <<= 1;
            if (line[x + 1] > line[x]) h |= 1ULL;
        }
    }
    if (meanLumaOut) *meanLumaOut = quint8(lumaSum / 72);
    return h;
}

quint64 computeDHash64(const QImage& image) {
    return computeDHash64WithLuma(image, nullptr);
}

int hammingDistance64(quint64 a, quint64 b) noexcept {
    return qPopulationCount(a ^ b);
}

QByteArray computeFileSha256(const QString& filePath, const std::atomic_bool* cancel) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buf(256 * 1024, Qt::Uninitialized);
    while (!f.atEnd()) {
        if (isCanceled(cancel)) return {};
        const qint64 got = f.read(buf.data(), buf.size());
        if (got < 0) return {};
        if (got > 0) hash.addData(QByteArrayView(buf.constData(), got));
    }
    return hash.result();
}

int chooseKeeperIndex(const QVector<DuplicateEntry>& entries, DuplicateKeepPolicy policy) {
    if (entries.isEmpty()) return -1;
    int best = 0;
    for (int i = 1; i < entries.size(); ++i) {
        if (entryBetterKeeper(entries[i], entries[best], policy)) best = i;
    }
    return best;
}

void applyKeepPolicy(QVector<DuplicateGroup>& groups, DuplicateKeepPolicy policy) {
    for (auto& g : groups) finalizeGroupOrdering(g, policy);
    std::sort(groups.begin(), groups.end(),
              [](const DuplicateGroup& a, const DuplicateGroup& b) {
                  const qint64 ra = a.reclaimableBytes();
                  const qint64 rb = b.reclaimableBytes();
                  if (ra != rb) return ra > rb;
                  return a.entries.size() > b.entries.size();
              });
}

QVector<DuplicateGroup> groupDuplicates(const QVector<DuplicateEntry>& entries,
                                        bool includeSimilar,
                                        int maxHammingDistance,
                                        DuplicateKeepPolicy keepPolicy) {
    if (entries.size() < 2) return {};
    const int clampedDist = std::clamp(maxHammingDistance, 0, 16);

    // Step 1: Collapse exact SHA-256 duplicates into buckets.
    struct Bucket {
        QVector<int> memberIndices;
        int repIndex = -1;
    };
    std::vector<Bucket> buckets;
    QHash<QByteArray, int> shaToBucket;

    for (int i = 0; i < entries.size(); ++i) {
        const QByteArray& sha = entries[i].sha256;
        if (!sha.isEmpty()) {
            const auto it = shaToBucket.constFind(sha);
            if (it != shaToBucket.constEnd()) {
                buckets[size_t(it.value())].memberIndices.push_back(i);
                continue;
            }
            shaToBucket.insert(sha, int(buckets.size()));
        }
        Bucket b;
        b.memberIndices.push_back(i);
        buckets.push_back(std::move(b));
    }

    for (auto& b : buckets) {
        int best = b.memberIndices[0];
        for (int k = 1; k < b.memberIndices.size(); ++k) {
            const int idx = b.memberIndices[k];
            if (entryBetterKeeper(entries[idx], entries[best], keepPolicy)) best = idx;
        }
        b.repIndex = best;
    }

    QVector<DuplicateGroup> groups;

    if (!includeSimilar) {
        for (const auto& b : buckets) {
            if (b.memberIndices.size() < 2) continue;
            DuplicateGroup g;
            g.entries.reserve(b.memberIndices.size());
            for (int idx : b.memberIndices) g.entries.push_back(entries[idx]);
            finalizeGroupOrdering(g, keepPolicy);
            groups.push_back(std::move(g));
        }
        applyKeepPolicy(groups, keepPolicy);
        return groups;
    }

    // Step 2: Order buckets so highest-quality anchors cluster first (prevents arbitrary chaining).
    std::vector<int> order(buckets.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return entryBetterKeeper(entries[buckets[size_t(a)].repIndex],
                                 entries[buckets[size_t(b)].repIndex],
                                 keepPolicy);
    });

    std::vector<bool> used(buckets.size(), false);
    for (size_t oi = 0; oi < order.size(); ++oi) {
        const int bi = order[oi];
        if (used[size_t(bi)]) continue;
        used[size_t(bi)] = true;

        const DuplicateEntry& anchor = entries[buckets[size_t(bi)].repIndex];
        QVector<int> combined = buckets[size_t(bi)].memberIndices;

        if (anchor.hasDHash) {
            for (size_t oj = oi + 1; oj < order.size(); ++oj) {
                const int bj = order[oj];
                if (used[size_t(bj)]) continue;
                const DuplicateEntry& cand = entries[buckets[size_t(bj)].repIndex];
                if (dHashVisuallySimilar(anchor, cand, clampedDist)) {
                    used[size_t(bj)] = true;
                    combined.append(buckets[size_t(bj)].memberIndices);
                }
            }
        }

        if (combined.size() < 2) continue;
        DuplicateGroup g;
        g.entries.reserve(combined.size());
        for (int idx : combined) g.entries.push_back(entries[idx]);
        finalizeGroupOrdering(g, keepPolicy);
        groups.push_back(std::move(g));
    }

    applyKeepPolicy(groups, keepPolicy);
    return groups;
}

DuplicateScanResult scanDuplicates(
    const DuplicateScanOptions& options,
    IImageSourceRegistry* sources,
    const std::atomic_bool* cancel,
    const std::function<void(const DuplicateScanProgress&)>& onProgress) {

    DuplicateScanResult result;
    const QFileInfo rootInfo(options.rootDir);
    if (options.rootDir.trimmed().isEmpty() || !rootInfo.exists() || !rootInfo.isDir()) {
        result.error = qtTrId("所选文件夹不存在或无法访问。");
        return result;
    }

    const QSet<QString> exts = supportedExtensionSet(sources);
    const int maxFiles = std::max(1, options.maxFiles);
    const QDirIterator::IteratorFlags flags =
        options.recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags;

    QVector<DuplicateEntry> entries;
    QDirIterator it(rootInfo.absoluteFilePath(),
                    QDir::Files | QDir::Readable | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                    flags);
    while (it.hasNext()) {
        if (isCanceled(cancel)) {
            result.canceled = true;
            return result;
        }
        it.next();
        const QFileInfo fi = it.fileInfo();
        if (fi.isSymLink()) continue;
        if (!exts.contains(fi.suffix().toLower())) continue;

        DuplicateEntry e;
        e.path = QDir::cleanPath(fi.absoluteFilePath());
        e.fileSize = fi.size();
        e.modifiedMs = fi.lastModified().toMSecsSinceEpoch();
        entries.push_back(std::move(e));
        if (entries.size() >= maxFiles) break;
    }

    result.totalFilesDiscovered = int(entries.size());
    if (entries.size() < 2) {
        result.ok = true;
        if (onProgress) onProgress({result.totalFilesDiscovered, result.totalFilesDiscovered, {}});
        return result;
    }

    // Count exact file-size collisions so SHA-256 is only computed when two files share a size.
    QHash<qint64, int> sizeCounts;
    sizeCounts.reserve(entries.size());
    for (const auto& e : entries) ++sizeCounts[e.fileSize];

    const int total = int(entries.size());
    for (int i = 0; i < total; ++i) {
        if (isCanceled(cancel)) {
            result.canceled = true;
            return result;
        }
        auto& e = entries[i];
        if (onProgress && (i == 0 || (i & 7) == 0 || i + 1 == total)) {
            onProgress({i, total, e.path});
        }

        if (e.fileSize > 0 && sizeCounts.value(e.fileSize) >= 2) {
            e.sha256 = computeFileSha256(e.path, cancel);
            if (isCanceled(cancel)) {
                result.canceled = true;
                return result;
            }
        }

        if (options.includeSimilar && sources) {
            janus::base::HeavyWorkPermit permit;
            auto stream = sources->open(e.path);
            if (!stream) {
                e.sha256.clear();
                ++result.unreadableFiles;
                continue;
            }
            e.resolution = stream->size();
            const QImage thumb = stream->readFrameScaled(0, QSize(64, 64));
            if (thumb.isNull()) {
                e.sha256.clear();
                ++result.unreadableFiles;
                continue;
            }
            if (!e.resolution.isValid()) e.resolution = thumb.size();
            e.dHash = computeDHash64WithLuma(thumb, &e.meanLuma);
            e.hasDHash = true;
        }
    }

    if (isCanceled(cancel)) {
        result.canceled = true;
        return result;
    }

    // In exact-only mode, probe header dimensions only for files that actually collided on SHA-256.
    if (!options.includeSimilar && sources) {
        QHash<QByteArray, int> shaCounts;
        for (const auto& e : entries) {
            if (!e.sha256.isEmpty()) ++shaCounts[e.sha256];
        }
        for (auto& e : entries) {
            if (isCanceled(cancel)) {
                result.canceled = true;
                return result;
            }
            if (!e.sha256.isEmpty() && shaCounts.value(e.sha256) >= 2) {
                if (auto stream = sources->open(e.path)) e.resolution = stream->size();
            }
        }
    }

    result.groups = groupDuplicates(entries, options.includeSimilar,
                                    options.maxHammingDistance, options.keepPolicy);
    result.ok = true;
    if (onProgress) onProgress({total, total, {}});
    return result;
}

bool validateDeletePlan(const QVector<DuplicateGroup>& groups,
                        const QSet<QString>& pathsToDelete,
                        QString* reason) {
    QSet<QString> normalized;
    normalized.reserve(pathsToDelete.size());
    for (const QString& p : pathsToDelete) normalized.insert(normalizePathKey(p));

    for (int gi = 0; gi < groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.entries.isEmpty()) continue;
        int surviving = 0;
        for (const auto& e : g.entries) {
            if (!normalized.contains(normalizePathKey(e.path))) ++surviving;
        }
        if (surviving < 1) {
            if (reason) {
                *reason = qtTrId("第 %1 组未保留任何图片，每组至少需保留 1 张。").arg(gi + 1);
            }
            return false;
        }
    }
    return true;
}

DuplicateDeleteReport moveDuplicatesToTrash(
    const QVector<DuplicateGroup>& groups,
    const QSet<QString>& pathsToDelete,
    const std::function<bool(const QString&)>& trashFn) {

    DuplicateDeleteReport report;
    if (pathsToDelete.isEmpty()) return report;

    const auto doTrash = trashFn ? trashFn
                                 : std::function<bool(const QString&)>(
                                       [](const QString& p) { return QFile::moveToTrash(p); });

    QSet<QString> normalizedPlan;
    normalizedPlan.reserve(pathsToDelete.size());
    for (const QString& p : pathsToDelete) normalizedPlan.insert(normalizePathKey(p));

    QSet<QString> processed;
    for (const auto& g : groups) {
        if (g.entries.isEmpty()) continue;
        int surviving = 0;
        for (const auto& e : g.entries) {
            if (!normalizedPlan.contains(normalizePathKey(e.path))) ++surviving;
        }

        for (const auto& e : g.entries) {
            const QString key = normalizePathKey(e.path);
            if (!normalizedPlan.contains(key)) continue;
            if (processed.contains(key)) continue;

            // Hard keeper invariant: never delete the last surviving entry in any group.
            if (surviving < 1) {
                ++report.skippedKeeperGuard;
                ++surviving;
                continue;
            }

            processed.insert(key);
            if (!QFileInfo::exists(e.path)) {
                ++report.failed;
                report.failedPaths.push_back(e.path);
                report.errors.push_back(qtTrId("文件不存在：%1").arg(e.path));
                continue;
            }
            if (doTrash(e.path)) {
                ++report.movedToTrash;
                report.movedPaths.push_back(e.path);
            } else {
                ++report.failed;
                report.failedPaths.push_back(e.path);
                report.errors.push_back(qtTrId("无法移入回收站：%1").arg(e.path));
            }
        }
    }
    return report;
}

}  // namespace janus::core
