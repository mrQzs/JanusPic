#include "janus/uikit/ScreenshotPostPipeline.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/uikit/PngClipboardExporter.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImageWriter>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>
#include <QVariantMap>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>

namespace janus::uikit {

namespace {

std::atomic<quint64> g_archiveFileSeq{1};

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
    int                             jxlEffort = 4;
    janus::core::ScreenshotRetentionPolicy retention;
    QString                         activeOpenPath;
};

struct ArchiveWorkerOutcome {
    bool                            ok = false;
    bool                            fellBackToPng = false;
    janus::core::ScreenshotRecord   record;
    QString                         error;
};

ArchiveWorkerOutcome runArchiveWorker(const ArchiveWorkerJob& job) {
    janus::base::HeavyWorkPermit permit;
    ArchiveWorkerOutcome out;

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
        return out;
    }

    const QString thumbsDir = QDir(job.libraryRootDir).absoluteFilePath(QStringLiteral(".thumbs"));
    const QImage& thumbSrc = job.display.isNull() ? job.rawBase : job.display;
    const QString thumbPath = generateWebpThumbnailAtomically(thumbSrc, thumbsDir, stem);

    janus::core::ScreenshotLibraryStore store(job.dbPath);
    QString dbErr;
    if (!store.open(&dbErr)) {
        // Attempt self-healing rebuild if DB was corrupted on disk (FM-06).
        if (!store.rebuildFromArchiveDir(job.libraryRootDir, nullptr, &dbErr)) {
            out.error = dbErr;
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
    rec.tags           = job.meta.tags;
    rec.annotationJson = job.meta.annotationJson;
    rec.syncState      = static_cast<int>(janus::core::ScreenshotSyncState::LocalOnly);

    if (store.insertRecord(rec, &dbErr) <= 0) {
        out.error = dbErr;
        return out;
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
    }

    janus::core::ICoreContext* context = nullptr;
    QThreadPool                pool;
    std::atomic<int>           inFlight{0};
};

ScreenshotPostPipeline::ScreenshotPostPipeline(janus::core::ICoreContext* context,
                                               QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(context)) {}

ScreenshotPostPipeline::~ScreenshotPostPipeline() {
    waitForIdle();
}

bool ScreenshotPostPipeline::isBusy() const noexcept {
    return d->inFlight.load(std::memory_order_acquire) > 0;
}

void ScreenshotPostPipeline::waitForIdle() {
    d->pool.waitForDone();
}

void ScreenshotPostPipeline::submit(const QImage& rawBaseImage,
                                    const QImage& displayImage,
                                    const ScreenshotArchiveMetadata& metadata,
                                    bool copyToClipboard,
                                    bool archiveToLibrary) {
    const QImage& effectiveDisplay = displayImage.isNull() ? rawBaseImage : displayImage;
    if (effectiveDisplay.isNull())
        return;

    if (copyToClipboard) {
        PngClipboardExporter::copyRgbaImageToClipboard(effectiveDisplay);
    }

    if (!archiveToLibrary)
        return;

    auto* cfg = d->context ? d->context->config() : nullptr;
    if (cfg && !cfg->get(QStringLiteral("screenshot/library/enabled"), true).toBool())
        return;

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
        ? std::clamp(cfg->get(QStringLiteral("screenshot/library/jxlEffort"), 4).toInt(), 1, 9)
        : 4;

    if (cfg) {
        job.retention.maxAgeDays = std::max(0, cfg->get(QStringLiteral("screenshot/library/retentionDays"), 0).toInt());
        const int maxGb = std::max(0, cfg->get(QStringLiteral("screenshot/library/maxSpaceGB"), 0).toInt());
        job.retention.maxTotalBytes = static_cast<qint64>(maxGb) * 1024LL * 1024LL * 1024LL;
    }
    if (d->context && d->context->document() && d->context->document()->isOpen()) {
        job.activeOpenPath = d->context->document()->currentPath();
    }

    if (metadata.captureLatencyMs > 0) {
        janus::base::perfCounter("screenshot.hotkey_to_first_frame_ms", metadata.captureLatencyMs);
    }

    d->inFlight.fetch_add(1, std::memory_order_acq_rel);
    QPointer<ScreenshotPostPipeline> guard(this);
    (void)QtConcurrent::run(&d->pool, [guard, this, job = std::move(job)] {
        ArchiveWorkerOutcome outcome = runArchiveWorker(job);
        d->inFlight.fetch_sub(1, std::memory_order_acq_rel);
        if (!guard)
            return;
        QMetaObject::invokeMethod(
            guard.data(),
            [guard, outcome = std::move(outcome)]() {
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
                if (auto* bus = guard->d->context ? guard->d->context->eventBus() : nullptr) {
                    QVariantMap payload;
                    payload.insert(QStringLiteral("id"), outcome.record.id);
                    payload.insert(QStringLiteral("origPath"), outcome.record.origPath);
                    payload.insert(QStringLiteral("thumbPath"), outcome.record.thumbPath);
                    payload.insert(QStringLiteral("format"), outcome.record.format);
                    payload.insert(QStringLiteral("fellBackToPng"), outcome.fellBackToPng);
                    bus->publish(QString::fromLatin1(screenshot_topics::kScreenshotArchived), payload);
                }
                emit guard->archived(outcome.record, outcome.fellBackToPng);
            },
            Qt::QueuedConnection);
    });
}

}  // namespace janus::uikit
