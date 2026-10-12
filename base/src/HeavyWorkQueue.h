#pragma once

#include "janus/base/ThreadPoolTuning.h"
#include <atomic>
#include <algorithm>
#include <cassert>

namespace janus::base::detail {

// Work admitted through the process-wide budget is normally background work.
// Foreground requests may opt in to bounded priority while retaining FIFO
// ordering within each lane.  The queue itself remains an implementation
// detail; the public enum lives in ThreadPoolTuning.h.
// Intrusive admission state, used only while HeavyBudget's mutex is locked.
// Waiters live on their acquiring thread's stack; no queue node is allocated.
// Separating the ordering primitive makes FIFO/cancellation tests independent
// of OS thread scheduling and timing guesses. This is not an exported API.
class HeavyWorkQueue final {
public:
    struct Waiter {
        explicit Waiter(const std::atomic_bool* token = nullptr,
                        HeavyWorkLane workLane = HeavyWorkLane::Background) noexcept
            : cancel(token), lane(workLane) {}
        Waiter(const Waiter&) = delete;
        Waiter& operator=(const Waiter&) = delete;

        bool cancelled() const noexcept {
            return cancel && cancel->load(std::memory_order_relaxed);
        }
        bool queued() const noexcept { return linked; }
        HeavyWorkLane workLane() const noexcept { return lane; }

    private:
        friend class HeavyWorkQueue;
        const std::atomic_bool* cancel;
        HeavyWorkLane lane;
        Waiter* previous = nullptr;
        Waiter* next = nullptr;
        bool linked = false;
    };

    explicit HeavyWorkQueue(int limit) noexcept : m_limit(limit), m_available(limit) {
        assert(limit > 0);
    }
    HeavyWorkQueue(const HeavyWorkQueue&) = delete;
    HeavyWorkQueue& operator=(const HeavyWorkQueue&) = delete;

    int available() const noexcept { return m_available; }
    bool empty() const noexcept { return m_first == nullptr; }

    void append(Waiter& waiter) noexcept {
        assert(!waiter.linked);
        // A new queue epoch does not inherit an old foreground burst.
        if (!m_first) m_foregroundBurst = 0;
        waiter.previous = m_last;
        waiter.next = nullptr;
        waiter.linked = true;
        if (m_last) m_last->next = &waiter;
        else m_first = &waiter;
        m_last = &waiter;
        if (waiter.lane == HeavyWorkLane::Foreground) ++m_foregroundWaiting;
    }

    void remove(Waiter& waiter) noexcept {
        if (!waiter.linked) return;
        if (waiter.previous) waiter.previous->next = waiter.next;
        else m_first = waiter.next;
        if (waiter.next) waiter.next->previous = waiter.previous;
        else m_last = waiter.previous;
        waiter.previous = waiter.next = nullptr;
        waiter.linked = false;
        if (waiter.lane == HeavyWorkLane::Foreground) --m_foregroundWaiting;
    }

    // Report a changed queue so the caller can wake a newly eligible waiter
    // when cancellation removes its predecessor while a slot is already free.
    bool removeCancelled() noexcept {
        bool removed = false;
        for (auto* waiter = m_first; waiter;) {
            auto* next = waiter->next;
            if (waiter->cancelled()) {
                remove(*waiter);
                removed = true;
            }
            waiter = next;
        }
        return removed;
    }

    // A newly arriving thread must join the queue if any live waiter exists.
    // The caller removes cancelled nodes before
    // attempting admission, then notifies waiters if that changes eligibility.
    bool tryAcquireUnqueued() noexcept {
        if (!empty() || m_available == 0) return false;
        --m_available;
        return true;
    }

    bool tryAcquire(Waiter& waiter) noexcept {
        if (m_available == 0 || nextEligible() != &waiter) return false;
        remove(waiter);
        --m_available;
        if (waiter.lane == HeavyWorkLane::Foreground)
            m_foregroundBurst = std::min(m_foregroundBurst + 1, kMaxForegroundBurst);
        else
            m_foregroundBurst = 0;
        return true;
    }

    void release() noexcept {
        assert(m_available < m_limit);
        ++m_available;
    }

private:
    static constexpr int kMaxForegroundBurst = 2;

    Waiter* nextEligible() const noexcept {
        // The default, all-background path retains O(1) FIFO selection.
        if (!m_foregroundWaiting) return m_first;
        Waiter* foreground = nullptr;
        Waiter* background = nullptr;
        for (auto* waiter = m_first; waiter; waiter = waiter->next) {
            if (waiter->lane == HeavyWorkLane::Foreground) {
                if (!foreground) foreground = waiter;
            } else if (!background) background = waiter;
            if (foreground && background) break;
        }
        // Let at most two foreground admissions pass a waiting background
        // request.  FIFO is retained among requests in the same lane.
        if (background && m_foregroundBurst >= kMaxForegroundBurst) return background;
        return foreground;
    }

    const int m_limit;
    int m_available;
    Waiter* m_first = nullptr;
    Waiter* m_last = nullptr;
    int m_foregroundBurst = 0;
    int m_foregroundWaiting = 0;
};

} // namespace janus::base::detail
