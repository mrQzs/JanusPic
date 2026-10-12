#pragma once

#include <atomic>
#include <cassert>

namespace janus::base::detail {

// Intrusive admission state, used only while HeavyBudget's mutex is locked.
// Waiters live on their acquiring thread's stack; no queue node is allocated.
// Separating the ordering primitive makes FIFO/cancellation tests independent
// of OS thread scheduling and timing guesses. This is not an exported API.
class HeavyWorkQueue final {
public:
    struct Waiter {
        explicit Waiter(const std::atomic_bool* token = nullptr) noexcept : cancel(token) {}
        Waiter(const Waiter&) = delete;
        Waiter& operator=(const Waiter&) = delete;

        bool cancelled() const noexcept {
            return cancel && cancel->load(std::memory_order_relaxed);
        }
        bool queued() const noexcept { return linked; }

    private:
        friend class HeavyWorkQueue;
        const std::atomic_bool* cancel;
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
        waiter.previous = m_last;
        waiter.next = nullptr;
        waiter.linked = true;
        if (m_last) m_last->next = &waiter;
        else m_first = &waiter;
        m_last = &waiter;
    }

    void remove(Waiter& waiter) noexcept {
        if (!waiter.linked) return;
        if (waiter.previous) waiter.previous->next = waiter.next;
        else m_first = waiter.next;
        if (waiter.next) waiter.next->previous = waiter.previous;
        else m_last = waiter.previous;
        waiter.previous = waiter.next = nullptr;
        waiter.linked = false;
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

    // A newly arriving thread cannot take an available permit while an older
    // live waiter has yet to run. The caller removes cancelled nodes before
    // attempting admission, then notifies waiters if that changes eligibility.
    bool tryAcquireUnqueued() noexcept {
        if (!empty() || m_available == 0) return false;
        --m_available;
        return true;
    }

    bool tryAcquire(Waiter& waiter) noexcept {
        if (m_first != &waiter || m_available == 0) return false;
        remove(waiter);
        --m_available;
        return true;
    }

    void release() noexcept {
        assert(m_available < m_limit);
        ++m_available;
    }

private:
    const int m_limit;
    int m_available;
    Waiter* m_first = nullptr;
    Waiter* m_last = nullptr;
};

} // namespace janus::base::detail
