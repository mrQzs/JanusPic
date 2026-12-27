#pragma once

#include "janus/base/janus_base_export.h"
#include <atomic>

namespace janus::base {

// Optional admission lane for heavy image work. Background is the historical
// FIFO behavior; foreground receives bounded priority only when a caller opts
// in. At most two foreground waiters pass a queued background waiter, so the
// foreground hint cannot starve directory/thumbnail work.
enum class HeavyWorkLane : unsigned char { Background, Foreground };

// R1/T3.3:全局 QThreadPool 上限收口为 max(2, idealThreadCount-1)。
// BrowseModel 目录扫描与 CompareWindow 相似排序共用全局池,默认大小
// (idealThreadCount)会在两条重路径叠加时占满全部核挤压 UI 线程;
// 留一核给 UI,下限 2 保证扫描与哈希仍可并行。main() 启动早期调用一次。
JANUS_BASE_API void capGlobalThreadPool();

// 进程级重任务预算。解码和大图算法即使分属不同线程池，同时
// 运行数也不超过 heavyWorkLimit()，从而把总内存峰值和嵌套并行收口。
// 同一线程内可重入，内层 permit 不会再次等待导致死锁。
// Outermost acquisitions share a process-wide queue across both permit types.
// Background requests retain FIFO ordering. Opt-in foreground requests can
// pass queued background work, but no more than two consecutive foreground
// admissions are allowed while background work waits. A newly arriving task
// cannot bypass an older live waiter when no lane is requested; cancelled
// waiters withdraw without consuming or adding a permit. Execution after
// admission still follows the OS scheduler, not an application guarantee of
// thread execution order.
JANUS_BASE_API int heavyWorkLimit() noexcept;
JANUS_BASE_API int availableHeavyWorkPermits() noexcept;
JANUS_BASE_API int nestedWorkerLimit() noexcept;
JANUS_BASE_API bool currentThreadOwnsHeavyWorkPermit() noexcept;

// Call after setting cancellation flags to wake budget waiters immediately.
// This does not release or manufacture a work permit. Call once per batch.
JANUS_BASE_API void wakeHeavyWorkWaiters() noexcept;

class JANUS_BASE_API HeavyWorkPermit final {
public:
    HeavyWorkPermit();
    ~HeavyWorkPermit();

    HeavyWorkPermit(const HeavyWorkPermit&) = delete;
    HeavyWorkPermit& operator=(const HeavyWorkPermit&) = delete;
    HeavyWorkPermit(HeavyWorkPermit&&) = delete;
    HeavyWorkPermit& operator=(HeavyWorkPermit&&) = delete;

private:
    bool m_outermost = false;
};

// Shares the existing process-wide budget and same-thread nesting depth.
// Cancellation is checked before acquisition, on wakeHeavyWorkWaiters(), and
// at most every 50ms for callers that only set the atomic flag. A caller must
// check acquired() before beginning heavy work. Like
// HeavyWorkPermit, instances must be destroyed on their creating thread.
class JANUS_BASE_API CancelableHeavyWorkPermit final {
public:
    // Kept as a distinct overload so existing host/plugin binaries retain the
    // original symbol and background FIFO behavior.
    explicit CancelableHeavyWorkPermit(const std::atomic_bool* cancel);
    CancelableHeavyWorkPermit(const std::atomic_bool* cancel, HeavyWorkLane lane);
    ~CancelableHeavyWorkPermit();
    bool acquired() const noexcept { return m_acquired; }

    CancelableHeavyWorkPermit(const CancelableHeavyWorkPermit&) = delete;
    CancelableHeavyWorkPermit& operator=(const CancelableHeavyWorkPermit&) = delete;
    CancelableHeavyWorkPermit(CancelableHeavyWorkPermit&&) = delete;
    CancelableHeavyWorkPermit& operator=(CancelableHeavyWorkPermit&&) = delete;
private:
    bool m_acquired = false;
    bool m_outermost = false;
};

}  // namespace janus::base
