#pragma once

#include "janus/base/ThreadPoolTuning.h"

#include <future>
#include <thread>

// Reserve one of the (at most two) heavy-work slots to exercise serialized
// decoding even on a many-core development machine. Keep the reservation off
// the GUI thread so same-thread permit nesting cannot bypass the test budget.
class HeavyWorkTestBudget final {
public:
    explicit HeavyWorkTestBudget(bool singleSlot)
        : m_available(janus::base::heavyWorkLimit()) {
        if (!singleSlot || m_available == 1) return;
        --m_available;
        std::promise<void> acquired;
        auto ready = acquired.get_future();
        m_worker = std::thread([acquired = std::move(acquired),
                                release = m_release.get_future()]() mutable {
            janus::base::HeavyWorkPermit permit;
            acquired.set_value();
            release.wait();
        });
        ready.get();
    }
    ~HeavyWorkTestBudget() {
        if (!m_worker.joinable()) return;
        m_release.set_value();
        m_worker.join();
    }
    int availableSlots() const { return m_available; }

private:
    int m_available;
    std::promise<void> m_release;
    std::thread m_worker;
};
