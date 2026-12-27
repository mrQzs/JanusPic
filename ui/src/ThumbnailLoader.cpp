#include "ThumbnailLoader.h"
#include "TracedImageWorkPermit.h"
#include "UiPerf.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"
#include "janus/core/SystemThumbnailer.h"

#include <QDeadlineTimer>
#include <QDebug>
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QScopeGuard>
#include <QSemaphore>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>

namespace janus::ui {
namespace {
struct Counters {
    Counters() : deliverySlots(base::heavyWorkLimit()), session(base::perfSessionId()) {}
    void add(std::atomic<qint64>& counter, qint64 delta, const char* event,
             base::PerfContext trace) {
        const qint64 value = counter.fetch_add(delta, std::memory_order_relaxed) + delta;
        if (session) base::perfCounterForSession(event, value, trace, session);
    }
    QSemaphore deliverySlots;
    const quint64 session;
    std::atomic<qint64> queued{0}, active{0}, pending{0}, workingBytes{0}, pendingBytes{0};
    std::atomic<qint64> delivering{0}, guiBytes{0};
    std::atomic<int> poolInFlight{0};
};

struct PoolFlightLease {
    explicit PoolFlightLease(std::shared_ptr<Counters> c) : counters(std::move(c)) {
        counters->poolInFlight.fetch_add(1, std::memory_order_relaxed);
    }
    ~PoolFlightLease() {
        counters->poolInFlight.fetch_sub(1, std::memory_order_relaxed);
    }
    PoolFlightLease(const PoolFlightLease&) = delete;
    PoolFlightLease& operator=(const PoolFlightLease&) = delete;
    std::shared_ptr<Counters> counters;
};

struct Request {
    Request(std::shared_ptr<Counters> counters, QString path, int edge, quint64 generation,
            base::PerfContext trace)
        : counters(std::move(counters)), path(std::move(path)), edge(edge),
          generation(generation), trace(trace) {
        this->counters->add(this->counters->queued, 1, "ui.thumbnail.queued_tasks", trace);
    }
    ~Request() {
        dequeue();
        discard();
    }
    void dequeue() {
        if (queued.exchange(false, std::memory_order_relaxed))
            counters->add(counters->queued, -1, "ui.thumbnail.queued_tasks", trace);
    }
    void cancel() {
        cancelled.store(true, std::memory_order_release);
        if (dispatched) base::wakeHeavyWorkWaiters();
        else dequeue();
        // The event captures the request, not a QImage. An invalidation can
        // release a posted image even while the GUI has not processed its event.
        discard();
    }
    void discard() {
        std::lock_guard lock(mutex);
        clearImageLocked();
        // An active decode retains its credit until it has released its locals.
        // Only a completed result is immediately reclaimable by the GUI.
        if (!running) releaseSlotLocked();
    }
    bool acquireSlot() {
        base::PerfScope wait("ui.thumbnail.delivery_slot_wait", trace);
        while (!cancelled.load(std::memory_order_acquire)) {
            if (!counters->deliverySlots.tryAcquire(1, 50)) continue;
            std::lock_guard lock(mutex);
            if (cancelled.load(std::memory_order_acquire)) {
                counters->deliverySlots.release();
                wait.outcome("cancelled");
                return false;
            }
            ownsSlot = true;
            running = true;
            return true;
        }
        wait.outcome("cancelled");
        return false;
    }
    bool complete(QImage image) {
        std::lock_guard lock(mutex);
        running = false;
        if (cancelled.load(std::memory_order_acquire)) {
            image = {};
            releaseSlotLocked();
            return false;
        }
        result = std::move(image);
        pending = true; // Failed work also needs exactly one GUI notification.
        counters->add(counters->pending, 1, "ui.thumbnail.pending_deliveries", trace);
        counters->add(counters->pendingBytes, result.sizeInBytes(),
                      "ui.thumbnail.pending_delivery_bytes", trace);
        return true;
    }
    void finishCancelled() {
        std::lock_guard lock(mutex);
        running = false;
        clearImageLocked();
        releaseSlotLocked();
    }
    QImage take() {
        std::lock_guard lock(mutex);
        QImage image = result;
        clearImageLocked();
        releaseSlotLocked();
        return image;
    }
    void clearImageLocked() {
        if (!pending) return;
        counters->add(counters->pendingBytes, -result.sizeInBytes(),
                      "ui.thumbnail.pending_delivery_bytes", trace);
        result = {};
        pending = false;
        counters->add(counters->pending, -1, "ui.thumbnail.pending_deliveries", trace);
    }
    void releaseSlotLocked() {
        if (ownsSlot) { ownsSlot = false; counters->deliverySlots.release(); }
    }

    const std::shared_ptr<Counters> counters;
    const QString path;
    const int edge;
    const quint64 generation;
    const base::PerfContext trace;
    std::atomic_bool cancelled{false}, queued{true};
    bool dispatched = false;
    std::mutex mutex;
    QImage result;
    bool pending = false, ownsSlot = false, running = false;
};

// Only buffers visible to this loader are counted. Codec-owned temporary
// allocations remain in process memory metrics instead of invented estimates.
struct WorkingImages {
    explicit WorkingImages(const std::shared_ptr<Request>& request) : request(request) {}
    ~WorkingImages() { set(0); }
    void set(qint64 value) {
        request->counters->add(request->counters->workingBytes, value - bytes,
                              "ui.thumbnail.working_image_bytes", request->trace);
        bytes = value;
    }
    const std::shared_ptr<Request>& request;
    qint64 bytes = 0;
};

QImage decode(core::IImageSourceRegistry* registry, const std::shared_ptr<Request>& request) {
    const auto cancelled = [&] { return request->cancelled.load(std::memory_order_acquire); };
    if (cancelled() || !request->acquireSlot()) return {};
    TracedImageWorkPermit permit(&request->cancelled, "ui.thumbnail", request->trace);
    if (!permit.acquired() || cancelled()) return {};
    WorkingImages working(request);
    const auto shellFallback = [&]() {
        if (cancelled()) return QImage{};
        base::PerfScope fallback("ui.thumbnail.system_fallback", request->trace);
        QImage image = core::SystemThumbnailer::load(request->path, request->edge);
        if (image.isNull()) fallback.outcome("failed");
        working.set(image.sizeInBytes());
        if (!image.isNull() && request->edge > 0 &&
            (image.width() > request->edge || image.height() > request->edge)) {
            image = image.scaled(request->edge, request->edge, Qt::KeepAspectRatio,
                                 Qt::FastTransformation);
            working.set(image.sizeInBytes());
        }
        return image;
    };
    std::unique_ptr<core::IImageStream> stream;
    {
        base::PerfScope open("ui.thumbnail.open", request->trace);
        stream = registry->open(request->path);
        if (!stream) open.outcome("failed");
    }
    // Opening a file may itself be an uninterruptible codec operation.
    if (cancelled()) return {};
    if (!stream) return shellFallback();
    QImage thumb;
    const QSize full = stream->size();
    if (cancelled()) return {};
    if (request->edge > 0 && full.isValid() &&
        (full.width() > request->edge || full.height() > request->edge)) {
        const QSize target = full.scaled(request->edge, request->edge, Qt::KeepAspectRatio);
        base::PerfScope read("ui.thumbnail.scaled_decode", request->trace);
        thumb = stream->readFrameScaled(0, target);
        if (thumb.isNull()) read.outcome("failed");
        working.set(thumb.sizeInBytes());
    } else {
        QImage image;
        {
            base::PerfScope read("ui.thumbnail.decode", request->trace);
            image = stream->readFrame(0);
            if (image.isNull()) read.outcome("failed");
        }
        working.set(image.sizeInBytes());
        if (cancelled()) return {};
        if (!image.isNull() && request->edge > 0) {
            base::PerfScope scale("ui.thumbnail.scale", request->trace, image.sizeInBytes());
            thumb = image.scaled(request->edge, request->edge, Qt::KeepAspectRatio,
                                 Qt::SmoothTransformation);
            working.set(image.sizeInBytes() +
                        (image.constBits() == thumb.constBits() ? 0 : thumb.sizeInBytes()));
        } else {
            thumb = std::move(image);
        }
    }
    if (cancelled()) return {};
    if (thumb.isNull()) return shellFallback();
    return thumb;
}
} // namespace

struct ThumbnailLoader::State {
    static constexpr int kGatePollMs = 25;
    static constexpr int kStarvationCapMs = 1000;

    State(ThumbnailLoader* owner, core::IImageSourceRegistry* registry)
        : owner(owner), registry(registry), pendingTimer(owner) {
        pool.setMaxThreadCount(base::heavyWorkLimit());
        pendingTimer.setSingleShot(true);
        QObject::connect(&pendingTimer, &QTimer::timeout, owner, [this] {
            pumpPendingDispatch();
        });
    }
    bool hasDispatchControl() const {
        return static_cast<bool>(dispatchGate) || !deferDeadline.hasExpired();
    }
    void report() {
        perf::counter(owner, "perfInFlight", "ui.thumbnail.inflight_paths", requests.size());
        if (!perf::observing()) return;
        const auto state = owner->workState();
        owner->setProperty("perfQueuedTasks", state.queuedTasks);
        owner->setProperty("perfActiveTasks", state.activeTasks);
        owner->setProperty("perfPendingDeliveries", state.pendingDeliveries);
        owner->setProperty("perfWorkingImageBytes", state.workingImageBytes);
        owner->setProperty("perfPendingDeliveryBytes", state.pendingDeliveryBytes);
        owner->setProperty("perfGuiDeliveryImages", state.guiDeliveryImages);
        owner->setProperty("perfGuiDeliveryBytes", state.guiDeliveryBytes);
    }
    void submitToPool(const std::shared_ptr<Request>& request) {
        request->dispatched = true;
        auto lease = std::make_shared<PoolFlightLease>(counters);
        base::perfInstant("ui.thumbnail.submit", request->trace, qint64(request->generation));
        pool.start([owner = this->owner, registry = this->registry, request,
                    lease = std::move(lease)]() mutable {
            const auto& counters = request->counters;
            counters->add(counters->active, 1, "ui.thumbnail.active_tasks", request->trace);
            request->dequeue();
            {
                const auto active = qScopeGuard([&] {
                    counters->add(counters->active, -1, "ui.thumbnail.active_tasks", request->trace);
                });
                base::perfInstant("ui.thumbnail.worker_start", request->trace);
                base::PerfScope work("ui.thumbnail.work", request->trace);
                QImage thumb;
                try { thumb = decode(registry, request); }
                catch (const std::exception& error) {
                    qWarning() << "Thumbnail decode threw for" << request->path << ':' << error.what();
                } catch (...) {
                    qWarning() << "Thumbnail decode threw an unknown exception for" << request->path;
                }
                if (request->cancelled.load(std::memory_order_acquire)) {
                    work.outcome("cancelled");
                    thumb = {};
                    request->finishCancelled();
                } else {
                    if (thumb.isNull()) work.outcome("failed");
                    if (!request->complete(std::move(thumb))) work.outcome("cancelled");
                }
            }
            lease.reset();
            base::perfInstant("ui.thumbnail.posted", request->trace);
            QMetaObject::invokeMethod(owner, [owner, request] { owner->m_state->deliver(request); },
                                      Qt::QueuedConnection);
        });
    }
    void prunePendingFront() {
        while (!pendingOrder.isEmpty()) {
            const auto it = requests.constFind(pendingOrder.first());
            if (it == requests.cend() || it.value()->dispatched ||
                it.value()->cancelled.load(std::memory_order_acquire)) {
                pendingOrder.removeFirst();
                continue;
            }
            break;
        }
    }
    void pumpPendingDispatch() {
        if (stopping) {
            pendingTimer.stop();
            pendingOrder.clear();
            return;
        }
        prunePendingFront();
        if (pendingOrder.isEmpty()) {
            pendingTimer.stop();
            starvationArmed = false;
            return;
        }
        const qint64 remainingDefer = deferDeadline.remainingTime();
        if (remainingDefer > 0) {
            if (!pendingTimer.isActive() || pendingTimer.remainingTime() > remainingDefer)
                pendingTimer.start(int(remainingDefer));
            return;
        }
        const bool gateBlocked = dispatchGate && !dispatchGate();
        if (gateBlocked) {
            if (!starvationArmed) {
                starvationArmed = true;
                gateStarvationDeadline = QDeadlineTimer(kStarvationCapMs);
            }
            if (!gateStarvationDeadline.hasExpired()) {
                if (!pendingTimer.isActive()) pendingTimer.start(kGatePollMs);
                return;
            }
        }
        const int poolCap = std::max(1, base::heavyWorkLimit());
        const int inFlight = counters->poolInFlight.load(std::memory_order_relaxed);
        const int freePoolSlots = std::max(0, poolCap - inFlight);
        if (freePoolSlots <= 0) return;

        int budget = freePoolSlots;
        if (dispatchGate) {
            const int freePermits = gateBlocked ? 1 : std::max(1, base::availableHeavyWorkPermits());
            budget = std::min(freePoolSlots, freePermits);
        }
        int dispatchedNow = 0;
        while (dispatchedNow < budget && !pendingOrder.isEmpty()) {
            const QString path = pendingOrder.takeFirst();
            const auto it = requests.constFind(path);
            if (it == requests.cend() || it.value()->dispatched ||
                it.value()->cancelled.load(std::memory_order_acquire))
                continue;
            submitToPool(it.value());
            ++dispatchedNow;
        }
        if (dispatchedNow > 0) starvationArmed = false;
        prunePendingFront();
        if (pendingOrder.isEmpty()) {
            pendingTimer.stop();
        } else if (counters->poolInFlight.load(std::memory_order_relaxed) == 0 &&
                   !pendingTimer.isActive()) {
            pendingTimer.start(kGatePollMs);
        }
    }
    void invalidate() {
        ++generation;
        pendingTimer.stop();
        pendingOrder.clear();
        starvationArmed = false;
        // Mark every token before freeing any delivery credit. Otherwise a
        // waiting old task could take a just-released credit while we are still
        // walking the request map and begin another avoidable file read.
        bool wakePoolWaiters = false;
        for (const auto& request : requests) {
            request->cancelled.store(true, std::memory_order_release);
            if (request->dispatched) wakePoolWaiters = true;
            else request->dequeue();
        }
        if (wakePoolWaiters) base::wakeHeavyWorkWaiters();
        for (const auto& request : requests) request->discard();
        pool.clear();
        requests.clear();
        report();
    }
    void notifyDrained() {
        if (stopping && !drainNotified && !owner->busy()) {
            drainNotified = true;
            if (perf::observing()) owner->setProperty("perfDrained", true);
            base::perfInstant("ui.thumbnail.loader_drained", perf::context(owner));
            emit owner->drained();
        }
    }
    void deliver(const std::shared_ptr<Request>& request) {
        base::PerfScope scope("ui.thumbnail.gui_delivery", request->trace);
        const auto current = requests.constFind(request->path);
        if (stopping || request->cancelled.load(std::memory_order_acquire) ||
            request->generation != generation || current == requests.cend() ||
            current.value() != request) {
            scope.outcome(stopping ? "cancelled" : "stale");
            request->discard();
            base::perfInstant("ui.thumbnail.stale_delivery", request->trace);
            report();
            notifyDrained();
            if (!stopping && !pendingOrder.isEmpty()) pumpPendingDispatch();
            return;
        }
        const auto reqCounters = request->counters;
        const QPointer<ThumbnailLoader> liveOwner(owner);
        qint64 deliveryBytes = 0;
        reqCounters->add(reqCounters->delivering, 1, "ui.thumbnail.gui_delivery_images", request->trace);
        // Declared before image so its backing is released before the counters
        // reach zero. Receivers may synchronously close or delete the loader.
        const auto delivered = qScopeGuard([&, reqCounters, liveOwner] {
            reqCounters->add(reqCounters->guiBytes, -deliveryBytes,
                             "ui.thumbnail.gui_delivery_image_bytes", request->trace);
            reqCounters->add(reqCounters->delivering, -1,
                             "ui.thumbnail.gui_delivery_images", request->trace);
            if (liveOwner) {
                liveOwner->m_state->report();
                liveOwner->m_state->notifyDrained();
                if (!liveOwner->m_state->stopping && !liveOwner->m_state->pendingOrder.isEmpty())
                    liveOwner->m_state->pumpPendingDispatch();
            }
        });
        QImage image = request->take();
        deliveryBytes = image.sizeInBytes();
        reqCounters->add(reqCounters->guiBytes, deliveryBytes,
                         "ui.thumbnail.gui_delivery_image_bytes", request->trace);
        requests.remove(request->path);
        report();
        // Emit last: a receiver may invalidate or destroy the loader.
        if (!image.isNull()) emit owner->ready(request->path, image);
        else { scope.outcome("failed"); emit owner->failed(request->path); }
    }

    ThumbnailLoader* owner;
    core::IImageSourceRegistry* registry;
    QThreadPool pool;
    QTimer pendingTimer;
    std::function<bool()> dispatchGate;
    QDeadlineTimer deferDeadline{0};
    QDeadlineTimer gateStarvationDeadline{0};
    QStringList pendingOrder;
    bool starvationArmed = false;
    std::shared_ptr<Counters> counters = std::make_shared<Counters>();
    QHash<QString, std::shared_ptr<Request>> requests;
    quint64 generation = 0;
    bool stopping = false, drainNotified = false;
};

ThumbnailLoader::ThumbnailLoader(core::IImageSourceRegistry* registry, QObject* parent)
    : QObject(parent), m_state(std::make_unique<State>(this, registry)) {}

ThumbnailLoader::~ThumbnailLoader() {
    base::PerfScope drain("ui.thumbnail.destroy_drain", perf::context(this));
    m_state->stopping = true;
    m_state->invalidate();
    // Registry lifetime cannot end while an uninterruptible codec still runs.
    // Normal window close uses shutdown()/drained() to keep this off the UI path.
    m_state->pool.waitForDone();
}

void ThumbnailLoader::setDispatchGate(std::function<bool()> canDispatch) {
    m_state->dispatchGate = std::move(canDispatch);
    if (!m_state->stopping && !m_state->pendingOrder.isEmpty())
        m_state->pumpPendingDispatch();
}

void ThumbnailLoader::deferDispatch(int settleMs) {
    if (m_state->stopping) return;
    if (settleMs <= 0) {
        m_state->deferDeadline = QDeadlineTimer(0);
        if (!m_state->pendingOrder.isEmpty()) m_state->pumpPendingDispatch();
        return;
    }
    m_state->deferDeadline = QDeadlineTimer(settleMs);
    m_state->starvationArmed = true;
    m_state->gateStarvationDeadline = QDeadlineTimer(std::max(settleMs + 900, State::kStarvationCapMs));
    m_state->pendingTimer.start(settleMs);
}

void ThumbnailLoader::clearPending() {
    base::perfInstant("ui.thumbnail.cancel_generation", perf::context(this),
                      qint64(m_state->generation));
    m_state->invalidate();
}

void ThumbnailLoader::retainRequests(const QSet<QString>& wanted) {
    // Mark all obsolete requests before releasing any image/credit, so another
    // obsolete waiter cannot start I/O using a credit freed by this operation.
    bool wakePoolWaiters = false;
    for (const auto& request : m_state->requests)
        if (!wanted.contains(request->path)) {
            request->cancelled.store(true, std::memory_order_release);
            if (request->dispatched) wakePoolWaiters = true;
        }
    if (wakePoolWaiters) base::wakeHeavyWorkWaiters();
    for (auto it = m_state->requests.begin(); it != m_state->requests.end();) {
        if (wanted.contains(it.key())) { ++it; continue; }
        base::perfInstant("ui.thumbnail.cancel_not_visible", it.value()->trace);
        if (!it.value()->dispatched) it.value()->dequeue();
        it.value()->discard();
        it = m_state->requests.erase(it);
    }
    if (!m_state->pendingOrder.isEmpty()) {
        m_state->pendingOrder.erase(
            std::remove_if(m_state->pendingOrder.begin(), m_state->pendingOrder.end(),
                           [&](const QString& p) { return !wanted.contains(p); }),
            m_state->pendingOrder.end());
        if (m_state->pendingOrder.isEmpty()) {
            m_state->pendingTimer.stop();
            m_state->starvationArmed = false;
        }
    }
    // Queued lambdas retain only small request metadata; cancelled ones check
    // their token before quota acquisition or opening a file. Clearing the pool
    // wholesale would also drop queued survivors and lose their completion.
    m_state->report();
    m_state->notifyDrained();
}

void ThumbnailLoader::shutdown() {
    if (m_state->stopping) return;
    m_state->stopping = true;
    base::perfInstant("ui.thumbnail.shutdown", perf::context(this));
    m_state->invalidate();
    m_state->notifyDrained();
}

ThumbnailLoader::WorkState ThumbnailLoader::workState() const {
    const auto& c = *m_state->counters;
    return {c.queued.load(std::memory_order_relaxed), c.active.load(std::memory_order_relaxed),
            c.pending.load(std::memory_order_relaxed), c.workingBytes.load(std::memory_order_relaxed),
            c.pendingBytes.load(std::memory_order_relaxed), c.delivering.load(std::memory_order_relaxed),
            c.guiBytes.load(std::memory_order_relaxed)};
}

bool ThumbnailLoader::busy() const {
    const auto state = workState();
    return state.queuedTasks || state.activeTasks || state.pendingDeliveries ||
           state.workingImageBytes || state.pendingDeliveryBytes || state.guiDeliveryImages ||
           state.guiDeliveryBytes;
}

void ThumbnailLoader::request(const QString& path, int edgePx) {
    if (m_state->stopping || path.isEmpty() || !m_state->registry) return;
    const auto old = m_state->requests.constFind(path);
    if (old != m_state->requests.cend()) {
        if (old.value()->edge == edgePx) return;
        old.value()->cancel();
        m_state->pendingOrder.removeAll(path);
    }
    const auto trace = base::perfNewContext(perf::context(this));
    auto request = std::make_shared<Request>(m_state->counters, path, edgePx,
                                              m_state->generation, trace);
    m_state->requests.insert(path, request);
    m_state->report();
    if (!m_state->hasDispatchControl() && m_state->pendingOrder.isEmpty()) {
        m_state->submitToPool(request);
        return;
    }
    m_state->pendingOrder.append(path);
    m_state->pumpPendingDispatch();
}

} // namespace janus::ui
