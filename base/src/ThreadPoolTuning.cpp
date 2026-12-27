#include "janus/base/ThreadPoolTuning.h"
#include "janus/base/PerfTrace.h"
#include "HeavyWorkQueue.h"

#include <QDebug>
#include <QScopeGuard>
#include <QThread>
#include <QThreadPool>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace janus::base {

namespace {

thread_local int g_heavyPermitDepth = 0;

struct HeavyBudget {
    std::mutex mutex;
    std::condition_variable changed;
    detail::HeavyWorkQueue queue{heavyWorkLimit()};
};
HeavyBudget& heavyBudget() {
    static HeavyBudget budget;
    return budget;
}
void releaseHeavyPermit() {
    auto& budget = heavyBudget();
    {
        const std::lock_guard lock(budget.mutex);
        budget.queue.release();
        budget.queue.removeCancelled();
    }
    budget.changed.notify_all();
}

bool acquireHeavyPermit(const std::atomic_bool* cancel, HeavyWorkLane lane) {
    const auto stopped = [cancel] { return cancel && cancel->load(std::memory_order_relaxed); };
    auto& budget = heavyBudget();
    std::unique_lock lock(budget.mutex);
    if (stopped()) return false;
    if (budget.queue.removeCancelled() && budget.queue.available() > 0)
        budget.changed.notify_all();
    if (budget.queue.tryAcquireUnqueued()) return true;

    detail::HeavyWorkQueue::Waiter waiter(cancel, lane);
    budget.queue.append(waiter);
    const auto unlink = qScopeGuard([&] {
        // Also runs if condition_variable::wait throws. The node must leave
        // the shared queue before its stack storage or the lock disappears.
        budget.queue.remove(waiter);
        // Acquiring one of several available permits must hand the next slot
        // to the next waiter. Cancellation must do the same without releasing
        // or manufacturing a permit. All waiters recheck FIFO under the mutex.
        if (budget.queue.available() > 0) budget.changed.notify_all();
    });
    for (;;) {
        if (budget.queue.removeCancelled() && budget.queue.available() > 0)
            budget.changed.notify_all();
        // Another acquirer, releaser or explicit wake may unlink this cancelled
        // node before its thread resumes. Cancellation remains final even if a
        // caller subsequently resets/reuses the atomic cancellation flag.
        if (!waiter.queued() || stopped()) return false;
        if (budget.queue.tryAcquire(waiter)) return true;
        if (cancel)
            budget.changed.wait_for(lock, std::chrono::milliseconds(50));
        else
            budget.changed.wait(lock);
    }
}

}  // namespace

void capGlobalThreadPool() {
    const int cap = qMax(2, QThread::idealThreadCount() - 1);
    QThreadPool::globalInstance()->setMaxThreadCount(cap);
    // 启动期可观测性(设计 R1 T3.3 验收项):上限是否生效一眼可查。
    qInfo().noquote() << QStringLiteral("janus.base: global thread pool capped at %1 (ideal=%2)")
                             .arg(cap)
                             .arg(QThread::idealThreadCount());
}

int heavyWorkLimit() noexcept {
    const int ideal = QThread::idealThreadCount();
    const int usable = ideal > 1 ? ideal - 1 : 1;
    return qBound(1, usable, 2);
}

int availableHeavyWorkPermits() noexcept {
    auto& budget = heavyBudget();
    const std::lock_guard lock(budget.mutex);
    budget.queue.removeCancelled();
    return budget.queue.empty() ? budget.queue.available() : 0;
}

int nestedWorkerLimit() noexcept {
    const int ideal = QThread::idealThreadCount();
    const int usable = ideal > 1 ? ideal - 1 : 1;
    // 两个重任务同时运行时仍为 UI 留出一核，且单个 codec/算法
    // 最多四个内部 worker，避免每帧再扩展成 16+线程。
    return qBound(1, usable / heavyWorkLimit(), 4);
}

bool currentThreadOwnsHeavyWorkPermit() noexcept {
    return g_heavyPermitDepth > 0;
}

void wakeHeavyWorkWaiters() noexcept {
    auto& budget = heavyBudget();
    // Synchronize with the predicate-to-wait transition so cancellation cannot
    // lose its notification between the atomic check and entering the wait.
    const std::lock_guard lock(budget.mutex);
    budget.queue.removeCancelled();
    budget.changed.notify_all();
}

HeavyWorkPermit::HeavyWorkPermit() {
    PerfScope trace("scheduler.heavy_permit_wait");
    m_outermost = (g_heavyPermitDepth == 0);
    if (m_outermost) acquireHeavyPermit(nullptr, HeavyWorkLane::Background);
    ++g_heavyPermitDepth;
}

HeavyWorkPermit::~HeavyWorkPermit() {
    if (g_heavyPermitDepth <= 0) return;   // 防御式保护；正常 RAII 不会命中
    --g_heavyPermitDepth;
    if (m_outermost) releaseHeavyPermit();
}

CancelableHeavyWorkPermit::CancelableHeavyWorkPermit(const std::atomic_bool* cancel)
    : CancelableHeavyWorkPermit(cancel, HeavyWorkLane::Background) {}

CancelableHeavyWorkPermit::CancelableHeavyWorkPermit(const std::atomic_bool* cancel,
                                                     HeavyWorkLane lane) {
    PerfScope trace("scheduler.cancelable_permit_wait");
    trace.outcome("cancelled");
    const auto stopped = [cancel] { return cancel && cancel->load(std::memory_order_relaxed); };
    if (stopped()) return;
    if (g_heavyPermitDepth > 0) {
        ++g_heavyPermitDepth;
        m_acquired = true;
        trace.outcome("ok");
        return;
    }
    if (!acquireHeavyPermit(cancel, lane)) return;
    ++g_heavyPermitDepth;
    m_outermost = true;
    m_acquired = true;
    trace.outcome("ok");
}

CancelableHeavyWorkPermit::~CancelableHeavyWorkPermit() {
    if (!m_acquired || g_heavyPermitDepth <= 0) return;
    --g_heavyPermitDepth;
    if (m_outermost) releaseHeavyPermit();
}

}  // namespace janus::base
