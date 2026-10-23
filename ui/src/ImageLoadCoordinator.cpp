#include "ImageLoadCoordinator.h"
#include "TracedImageWorkPermit.h"
#include "UiPerf.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImagePyramid.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageMetadata.h"

#include <QCache>
#include <QDateTime>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QPointer>
#include <QSet>
#include <QScopeGuard>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrentRun>
#include <atomic>
#include <limits>

namespace janus::ui {
namespace {
struct Frame { QImage image; QString exif; };
struct Request {
    QString key, path;
    QSize target;
    ImageLoadCoordinator::FileVersion version;
};
struct Result { Frame frame; bool stale = false; };
struct Job {
    Request request;
    base::PerfContext trace;
    bool foreground = false;
    std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
    QFutureWatcher<Result>* watcher = nullptr;
};
QSize displayTarget(QSize size) {
    size = size.expandedTo(QSize(1, 1));
    if (size.width() > 4096 || size.height() > 4096)
        size.scale(4096, 4096, Qt::KeepAspectRatio);
    return size.expandedTo(QSize(1, 1));
}
Request makeRequest(const QString& path, QSize target) {
    Request request;
    request.path = path;
    request.target = target;
    request.version = ImageLoadCoordinator::fileVersion(path);
    request.key = QStringLiteral("%1:%2:%3:%4:%5:%6")
        .arg(path.size()).arg(path).arg(request.version.bytes).arg(request.version.modified)
        .arg(target.width()).arg(target.height());
    return request;
}
bool sameFile(const Request& request) {
    return ImageLoadCoordinator::fileVersion(request.path) == request.version;
}
Result decode(core::IImageSourceRegistry* sources, const Job& job,
              ImageLoadCoordinator::Resolution resolution, bool readMetadata, const QByteArray& prefix,
              const std::shared_ptr<std::atomic<qint64>>& processing) {
    Result result;
    const auto obsolete = [&] { return job.cancel->load(std::memory_order_acquire); };
    const auto discard = [&] { result.frame = {}; result.stale = true; };
    if (obsolete()) { discard(); return result; }
    const auto decodeEvent = prefix + ".decode";
    base::PerfScope scope(decodeEvent.constData(), job.trace);
    try {
        const auto lane = job.foreground ? base::HeavyWorkLane::Foreground
                                         : base::HeavyWorkLane::Background;
        TracedImageWorkPermit permit(job.cancel.get(), prefix, job.trace, lane);
        if (!permit.acquired() || obsolete() || !sameFile(job.request)) {
            discard(); scope.outcome("cancelled"); return result;
        }
        if (sources) {
            auto stream = sources->open(job.request.path);
            if (obsolete()) { discard(); scope.outcome("cancelled"); return result; }
            if (stream) {
                if (resolution == ImageLoadCoordinator::Resolution::FullResolution)
                    result.frame.image = stream->readFrame(0);
                else {
                    const auto* tiled = dynamic_cast<const core::ITiledImageStream*>(stream.get());
                    const auto pyramid = tiled ? tiled->pyramid(0)
                        : std::shared_ptr<const core::IImagePyramid>{};
                    result.frame.image = pyramid ? core::pyramidPreview(pyramid, job.cancel.get())
                        : stream->readFrameScaled(0, job.request.target);
                }
            }
        }
        const qint64 bytes = result.frame.image.sizeInBytes();
        processing->fetch_add(bytes, std::memory_order_relaxed);
        const auto releaseProcessing = qScopeGuard([&] {
            processing->fetch_sub(bytes, std::memory_order_relaxed);
            base::perfCounter((prefix + ".processing_image_bytes").constData(), processing->load(), job.trace);
        });
        base::perfCounter((prefix + ".processing_image_bytes").constData(), processing->load(), job.trace);
        // Opaque decoder allocations belong to process samples; this counter
        // only knows the returned image, never an estimate of codec buffers.
        // The post-read identity check is the last point at which the codec
        // could have observed a changed file.  Keep it separate from the
        // metadata check below: full-resolution callers normally disable
        // metadata, and repeating the same QFileInfo stat at function exit
        // only adds synchronous file I/O to every decode.
        const bool currentAfterDecode = !obsolete() && sameFile(job.request);
        if (!currentAfterDecode) {
            discard(); scope.outcome("stale"); return result;
        }
        if (readMetadata && !result.frame.image.isNull()) {
            try {
                const auto metadataEvent = prefix + ".metadata";
                base::PerfScope metadataScope(metadataEvent.constData(), job.trace);
                const auto metadata = core::readImageMetadata(job.request.path);
                QStringList parts;
                if (resolution == ImageLoadCoordinator::Resolution::FullResolution) {
                    if (!metadata.exposureTime.isEmpty()) parts << metadata.exposureTime;
                    if (!metadata.fNumber.isEmpty()) parts << metadata.fNumber;
                    if (!metadata.isoSpeed.isEmpty()) parts << (QStringLiteral("ISO ") + metadata.isoSpeed);
                } else {
                    const auto exposure = core::exposureSummary(metadata);
                    if (!exposure.isEmpty()) parts << exposure;
                    if (!metadata.cameraModel.isEmpty()) parts << metadata.cameraModel;
                }
                result.frame.exif = parts.join(QStringLiteral(" · "));
            } catch (...) { /* Metadata is optional; retain a successful frame. */ }
        }
        // Metadata performs additional file I/O, so revalidate after it.  In
        // the common no-metadata path, cancellation is still observed but the
        // already-completed identity check is not repeated.
        if (obsolete() || (readMetadata && !sameFile(job.request))) {
            discard(); scope.outcome("stale");
        }
        else if (result.frame.image.isNull()) scope.outcome("failed");
    } catch (...) { result.frame = {}; scope.outcome("failed"); }
    return result;
}
} // namespace

struct ImageLoadCoordinator::State {
    State(ImageLoadCoordinator* owner, core::IImageSourceRegistry* registry, Options options)
        : owner(owner), sources(registry), options(std::move(options)) {
        this->options.maxActive = qBound(1, this->options.maxActive, 2);
        this->options.maxWanted = qBound(1, this->options.maxWanted, 6);
        this->options.cacheEntries = qMax(0, this->options.cacheEntries);
        this->options.maxAttempts = qBound(1, this->options.maxAttempts, 3);
        this->options.prefetchDelayMs = qMax(0, this->options.prefetchDelayMs);
        this->options.initialPrefetchDelayMs = this->options.initialPrefetchDelayMs < 0
            ? -1 : qMax(0, this->options.initialPrefetchDelayMs);
        activePrefetchDelayMs = this->options.prefetchDelayMs;
        pool.setMaxThreadCount(this->options.maxActive);
        pool.setExpiryTimeout(-1);
        cache.setMaxCost(qMax(0, this->options.cacheBytes));
        prefetchTimer.setSingleShot(true);
        prefetchTimer.setTimerType(Qt::PreciseTimer);
        QObject::connect(&prefetchTimer, &QTimer::timeout, owner, [this] {
            if (stopping || prefetchSequence != sequence) return;
            prefetchReady = true;
            pump(); inventory();
        });
    }
    void record(const char* property, const char* suffix, qint64 value) {
        perf::counter(owner, property, (options.tracePrefix + suffix).constData(), value);
    }
    bool eligible(const Request& request) const {
        return !attempted.contains(request.key) && !cache.contains(request.key)
            && !retries.contains(request.key) && attempts.value(request.key) < options.maxAttempts;
    }
    int queued() const {
        int count = retries.size();
        for (const auto& request : wanted)
            if (eligible(request)) ++count;
        return count;
    }
    void inventory() {
        record("perfCacheBytes", ".cache_accounted_bytes", cache.totalCost());
        record("perfCacheCount", ".cache_count", cache.size());
        record("perfInFlight", ".inflight_paths", jobs.size());
        record("perfQueued", ".queued_paths", queued());
        record("perfPendingBytes", ".pending_delivery_bytes", pending->load());
        record("perfProcessingBytes", ".processing_image_bytes", processing->load());
        emit owner->inventoryChanged();
    }
    void touch(const QString& key) {
        if (!options.cacheEntries) return; // QCache already maintains the byte-bounded LRU.
        cacheOrder.removeAll(key); cacheOrder.append(key);
        // QCache can evict by bytes; remove obsolete order entries as well.
        for (auto it = cacheOrder.begin(); it != cacheOrder.end();)
            if (!cache.contains(*it)) it = cacheOrder.erase(it); else ++it;
        while (options.cacheEntries && cacheOrder.size() > options.cacheEntries)
            cache.remove(cacheOrder.takeFirst());
    }
    void cacheFrame(const QString& key, const Frame& frame) {
        const qint64 bytes = frame.image.sizeInBytes();
        if (bytes > cache.maxCost() || bytes > std::numeric_limits<int>::max()) return;
        if (cache.insert(key, new Frame(frame), qMax(1, int(bytes)))) touch(key);
    }
    bool wantedKey(const QString& key) const {
        for (const auto& request : wanted) if (request.key == key) return true;
        return false;
    }
    void startPrefetchQuietPeriod() {
        if (!activePrefetchDelayMs || stopping || prefetchReady
            || prefetchTimer.isActive() || deliveryDepth) return;
        bool waitingNeighbor = false;
        for (const auto& request : wanted) {
            const bool waiting = retries.contains(request.key) || eligible(request);
            if (primary.contains(request.key)) {
                if (waiting) return;
                for (const auto& job : jobs)
                    if (job->request.key == request.key) return;
            } else if (waiting) waitingNeighbor = true;
        }
        if (!waitingNeighbor) return;
        prefetchSequence = sequence;
        prefetchTimer.start(activePrefetchDelayMs);
    }
    void notifyDrained() {
        if (!stopping || requestDispatchPending || !jobs.isEmpty() || deliveryDepth || notified) return;
        // Futures have been consumed, local delivery frames reset, cache clear.
        notified = true;
        QPointer<ImageLoadCoordinator> guard(owner);
        inventory();
        if (!guard) return;
        if (perf::observing()) owner->setProperty("perfDrained", true);
        base::perfInstant((options.tracePrefix + ".loader_drained").constData(), perf::context(owner));
        emit owner->drained();
    }
    void scheduleRetry(const QString& key) {
        if (stopping || options.maxAttempts <= 1 || retries.contains(key)
            || attempts.value(key) >= options.maxAttempts) return;
        auto* timer = new QTimer(owner);
        timer->setSingleShot(true);
        retries.insert(key, timer);
        QObject::connect(timer, &QTimer::timeout, owner, [this, key, timer] {
            retries.remove(key); timer->deleteLater();
            if (stopping || !wantedKey(key)) return;
            attempted.remove(key);
            pump(); inventory();
        });
        timer->start(qMax(1, options.retryDelayMs));
    }
    void requestPump() {
        if (stopping) return;
        if (!options.deferRequestDispatch) { pump(); return; }
        for (const auto& request : wanted) {
            if (!primary.contains(request.key) || cache.contains(request.key)) continue;
            bool finished = false;
            for (const auto& job : jobs)
                if (job->request.key == request.key && !job->cancel->load()
                    && job->watcher->isFinished()) { finished = true; break; }
            if (!finished) {
                // A missing or still-running current frame keeps parallel
                // prefetch. Only cached/finished primaries defer new neighbors;
                // a finished future is observed without taking its result.
                // Keep any queued callback pending: clearing it here would let
                // interleaved requests enqueue unbounded stale MetaCalls.
                pump(); return;
            }
        }
        if (requestDispatchPending) return;
        requestDispatchPending = true;
        // The owner is the queued callback's lifetime context. No path/token is
        // captured: several same-stack requests share one launch of the latest
        // wanted set. Shutdown clears the pending state before notifying drain.
        QMetaObject::invokeMethod(owner, [this] {
            if (stopping || !requestDispatchPending) return;
            requestDispatchPending = false;
            QPointer<ImageLoadCoordinator> guard(owner);
            pump();
            if (!guard) return;
            inventory();
            if (guard) notifyDrained();
        }, Qt::QueuedConnection);
    }
    void pump() {
        if (stopping) return;
        for (const auto& request : wanted) {
            if (jobs.size() >= options.maxActive) break;
            if (activePrefetchDelayMs && !prefetchReady && !primary.contains(request.key)) continue;
            // A zero-delay first request is useful after the initial spread is
            // visible, but it must not start an opaque neighbor codec before
            // every primary frame of that spread has been delivered. A close
            // from the first imageReady handler can then cancel without
            // waiting for speculative work that was never user-demanded.
            if (initialPrefetchGate && !primary.contains(request.key)) continue;
            if (!eligible(request)) continue;
            bool alreadyRunning = false;
            for (const auto& running : jobs)
                if (running->request.key == request.key) { alreadyRunning = true; break; }
            if (alreadyRunning) continue;
            attempted.insert(request.key);
            ++attempts[request.key];
            auto job = std::make_shared<Job>();
            job->request = request;
            job->foreground = options.foregroundPrimary && primary.contains(request.key);
            job->trace = base::perfNewContext(perf::context(owner));
            job->watcher = new QFutureWatcher<Result>(owner);
            jobs.append(job);
            base::perfInstant((options.tracePrefix + ".decode_submit").constData(), job->trace);
            QObject::connect(job->watcher, &QFutureWatcher<Result>::finished, owner, [this, job] {
                ++deliveryDepth;
                QPointer<ImageLoadCoordinator> guard(owner);
                auto result = job->watcher->future().takeResult();
                const auto deliveryEvent = options.tracePrefix + ".gui_delivery";
                base::PerfScope delivery(deliveryEvent.constData(), job->trace);
                const auto deliveryBytes = result.frame.image.sizeInBytes();
                jobs.removeAll(job);
                job->watcher->deleteLater();
                const bool stale = result.stale || job->cancel->load() || !wantedKey(job->request.key)
                    || !sameFile(job->request);
                bool failedFinal = false;
                if (stopping || stale) {
                    delivery.outcome(stopping ? "cancelled" : "stale"); result.frame = {};
                    // A cancelled request can become wanted again before its
                    // old codec returns. Its replacement needs a new token.
                    if (job->cancel->load()) {
                        attempted.remove(job->request.key);
                        attempts.remove(job->request.key);
                    }
                } else if (result.frame.image.isNull()) {
                    delivery.outcome("failed"); scheduleRetry(job->request.key);
                    failedFinal = !retries.contains(job->request.key);
                } else {
                    attempts.remove(job->request.key);
                    cacheFrame(job->request.key, result.frame);
                }
                const bool publish = !stopping && !stale && primary.contains(job->request.key)
                    && !result.frame.image.isNull();
                if (!publish) result.frame = {};
                pump(); inventory();
                if (!guard) return;
                // A receiver can initiate shutdown while the signal argument
                // still owns pixels. Do not signal drained until it is released.
                // inventoryChanged may replace the request while retaining this
                // frame only as a neighbor. Recheck its current delivery role.
                if (publish && !stopping && wantedKey(job->request.key)
                    && primary.contains(job->request.key)) {
                    perf::setContext(owner, job->trace);
                    emit owner->imageReady(job->request.path, result.frame.image, result.frame.exif);
                } else if (failedFinal && !stopping && wantedKey(job->request.key)
                           && primary.contains(job->request.key)) {
                    emit owner->imageFailed(job->request.path);
                }
                result.frame = {};
                if (!guard) return;
                pending->fetch_sub(deliveryBytes, std::memory_order_relaxed);
                --deliveryDepth;
                // With delayed prefetch, imageReady receivers must return
                // before a quiet period can begin. They may replace the wanted
                // set or shut down while still owning the delivered pixels.
                maybeReleaseInitialPrefetch();
                if (activePrefetchDelayMs || !initialPrefetchGate) pump();
                inventory();
                if (guard) notifyDrained();
            });
            job->watcher->setFuture(QtConcurrent::run(&pool,
                [registry = sources, job, resolution = options.resolution, readMetadata = options.readMetadata,
                 prefix = options.tracePrefix, pending = pending, processing = processing] {
                    base::perfInstant((prefix + ".worker_start").constData(), job->trace);
                    auto result = decode(registry, *job, resolution, readMetadata, prefix, processing);
                    pending->fetch_add(result.frame.image.sizeInBytes(), std::memory_order_relaxed);
                    base::perfCounter((prefix + ".pending_delivery_bytes").constData(), pending->load(), job->trace);
                    base::perfInstant((prefix + ".posted").constData(), job->trace);
                    return result;
                }));
        }
        startPrefetchQuietPeriod();
    }
    void maybeReleaseInitialPrefetch() {
        if (!initialPrefetchGate) return;
        for (const auto& request : wanted) {
            if (!primary.contains(request.key)) continue;
            if (cache.contains(request.key)) continue;
            if (retries.contains(request.key) || eligible(request)) return;
            for (const auto& job : jobs)
                if (job->request.key == request.key) return;
        }
        initialPrefetchGate = false;
    }
    ImageLoadCoordinator* owner;
    core::IImageSourceRegistry* sources;
    Options options;
    QThreadPool pool;
    QCache<QString, Frame> cache;
    QStringList cacheOrder;
    QList<Request> wanted;
    QSet<QString> primary, attempted;
    QHash<QString, int> attempts;
    QHash<QString, QTimer*> retries;
    QTimer prefetchTimer;
    QList<std::shared_ptr<Job>> jobs;
    std::shared_ptr<std::atomic<qint64>> pending = std::make_shared<std::atomic<qint64>>(0);
    std::shared_ptr<std::atomic<qint64>> processing = std::make_shared<std::atomic<qint64>>(0);
    bool stopping = false, notified = false;
    bool requestDispatchPending = false;
    bool prefetchReady = false;
    bool initialPrefetchGate = false;
    int activePrefetchDelayMs = 0;
    int deliveryDepth = 0;
    quint64 sequence = 0;
    quint64 prefetchSequence = 0;
};

ImageLoadCoordinator::ImageLoadCoordinator(core::IImageSourceRegistry* sources, Options options, QObject* parent)
    : QObject(parent), m_state(std::make_unique<State>(this, sources, std::move(options))) {}
ImageLoadCoordinator::FileVersion ImageLoadCoordinator::fileVersion(const QString& path) {
    const QFileInfo info(path);
    return {info.exists() ? info.size() : -1, info.lastModified().toMSecsSinceEpoch()};
}
ImageLoadCoordinator::~ImageLoadCoordinator() {
    // Direct deletion is the last-resort safety net; normal window close drains
    // asynchronously before entering this destructor.
    m_state->stopping = true;
    m_state->requestDispatchPending = false;
    m_state->prefetchTimer.stop();
    for (const auto& job : m_state->jobs) {
        job->cancel->store(true, std::memory_order_release);
        disconnect(job->watcher, nullptr, this, nullptr);
    }
    if (!m_state->jobs.isEmpty()) base::wakeHeavyWorkWaiters();
    m_state->pool.waitForDone();
    for (const auto& job : m_state->jobs) {
        job->watcher->future().takeResult();
        delete job->watcher;
    }
    m_state->jobs.clear(); m_state->wanted.clear(); m_state->cache.clear();
    m_state->pending->store(0); m_state->processing->store(0);
}

void ImageLoadCoordinator::request(const QStringList& paths, const QStringList& neighbors, const QSize& viewport) {
    auto& s = *m_state;
    if (s.stopping) return;
    perf::setContext(this, base::perfNewContext());
    const auto requestEvent = s.options.tracePrefix + ".request";
    base::PerfScope scope(requestEvent.constData(), perf::context(this));
    const bool firstRequest = s.sequence == 0;
    const auto sequence = ++s.sequence;
    s.activePrefetchDelayMs = firstRequest && s.options.initialPrefetchDelayMs >= 0
        ? s.options.initialPrefetchDelayMs : s.options.prefetchDelayMs;
    s.initialPrefetchGate = firstRequest && s.options.initialPrefetchDelayMs >= 0;
    s.prefetchTimer.stop(); s.prefetchReady = false;
    s.wanted.clear(); s.primary.clear(); s.attempted.clear();
    const QSize target = s.options.resolution == Resolution::FullResolution ? QSize() : displayTarget(viewport);
    const auto append = [&](const QStringList& entries, bool primary) {
        for (const auto& path : entries) {
            if (path.isEmpty() || s.wanted.size() >= s.options.maxWanted) continue;
            const auto request = makeRequest(path, target);
            if (primary) s.primary.insert(request.key);
            if (!s.wantedKey(request.key)) s.wanted.append(request);
        }
    };
    append(paths, true); append(neighbors, false);
    for (auto it = s.retries.begin(); it != s.retries.end();)
        if (!s.wantedKey(it.key())) { delete it.value(); it = s.retries.erase(it); } else ++it;
    for (auto it = s.attempts.begin(); it != s.attempts.end();)
        if (!s.wantedKey(it.key()) || s.options.maxAttempts == 1) it = s.attempts.erase(it); else ++it;
    bool cancelled = false;
    for (const auto& job : s.jobs) {
        if (!s.wantedKey(job->request.key)) {
            job->cancel->store(true, std::memory_order_release);
            cancelled = true;
        }
        else s.attempted.insert(job->request.key);
    }
    if (cancelled) base::wakeHeavyWorkWaiters();
    QList<QPair<QString, Frame>> hits;
    for (const auto& request : s.wanted) {
        if (const auto* frame = s.cache.object(request.key)) {
            if (s.primary.contains(request.key)) hits.append({request.path, *frame});
            s.touch(request.key);
        }
    }
    QPointer<ImageLoadCoordinator> guard(this);
    ++s.deliveryDepth;
    s.requestPump(); s.inventory();
    if (!guard) return;
    for (const auto& hit : hits) {
        if (s.stopping || s.sequence != sequence) break;
        emit imageReady(hit.first, hit.second.image, hit.second.exif);
        if (!guard) return;
        if (guard->m_state->stopping || guard->m_state->sequence != sequence) break;
    }
    hits.clear();
    --s.deliveryDepth;
    s.maybeReleaseInitialPrefetch();
    if (s.activePrefetchDelayMs || !s.initialPrefetchGate) s.requestPump();
    s.notifyDrained();
}
bool ImageLoadCoordinator::busy() const {
    return m_state->requestDispatchPending || !m_state->jobs.isEmpty() || !m_state->retries.isEmpty() || m_state->deliveryDepth
        || (m_state->activePrefetchDelayMs && m_state->queued());
}
qint64 ImageLoadCoordinator::cacheBytes() const { return m_state->cache.totalCost(); }
qint64 ImageLoadCoordinator::pendingBytes() const { return m_state->pending->load(); }
int ImageLoadCoordinator::activeCount() const { return m_state->jobs.size(); }
int ImageLoadCoordinator::queuedCount() const { return m_state->queued(); }
QImage ImageLoadCoordinator::cachedFullFrame(const QString& path) const {
    auto& s = *m_state;
    if (s.stopping || s.options.resolution != Resolution::FullResolution) return {};
    const auto key = makeRequest(path, {}).key;
    if (const auto* frame = s.cache.object(key)) {
        const auto image = frame->image;
        s.touch(key);
        return image;
    }
    return {};
}
bool ImageLoadCoordinator::containsFullFrame(const QString& path) const {
    const auto& s = *m_state;
    return !s.stopping && s.options.resolution == Resolution::FullResolution
        && s.cache.contains(makeRequest(path, {}).key);
}
QImage ImageLoadCoordinator::decodeFullFrame(const QString& path) {
    auto& s = *m_state;
    if (s.stopping || s.options.resolution != Resolution::FullResolution) return {};
    const auto request = makeRequest(path, {});
    if (const auto* frame = s.cache.object(request.key)) {
        const auto image = frame->image;
        s.touch(request.key);
        return image;
    }
    QPointer<ImageLoadCoordinator> guard(this);
    ++s.deliveryDepth;
    const auto finishDelivery = qScopeGuard([guard] {
        if (!guard) return;
        --guard->m_state->deliveryDepth;
        guard->m_state->notifyDrained();
    });
    QImage image;
    if (s.sources) {
        if (auto stream = s.sources->open(path)) image = stream->readFrame(0);
    }
    // The key is captured before open/read. A changed file must never associate
    // old pixels with its new version, even if a caller invokes this legacy API.
    if (!guard || s.stopping) return {};
    if (!image.isNull() && sameFile(request)) s.cacheFrame(request.key, {image, {}});
    s.inventory();
    if (!guard || s.stopping) return {};
    return image;
}
void ImageLoadCoordinator::shutdown() {
    auto& s = *m_state;
    if (s.stopping) return;
    s.stopping = true;
    s.requestDispatchPending = false;
    s.prefetchTimer.stop();
    base::perfInstant((s.options.tracePrefix + ".shutdown").constData(), perf::context(this));
    for (const auto& job : s.jobs) job->cancel->store(true, std::memory_order_release);
    if (!s.jobs.isEmpty()) base::wakeHeavyWorkWaiters();
    qDeleteAll(s.retries); s.retries.clear(); s.attempts.clear();
    s.wanted.clear(); s.primary.clear(); s.attempted.clear(); s.cache.clear(); s.cacheOrder.clear();
    QPointer<ImageLoadCoordinator> guard(this);
    s.inventory();
    if (guard) s.notifyDrained();
}
} // namespace janus::ui
