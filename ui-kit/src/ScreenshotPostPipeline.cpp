#include "janus/uikit/ScreenshotPostPipeline.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IScreenshotCloudSyncProvider.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IOcrService.h"
#include "janus/plugin/IQrCodeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/PngClipboardExporter.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QPointer>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStringList>
#include <QThread>
#include <QThreadPool>
#include <QVariantMap>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>
#include <mutex>

namespace janus::uikit {

namespace {

std::atomic<quint64> g_archiveFileSeq{1};
std::atomic<quint64> g_nextArchiveJobId{1};
std::atomic<quint64> g_nextHandoffId{1};

constexpr int kMaxWorkbenchHandoffs = 16;
constexpr int kHardMaxWorkbenchHandoffs = 24;
constexpr int kMaxCompletedArchiveCache = 32;

struct WorkbenchHandoffEntry {
    quint64                       handoffId = 0;
    quint64                       archiveJobId = 0;
    QString                       normalizedTempPath;
    QImage                        rawBaseImage;
    QImage                        expectedDisplayImage;
    QString                       annotationJson;
    QString                       libraryRootDir;
    QString                       databasePath;
    bool                          openedInDocument = false;
    bool                          archiveSettled = false;
    bool                          archiveSucceeded = false;
    janus::core::ScreenshotRecord archivedRecord;
    bool                          hasDeferredUpdate = false;
    quint64                       deferredSeq = 0;
    QString                       deferredAnnotationJson;
    QImage                        deferredCompositedImage;
};

struct CompletedArchiveEntry {
    quint64                       jobId = 0;
    bool                          ok = false;
    janus::core::ScreenshotRecord record;
};

std::mutex                     g_handoffMutex;
std::once_flag                 g_handoffPostRoutineOnce;
QVector<WorkbenchHandoffEntry> g_handoffs;
QVector<CompletedArchiveEntry> g_completedArchives;
std::function<void()>          g_archiveWorkerHookForTest;

void clearWorkbenchHandoffsAtAppShutdown() {
    std::lock_guard<std::mutex> lock(g_handoffMutex);
    g_handoffs.clear();
    g_completedArchives.clear();
    g_archiveWorkerHookForTest = {};
}

void ensureWorkbenchHandoffPostRoutine() {
    std::call_once(g_handoffPostRoutineOnce, [] {
        qAddPostRoutine(clearWorkbenchHandoffsAtAppShutdown);
    });
}

bool isManagedTempScreenshotFile(const QString& filePath) {
    if (filePath.trimmed().isEmpty())
        return false;
    const QFileInfo fi(filePath);
    if (!fi.fileName().startsWith(QStringLiteral("screenshot_"), Qt::CaseInsensitive)
        || fi.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const QString expectedDir = QDir::cleanPath(
        QDir::tempPath() + QStringLiteral("/JanusPic/screenshots"));
    return QDir::cleanPath(fi.absolutePath()).compare(
               expectedDir, Qt::CaseInsensitive) == 0;
}

WorkbenchHandoffEntry* findHandoffByJobIdLocked(quint64 jobId) {
    if (jobId == 0)
        return nullptr;
    for (WorkbenchHandoffEntry& entry : g_handoffs) {
        if (entry.archiveJobId == jobId)
            return &entry;
    }
    return nullptr;
}

WorkbenchHandoffEntry* findHandoffByPathLocked(const QString& normalizedPath) {
    if (normalizedPath.isEmpty())
        return nullptr;
    for (int i = int(g_handoffs.size()) - 1; i >= 0; --i) {
        if (g_handoffs[i].normalizedTempPath == normalizedPath)
            return &g_handoffs[i];
    }
    return nullptr;
}

void recordCompletedArchiveLocked(quint64 jobId,
                                  bool ok,
                                  const janus::core::ScreenshotRecord& rec) {
    if (jobId == 0)
        return;
    for (CompletedArchiveEntry& c : g_completedArchives) {
        if (c.jobId == jobId) {
            c.ok = ok;
            c.record = rec;
            return;
        }
    }
    if (g_completedArchives.size() >= kMaxCompletedArchiveCache)
        g_completedArchives.removeFirst();
    g_completedArchives.push_back(CompletedArchiveEntry{jobId, ok, rec});
}

void settleArchiveJobFailure(quint64 jobId) {
    if (jobId == 0)
        return;
    std::lock_guard<std::mutex> lock(g_handoffMutex);
    if (WorkbenchHandoffEntry* entry = findHandoffByJobIdLocked(jobId)) {
        entry->archiveSettled = true;
        entry->archiveSucceeded = false;
        entry->hasDeferredUpdate = false;
    }
    recordCompletedArchiveLocked(jobId, false, {});
}

janus::core::ScreenshotRecord latestRecordForArchiveJob(
    quint64 jobId,
    const janus::core::ScreenshotRecord& fallback) {
    if (jobId == 0)
        return fallback;
    std::lock_guard<std::mutex> lock(g_handoffMutex);
    if (const WorkbenchHandoffEntry* entry = findHandoffByJobIdLocked(jobId)) {
        if (entry->archiveSettled && entry->archiveSucceeded && entry->archivedRecord.id > 0)
            return entry->archivedRecord;
    }
    return fallback;
}

QString generateWebpThumbnailAtomically(const QImage& displayImage,
                                        const QString& thumbsDir,
                                        const QString& stem) {
    if (displayImage.isNull())
        return {};
    QDir dir(thumbsDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral(".")))
        return {};

    constexpr int kThumbMaxEdge = 360;
    QImage scaled = displayImage;
    if (scaled.width() > kThumbMaxEdge || scaled.height() > kThumbMaxEdge) {
        scaled = scaled.scaled(kThumbMaxEdge, kThumbMaxEdge,
                               Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (scaled.isNull())
        return {};

    const bool canWebp = QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("webp"));
    const QByteArray fmt = canWebp ? QByteArrayLiteral("webp") : QByteArrayLiteral("png");
    const QString ext = canWebp ? QStringLiteral(".webp") : QStringLiteral(".png");
    const QString outPath = dir.absoluteFilePath(stem + ext);

    QByteArray encoded;
    QBuffer buf(&encoded);
    if (!buf.open(QIODevice::WriteOnly))
        return {};
    QImageWriter writer(&buf, fmt);
    writer.setQuality(canWebp ? 82 : 60);
    if (!writer.write(scaled) || encoded.isEmpty())
        return {};

    QSaveFile save(outPath);
    if (!save.open(QIODevice::WriteOnly))
        return {};
    if (save.write(encoded) != encoded.size() || !save.commit()) {
        save.cancelWriting();
        return {};
    }
    return QDir::cleanPath(outPath);
}

struct ArchiveWorkerJob {
    QImage                          rawBase;
    QImage                          display;
    ScreenshotArchiveMetadata       meta;
    QString                         libraryRootDir;
    QString                         dbPath;
    janus::core::ScreenshotArchiveFormat preferredFormat =
        janus::core::ScreenshotArchiveFormat::LosslessJxl;
    int                             jxlEffort = 2;
    janus::core::ScreenshotRetentionPolicy retention;
    QString                         activeOpenPath;
};

struct ArchiveWorkerOutcome {
    bool                            ok = false;
    bool                            fellBackToPng = false;
    janus::core::ScreenshotRecord   record;
    QString                         error;
};

ArchiveWorkerOutcome runArchiveWorker(const ArchiveWorkerJob& job, quint64 jobId) {
    janus::base::HeavyWorkPermit permit;
    ArchiveWorkerOutcome out;

    std::function<void()> testHook;
    {
        std::lock_guard<std::mutex> lock(g_handoffMutex);
        testHook = g_archiveWorkerHookForTest;
    }
    if (testHook)
        testHook();

    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    const QDateTime nowLocal = nowUtc.toLocalTime();
    const QString monthFolder = nowLocal.toString(QStringLiteral("yyyy-MM"));
    const quint64 seq = g_archiveFileSeq.fetch_add(1, std::memory_order_relaxed);
    const QString stem = QStringLiteral("shot_%1_%2")
                             .arg(nowLocal.toString(QStringLiteral("yyyyMMdd_HHmmss_zzz")))
                             .arg(seq, 3, 10, QLatin1Char('0'));

    const QString monthDir = QDir(job.libraryRootDir).absoluteFilePath(monthFolder);
    const QString baseNoExt = QDir(monthDir).absoluteFilePath(stem);

    janus::core::JxlEncodeOptions encOpts;
    encOpts.effort = std::clamp(job.jxlEffort, 1, 9);
    encOpts.keepInvisibleRgb = true;

    const janus::core::ScreenshotDiskWriteResult diskRes =
        janus::core::JxlLosslessCodec::writeArchiveAtomically(
            job.rawBase, baseNoExt, job.preferredFormat, encOpts, /*allowPngFallback=*/true);
    if (!diskRes.ok()) {
        out.error = diskRes.error.isEmpty()
            ? QStringLiteral("Failed to write screenshot archive file.")
            : diskRes.error;
        settleArchiveJobFailure(jobId);
        return out;
    }

    QString initialAnnotationJson = job.meta.annotationJson;
    QImage  initialThumbSrc = job.display.isNull() ? job.rawBase : job.display;
    quint64 foldedDeferredSeq = 0;
    {
        std::lock_guard<std::mutex> lock(g_handoffMutex);
        if (const WorkbenchHandoffEntry* entry = findHandoffByJobIdLocked(jobId)) {
            if (entry->hasDeferredUpdate) {
                initialAnnotationJson = entry->deferredAnnotationJson;
                initialThumbSrc = entry->deferredCompositedImage.isNull()
                    ? job.rawBase
                    : entry->deferredCompositedImage;
                foldedDeferredSeq = entry->deferredSeq;
            }
        }
    }

    const QString thumbsDir = QDir(job.libraryRootDir).absoluteFilePath(QStringLiteral(".thumbs"));
    const QString thumbPath = generateWebpThumbnailAtomically(initialThumbSrc, thumbsDir, stem);

    janus::core::ScreenshotLibraryStore store(job.dbPath);
    QString dbErr;
    if (!store.open(&dbErr)) {
        // Attempt self-healing rebuild if DB was corrupted on disk (FM-06).
        if (!store.rebuildFromArchiveDir(job.libraryRootDir, nullptr, &dbErr)) {
            out.error = dbErr;
            settleArchiveJobFailure(jobId);
            return out;
        }
    }

    janus::core::ScreenshotRecord rec;
    rec.createdAt      = nowUtc.toMSecsSinceEpoch();
    rec.width          = job.rawBase.width();
    rec.height         = job.rawBase.height();
    rec.hasAlpha       = diskRes.hasAlpha;
    rec.format         = (diskRes.actualFormat == janus::core::ScreenshotArchiveFormat::LosslessJxl)
        ? QStringLiteral("JXL")
        : QStringLiteral("PNG");
    rec.fileSize       = diskRes.fileSize;
    rec.sha256         = diskRes.sha256Hex;
    rec.origPath       = diskRes.finalPath;
    rec.thumbPath      = thumbPath;
    rec.sourceApp      = job.meta.sourceApp;
    rec.windowTitle    = job.meta.windowTitle;
    rec.ocrText        = job.meta.ocrText.trimmed();
    rec.tags           = job.meta.tags;
    rec.annotationJson = initialAnnotationJson;
    rec.syncState      = static_cast<int>(janus::core::ScreenshotSyncState::LocalOnly);

    if (store.insertRecord(rec, &dbErr) <= 0) {
        out.error = dbErr;
        settleArchiveJobFailure(jobId);
        return out;
    }

    // Reconcile any further AnnotationDialog edit applied during thumbnail/SQLite insertion.
    for (;;) {
        QString pendingJson;
        QImage  pendingImg;
        quint64 pendingSeq = 0;
        {
            std::lock_guard<std::mutex> lock(g_handoffMutex);
            WorkbenchHandoffEntry* entry = findHandoffByJobIdLocked(jobId);
            if (!entry || !entry->hasDeferredUpdate || entry->deferredSeq == foldedDeferredSeq) {
                if (entry) {
                    if (entry->deferredSeq == foldedDeferredSeq)
                        entry->hasDeferredUpdate = false;
                    entry->archiveSettled = true;
                    entry->archiveSucceeded = true;
                    entry->archivedRecord = rec;
                }
                recordCompletedArchiveLocked(jobId, true, rec);
                break;
            }
            pendingJson = entry->deferredAnnotationJson;
            pendingImg  = entry->deferredCompositedImage;
            pendingSeq  = entry->deferredSeq;
        }

        const QString updatedThumb = generateWebpThumbnailAtomically(
            pendingImg.isNull() ? job.rawBase : pendingImg, thumbsDir, stem);
        if (store.updateAnnotation(rec.id, pendingJson, updatedThumb)) {
            rec.annotationJson = pendingJson;
            if (!updatedThumb.isEmpty())
                rec.thumbPath = updatedThumb;
        }

        {
            std::lock_guard<std::mutex> lock(g_handoffMutex);
            WorkbenchHandoffEntry* entry = findHandoffByJobIdLocked(jobId);
            foldedDeferredSeq = pendingSeq;
            if (!entry || entry->deferredSeq == pendingSeq) {
                if (entry) {
                    entry->hasDeferredUpdate = false;
                    entry->archiveSettled = true;
                    entry->archiveSucceeded = true;
                    entry->archivedRecord = rec;
                }
                recordCompletedArchiveLocked(jobId, true, rec);
                break;
            }
        }
    }

    if (job.retention.maxAgeDays > 0 || job.retention.maxTotalBytes > 0) {
        store.enforceRetentionPolicy(job.retention, job.activeOpenPath);
    }

    out.ok = true;
    out.fellBackToPng = diskRes.fellBackToPng;
    out.record = std::move(rec);
    return out;
}

}  // namespace

class ScreenshotPostPipeline::Private final {
public:
    explicit Private(janus::core::ICoreContext* ctx) : context(ctx) {
        pool.setMaxThreadCount(2);
        bgIndexPool.setMaxThreadCount(1);
    }

    janus::core::ICoreContext* context = nullptr;
    QThreadPool                pool;
    QThreadPool                bgIndexPool;
    std::atomic<int>           inFlight{0};
    std::atomic<int>           bgInFlight{0};
    std::atomic<bool>          cancelBgTasks{false};
    std::atomic<bool>          shuttingDown{false};
};

ScreenshotPostPipeline::ScreenshotPostPipeline(janus::core::ICoreContext* context,
                                               QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(context)) {}

ScreenshotPostPipeline::~ScreenshotPostPipeline() {
    cancelBackgroundWork();
    waitForIdle();
}

void ScreenshotPostPipeline::cancelBackgroundWork() noexcept {
    d->shuttingDown.store(true, std::memory_order_release);
    d->cancelBgTasks.store(true, std::memory_order_release);
}

void ScreenshotPostPipeline::resumeBackgroundWork() noexcept {
    d->shuttingDown.store(false, std::memory_order_release);
    d->cancelBgTasks.store(false, std::memory_order_release);
}

bool ScreenshotPostPipeline::isBusy() const noexcept {
    return d->inFlight.load(std::memory_order_acquire) > 0
        || d->bgInFlight.load(std::memory_order_acquire) > 0;
}

void ScreenshotPostPipeline::waitForIdle() {
    d->pool.waitForDone();
    auto* app = QCoreApplication::instance();
    const bool pumpSelfQueued = app
        && QThread::currentThread() == app->thread()
        && !d->shuttingDown.load(std::memory_order_acquire);
    if (pumpSelfQueued)
        QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    d->bgIndexPool.waitForDone();
    if (pumpSelfQueued)
        QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
}

QString ScreenshotPostPipeline::generateThumbnailFile(const QImage& displayImage,
                                                      const QString& libraryRootDir,
                                                      const QString& stem) {
    if (displayImage.isNull() || libraryRootDir.trimmed().isEmpty() || stem.trimmed().isEmpty())
        return {};
    const QString thumbsDir = QDir(libraryRootDir).absoluteFilePath(QStringLiteral(".thumbs"));
    return generateWebpThumbnailAtomically(displayImage, thumbsDir, stem.trimmed());
}

quint64 ScreenshotPostPipeline::createWorkbenchHandoff(const QImage& rawBaseImage,
                                                       const QImage& expectedDisplayImage,
                                                       const QString& annotationJson,
                                                       quint64 archiveJobId,
                                                       const QString& libraryRootDir,
                                                       const QString& databasePath) {
    if (rawBaseImage.isNull())
        return 0;
    ensureWorkbenchHandoffPostRoutine();

    const quint64 handoffId = g_nextHandoffId.fetch_add(1, std::memory_order_relaxed);
    WorkbenchHandoffEntry entry;
    entry.handoffId            = handoffId;
    entry.archiveJobId         = archiveJobId;
    entry.rawBaseImage         = rawBaseImage;
    entry.expectedDisplayImage = expectedDisplayImage.isNull() ? rawBaseImage : expectedDisplayImage;
    entry.annotationJson       = annotationJson;
    entry.libraryRootDir       = libraryRootDir;
    entry.databasePath         = databasePath;
    entry.archiveSettled       = (archiveJobId == 0);

    std::lock_guard<std::mutex> lock(g_handoffMutex);
    if (archiveJobId != 0) {
        for (const CompletedArchiveEntry& c : g_completedArchives) {
            if (c.jobId == archiveJobId) {
                entry.archiveSettled = true;
                entry.archiveSucceeded = c.ok;
                entry.archivedRecord = c.record;
                break;
            }
        }
    }

    if (g_handoffs.size() >= kMaxWorkbenchHandoffs) {
        int evictIdx = -1;
        for (int i = 0; i < g_handoffs.size(); ++i) {
            if (g_handoffs[i].archiveSettled) {
                evictIdx = i;
                break;
            }
        }
        if (evictIdx < 0) {
            for (int i = 0; i < g_handoffs.size(); ++i) {
                if (!g_handoffs[i].hasDeferredUpdate) {
                    evictIdx = i;
                    break;
                }
            }
        }
        if (evictIdx >= 0) {
            g_handoffs.removeAt(evictIdx);
        } else if (g_handoffs.size() >= kHardMaxWorkbenchHandoffs) {
            g_handoffs.removeFirst();
        }
    }
    g_handoffs.push_back(std::move(entry));
    return handoffId;
}

bool ScreenshotPostPipeline::bindWorkbenchHandoffPath(quint64 handoffId,
                                                      const QString& tempCapturePath) {
    const QString normPath = janus::core::ScreenshotLibraryStore::normalizePath(tempCapturePath);
    if (handoffId == 0 || normPath.isEmpty())
        return false;

    std::lock_guard<std::mutex> lock(g_handoffMutex);
    for (int i = int(g_handoffs.size()) - 1; i >= 0; --i) {
        if (g_handoffs[i].handoffId == handoffId) {
            g_handoffs[i].normalizedTempPath = normPath;
            return true;
        }
        if (g_handoffs[i].normalizedTempPath == normPath) {
            g_handoffs.removeAt(i);
        }
    }
    return false;
}

void ScreenshotPostPipeline::markWorkbenchHandoffOpened(const QString& tempCapturePath) {
    const QString normPath = janus::core::ScreenshotLibraryStore::normalizePath(tempCapturePath);
    if (normPath.isEmpty())
        return;
    std::lock_guard<std::mutex> lock(g_handoffMutex);
    if (WorkbenchHandoffEntry* entry = findHandoffByPathLocked(normPath))
        entry->openedInDocument = true;
}

void ScreenshotPostPipeline::discardWorkbenchHandoff(quint64 handoffId) {
    if (handoffId == 0)
        return;
    std::lock_guard<std::mutex> lock(g_handoffMutex);
    for (int i = int(g_handoffs.size()) - 1; i >= 0; --i) {
        if (g_handoffs[i].handoffId == handoffId)
            g_handoffs.removeAt(i);
    }
}

void ScreenshotPostPipeline::discardWorkbenchHandoffForPath(const QString& tempCapturePath) {
    const QString normPath = janus::core::ScreenshotLibraryStore::normalizePath(tempCapturePath);
    if (normPath.isEmpty())
        return;
    std::lock_guard<std::mutex> lock(g_handoffMutex);
    for (int i = int(g_handoffs.size()) - 1; i >= 0; --i) {
        if (g_handoffs[i].normalizedTempPath == normPath)
            g_handoffs.removeAt(i);
    }
}

int ScreenshotPostPipeline::reapSettledWorkbenchHandoffs(const QString& activeDocPath,
                                                         const QString& pendingAnnotationPath) {
    const QString normActive = janus::core::ScreenshotLibraryStore::normalizePath(activeDocPath);
    const QString normPending = janus::core::ScreenshotLibraryStore::normalizePath(pendingAnnotationPath);

    struct ReapCandidate {
        QString tempPath;
        QString archivedOrigPath;
    };
    QVector<ReapCandidate> candidates;
    {
        std::lock_guard<std::mutex> lock(g_handoffMutex);
        for (int i = int(g_handoffs.size()) - 1; i >= 0; --i) {
            const WorkbenchHandoffEntry& entry = g_handoffs[i];
            if (!entry.openedInDocument || entry.normalizedTempPath.isEmpty())
                continue;
            if ((!normActive.isEmpty() && entry.normalizedTempPath == normActive)
                || (!normPending.isEmpty() && entry.normalizedTempPath == normPending)) {
                continue;
            }
            if (!entry.archiveSettled || entry.hasDeferredUpdate)
                continue;
            if (entry.archiveSucceeded && !entry.archivedRecord.origPath.trimmed().isEmpty()) {
                candidates.push_back(ReapCandidate{entry.normalizedTempPath,
                                                   entry.archivedRecord.origPath});
                g_handoffs.removeAt(i);
            }
        }
    }

    int removedFiles = 0;
    for (const ReapCandidate& c : candidates) {
        if (QFileInfo::exists(c.archivedOrigPath) && isManagedTempScreenshotFile(c.tempPath)) {
            if (QFile::remove(c.tempPath))
                ++removedFiles;
        }
    }
    return removedFiles;
}

std::optional<ScreenshotWorkbenchHandoff> ScreenshotPostPipeline::findWorkbenchHandoff(
    const QString& openPath) {
    const QString normPath = janus::core::ScreenshotLibraryStore::normalizePath(openPath);
    if (normPath.isEmpty())
        return std::nullopt;

    ScreenshotWorkbenchHandoff out;
    {
        std::lock_guard<std::mutex> lock(g_handoffMutex);
        const WorkbenchHandoffEntry* entry = findHandoffByPathLocked(normPath);
        if (!entry)
            return std::nullopt;

        out.handoffId            = entry->handoffId;
        out.archiveJobId         = entry->archiveJobId;
        out.rawBaseImage         = entry->rawBaseImage;
        out.expectedDisplayImage = entry->expectedDisplayImage;
        out.annotationJson       = entry->annotationJson;
        out.libraryRootDir       = entry->libraryRootDir;
        out.databasePath         = entry->databasePath;
        out.archiveSettled       = entry->archiveSettled;
        out.archiveSucceeded     = entry->archiveSucceeded;
        out.archivedRecord       = entry->archivedRecord;
    }

    if (out.archiveSettled && out.archiveSucceeded && out.archivedRecord.id > 0
        && !out.databasePath.trimmed().isEmpty() && QFileInfo::exists(out.databasePath)) {
        janus::core::ScreenshotLibraryStore store(out.databasePath);
        if (store.open()) {
            const auto liveRec = store.recordById(out.archivedRecord.id);
            std::lock_guard<std::mutex> lock(g_handoffMutex);
            WorkbenchHandoffEntry* entry = findHandoffByPathLocked(normPath);
            if (liveRec.has_value()) {
                out.archivedRecord = *liveRec;
                out.annotationJson = liveRec->annotationJson;
                if (entry && entry->handoffId == out.handoffId && !entry->hasDeferredUpdate) {
                    entry->archivedRecord = *liveRec;
                    entry->annotationJson = liveRec->annotationJson;
                }
            } else {
                out.archiveSucceeded = false;
                out.archivedRecord = {};
                if (entry && entry->handoffId == out.handoffId) {
                    entry->archiveSucceeded = false;
                    entry->archivedRecord = {};
                }
            }
        }
    }
    return out;
}

ScreenshotWorkbenchCommitStatus ScreenshotPostPipeline::commitWorkbenchHandoffUpdate(
    const QString& openPath,
    const QString& newAnnotationJson,
    const QImage& newCompositedImage,
    janus::core::ScreenshotRecord* settledRecordOut,
    QString* libraryRootDirOut,
    QString* databasePathOut) {
    const QString normPath = janus::core::ScreenshotLibraryStore::normalizePath(openPath);
    if (normPath.isEmpty())
        return ScreenshotWorkbenchCommitStatus::NotFound;

    quint64                       handoffId = 0;
    janus::core::ScreenshotRecord rec;
    QString                       libRoot;
    QString                       dbPath;
    QImage                        rawBase;
    {
        std::lock_guard<std::mutex> lock(g_handoffMutex);
        WorkbenchHandoffEntry* entry = findHandoffByPathLocked(normPath);
        if (!entry)
            return ScreenshotWorkbenchCommitStatus::NotFound;

        entry->annotationJson = newAnnotationJson;
        if (!newCompositedImage.isNull())
            entry->expectedDisplayImage = newCompositedImage;

        if (entry->archiveJobId > 0 && !entry->archiveSettled) {
            entry->hasDeferredUpdate = true;
            entry->deferredAnnotationJson = newAnnotationJson;
            entry->deferredCompositedImage = newCompositedImage;
            ++entry->deferredSeq;
            return ScreenshotWorkbenchCommitStatus::DeferredPendingArchive;
        }

        if (!entry->archiveSucceeded || entry->archivedRecord.id <= 0
            || entry->databasePath.trimmed().isEmpty()) {
            return ScreenshotWorkbenchCommitStatus::UpdatedLocalOnly;
        }

        handoffId = entry->handoffId;
        rec       = entry->archivedRecord;
        libRoot   = entry->libraryRootDir;
        dbPath    = entry->databasePath;
        rawBase   = entry->rawBaseImage;
    }

    janus::core::ScreenshotLibraryStore store(dbPath);
    if (store.open()) {
        const QString stem = QFileInfo(rec.origPath).completeBaseName();
        const QImage& thumbSrc = newCompositedImage.isNull() ? rawBase : newCompositedImage;
        const QString newThumb = generateThumbnailFile(thumbSrc, libRoot, stem);
        if (store.updateAnnotation(rec.id, newAnnotationJson, newThumb)) {
            rec.annotationJson = newAnnotationJson;
            if (!newThumb.isEmpty())
                rec.thumbPath = newThumb;
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_handoffMutex);
        for (WorkbenchHandoffEntry& entry : g_handoffs) {
            if (entry.handoffId == handoffId) {
                entry.archivedRecord = rec;
                recordCompletedArchiveLocked(entry.archiveJobId, true, rec);
                break;
            }
        }
    }

    if (settledRecordOut)  *settledRecordOut  = rec;
    if (libraryRootDirOut) *libraryRootDirOut = libRoot;
    if (databasePathOut)   *databasePathOut   = dbPath;
    return ScreenshotWorkbenchCommitStatus::SyncedToLibrary;
}

QString ScreenshotPostPipeline::resolveArchivedOrigPathForOpenPath(const QString& openPath) {
    const QString normPath = janus::core::ScreenshotLibraryStore::normalizePath(openPath);
    if (normPath.isEmpty())
        return {};
    std::lock_guard<std::mutex> lock(g_handoffMutex);
    const WorkbenchHandoffEntry* entry = findHandoffByPathLocked(normPath);
    if (entry && entry->archiveSettled && entry->archiveSucceeded)
        return entry->archivedRecord.origPath;
    return {};
}

void ScreenshotPostPipeline::setArchiveWorkerHookForTest(std::function<void()> hook) {
    ensureWorkbenchHandoffPostRoutine();
    std::lock_guard<std::mutex> lock(g_handoffMutex);
    g_archiveWorkerHookForTest = std::move(hook);
}

quint64 ScreenshotPostPipeline::submit(const QImage& rawBaseImage,
                                       const QImage& displayImage,
                                       const ScreenshotArchiveMetadata& metadata,
                                       bool copyToClipboard,
                                       bool archiveToLibrary) {
    const QImage& effectiveDisplay = displayImage.isNull() ? rawBaseImage : displayImage;
    if (effectiveDisplay.isNull())
        return 0;

    if (copyToClipboard) {
        PngClipboardExporter::copyRgbaImageToClipboard(effectiveDisplay);
    }

    if (!archiveToLibrary)
        return 0;

    auto* cfg = d->context ? d->context->config() : nullptr;
    if (cfg && !cfg->get(QStringLiteral("screenshot/library/enabled"), true).toBool())
        return 0;

    ArchiveWorkerJob job;
    job.rawBase        = rawBaseImage.isNull() ? effectiveDisplay : rawBaseImage;
    job.display        = effectiveDisplay;
    job.meta           = metadata;
    job.libraryRootDir = janus::core::ScreenshotLibraryStore::defaultLibraryRootDir(cfg);
    job.dbPath         = janus::core::ScreenshotLibraryStore::defaultDatabasePath(job.libraryRootDir);

    const QString fmtPref = cfg
        ? cfg->get(QStringLiteral("screenshot/library/format"), QStringLiteral("jxl")).toString().trimmed().toLower()
        : QStringLiteral("jxl");
    job.preferredFormat = (fmtPref == QStringLiteral("png"))
        ? janus::core::ScreenshotArchiveFormat::Png
        : janus::core::ScreenshotArchiveFormat::LosslessJxl;
    job.jxlEffort = cfg
        ? std::clamp(cfg->get(QStringLiteral("screenshot/library/jxlEffort"), 2).toInt(), 1, 9)
        : 2;

    if (cfg) {
        job.retention.maxAgeDays = std::max(0, cfg->get(QStringLiteral("screenshot/library/retentionDays"), 0).toInt());
        const int maxGb = std::max(0, cfg->get(QStringLiteral("screenshot/library/maxSpaceGB"), 0).toInt());
        job.retention.maxTotalBytes = static_cast<qint64>(maxGb) * 1024LL * 1024LL * 1024LL;
    }
    if (d->context && d->context->document() && d->context->document()->isOpen()) {
        job.activeOpenPath = d->context->document()->currentPath();
        const QString mappedOrig = resolveArchivedOrigPathForOpenPath(job.activeOpenPath);
        if (!mappedOrig.isEmpty())
            job.activeOpenPath = mappedOrig;
    }

    if (metadata.captureLatencyMs > 0) {
        janus::base::perfCounter("screenshot.hotkey_to_first_frame_ms", metadata.captureLatencyMs);
    }

    const quint64 jobId = g_nextArchiveJobId.fetch_add(1, std::memory_order_relaxed);
    d->inFlight.fetch_add(1, std::memory_order_acq_rel);
    QPointer<ScreenshotPostPipeline> guard(this);
    const QImage imageForIndex = effectiveDisplay;
    const QString dbPathForIndex = job.dbPath;
    (void)QtConcurrent::run(&d->pool, [guard, this, jobId, imageForIndex, dbPathForIndex, job = std::move(job)] {
        ArchiveWorkerOutcome outcome = runArchiveWorker(job, jobId);
        d->inFlight.fetch_sub(1, std::memory_order_acq_rel);
        if (!guard)
            return;
        QMetaObject::invokeMethod(
            guard.data(),
            [guard, jobId, imageForIndex, dbPathForIndex, outcome = std::move(outcome)]() {
                if (!guard)
                    return;
                if (!outcome.ok) {
                    if (guard->d->context && guard->d->context->logger()) {
                        guard->d->context->logger()->warn(
                            "janus.screenshot",
                            QStringLiteral("Failed to archive screenshot: ") + outcome.error);
                    }
                    emit guard->archiveFailed(outcome.error);
                    return;
                }
                const janus::core::ScreenshotRecord latestRec =
                    latestRecordForArchiveJob(jobId, outcome.record);
                if (auto* bus = guard->d->context ? guard->d->context->eventBus() : nullptr) {
                    QVariantMap payload;
                    payload.insert(QStringLiteral("id"), latestRec.id);
                    payload.insert(QStringLiteral("origPath"), latestRec.origPath);
                    payload.insert(QStringLiteral("thumbPath"), latestRec.thumbPath);
                    payload.insert(QStringLiteral("format"), latestRec.format);
                    payload.insert(QStringLiteral("fellBackToPng"), outcome.fellBackToPng);
                    bus->publish(QString::fromLatin1(screenshot_topics::kScreenshotArchived), payload);
                }
                emit guard->archived(latestRec, outcome.fellBackToPng);
                emit guard->jobArchived(jobId, latestRec, outcome.fellBackToPng);

                if (guard->d->shuttingDown.load(std::memory_order_acquire) || latestRec.id <= 0)
                    return;

                auto* localCfg = guard->d->context ? guard->d->context->config() : nullptr;
                auto* svcs = guard->d->context ? guard->d->context->services() : nullptr;

                const bool autoOcrEnabled = !localCfg
                    || localCfg->get(QStringLiteral("screenshot/library/autoOcrIndex"), true).toBool();
                const bool needsOcr = autoOcrEnabled && latestRec.ocrText.trimmed().isEmpty();

                janus::plugin::IOcrService* ocrSvc = (needsOcr && svcs)
                    ? svcs->get<janus::plugin::IOcrService>()
                    : nullptr;
                janus::plugin::IQrCodeService* qrSvc = (needsOcr && svcs)
                    ? svcs->get<janus::plugin::IQrCodeService>()
                    : nullptr;

                const bool syncCfgEnabled = !localCfg
                    || localCfg->get(QStringLiteral("screenshot/cloudSync/enabled"), true).toBool();
                janus::core::IScreenshotCloudSyncProvider* syncProv = (syncCfgEnabled && svcs)
                    ? svcs->get<janus::core::IScreenshotCloudSyncProvider>()
                    : nullptr;
                if (syncProv && !syncProv->isRemoteSyncEnabled())
                    syncProv = nullptr;

                if (!ocrSvc && !qrSvc && !syncProv)
                    return;

                const qint64 recId = latestRec.id;
                guard->d->bgInFlight.fetch_add(1, std::memory_order_acq_rel);
                auto* rawSelf = guard.data();
                (void)QtConcurrent::run(&rawSelf->d->bgIndexPool,
                    [guard, rawSelf, jobId, recId, imageForIndex, dbPathForIndex, ocrSvc, qrSvc, syncProv]() {
                        const auto decInFlight = qScopeGuard([rawSelf] {
                            rawSelf->d->bgInFlight.fetch_sub(1, std::memory_order_acq_rel);
                        });
                        if (QThread* cur = QThread::currentThread()) {
                            cur->setPriority(QThread::LowPriority);
                        }
                        const std::atomic_bool* cancelPtr = &rawSelf->d->cancelBgTasks;
                        if (cancelPtr->load(std::memory_order_acquire))
                            return;

                        bool didOcrUpdate = false;
                        QString combinedText;
                        if (ocrSvc || qrSvc) {
                            QStringList segments;
                            if (ocrSvc && !cancelPtr->load(std::memory_order_acquire)) {
                                const auto ocrRes = ocrSvc->recognize(imageForIndex, {}, cancelPtr);
                                if (ocrRes.ok() && !ocrRes.text.trimmed().isEmpty())
                                    segments.push_back(ocrRes.text.trimmed());
                            }
                            if (qrSvc && !cancelPtr->load(std::memory_order_acquire)) {
                                const auto qrRes = qrSvc->decode(imageForIndex, cancelPtr);
                                if (qrRes.ok()) {
                                    for (const auto& code : qrRes.codes) {
                                        const QString t = code.text.trimmed();
                                        if (!t.isEmpty() && !segments.contains(t))
                                            segments.push_back(t);
                                    }
                                }
                            }
                            combinedText = segments.join(QLatin1Char('\n')).trimmed();
                            if (!cancelPtr->load(std::memory_order_acquire)) {
                                if (!combinedText.isEmpty()) {
                                    janus::core::ScreenshotLibraryStore store(dbPathForIndex);
                                    if (store.open() && store.updateOcrText(recId, combinedText)) {
                                        didOcrUpdate = true;
                                        std::lock_guard<std::mutex> lock(g_handoffMutex);
                                        if (WorkbenchHandoffEntry* entry = findHandoffByJobIdLocked(jobId))
                                            entry->archivedRecord.ocrText = combinedText;
                                        for (CompletedArchiveEntry& c : g_completedArchives) {
                                            if (c.jobId == jobId)
                                                c.record.ocrText = combinedText;
                                        }
                                    }
                                } else {
                                    didOcrUpdate = true; // Completed recognition cleanly (zero text found)
                                }
                            }
                        }

                        bool didSync = false;
                        janus::core::ScreenshotSyncRecordOutcome syncOut;
                        if (syncProv && !cancelPtr->load(std::memory_order_acquire)) {
                            auto nonOwningProv = std::shared_ptr<janus::core::IScreenshotCloudSyncProvider>(
                                syncProv, [](janus::core::IScreenshotCloudSyncProvider*) {});
                            janus::core::ScreenshotCloudSyncCoordinator coord(dbPathForIndex, nonOwningProv);
                            coord.enqueueRecord(recId, /*forceEvenIfSynced=*/false);
                            syncOut = coord.syncRecord(recId, cancelPtr);
                            didSync = !syncOut.cancelled;
                        }

                        if (!guard || cancelPtr->load(std::memory_order_acquire))
                            return;

                        QMetaObject::invokeMethod(
                            guard.data(),
                            [guard, recId, didOcrUpdate, combinedText, didSync, syncOut]() {
                                if (!guard || guard->d->shuttingDown.load(std::memory_order_acquire))
                                    return;
                                auto* bus = guard->d->context ? guard->d->context->eventBus() : nullptr;
                                if (didOcrUpdate) {
                                    if (bus && !combinedText.isEmpty()) {
                                        QVariantMap p;
                                        p.insert(QStringLiteral("id"), recId);
                                        p.insert(QStringLiteral("ocrText"), combinedText);
                                        bus->publish(QString::fromLatin1(screenshot_topics::kScreenshotOcrIndexed), p);
                                    }
                                    emit guard->ocrIndexed(recId, combinedText);
                                }
                                if (didSync) {
                                    if (bus) {
                                        QVariantMap p;
                                        p.insert(QStringLiteral("id"), recId);
                                        p.insert(QStringLiteral("syncState"), static_cast<int>(syncOut.finalState));
                                        p.insert(QStringLiteral("ok"), syncOut.ok);
                                        p.insert(QStringLiteral("deduplicatedBlob"), syncOut.deduplicatedBlob);
                                        bus->publish(QString::fromLatin1(screenshot_topics::kScreenshotSyncChanged), p);
                                    }
                                    emit guard->cloudSyncCompleted(
                                        recId, static_cast<int>(syncOut.finalState),
                                        syncOut.ok, syncOut.deduplicatedBlob);
                                }
                            },
                            Qt::QueuedConnection);
                    });
            },
            Qt::QueuedConnection);
    });
    return jobId;
}

}  // namespace janus::uikit
