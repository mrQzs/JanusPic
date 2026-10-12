#pragma once

#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"

#include <QByteArray>
#include <QByteArrayView>
#include <atomic>
#include <optional>

namespace janus::ui {

// Measures the existing permit, without changing admission or cancellation.
// wait ends at constructor return; hold includes releasing the permit. These
// are caller-side bounds, not exact timestamps inside the budget mutex.
class TracedImageWorkPermit final {
public:
    TracedImageWorkPermit(const std::atomic_bool* cancel, QByteArrayView prefix,
                          base::PerfContext context,
                          base::HeavyWorkLane lane = base::HeavyWorkLane::Background)
        : m_cancel(cancel) {
        // No event-name allocations while diagnostics are disabled. Diagnostic
        // allocation failure must not change whether business work can acquire.
        const auto session = base::perfSessionId();
        if (session) {
            try {
                m_waitName = prefix.toByteArray() + ".permit_wait";
                m_holdName = prefix.toByteArray() + ".permit_hold";
            } catch (...) { m_waitName.clear(); m_holdName.clear(); }
        }
        {
            std::optional<base::PerfScope> wait;
            if (!m_waitName.isEmpty() && base::perfSessionId() == session)
                wait.emplace(m_waitName.constData(), context);
            m_permit.emplace(cancel, lane);
            if (wait && (!m_permit->acquired() || cancelled()))
                wait->outcome("cancelled");
        }
        if (m_permit->acquired() && !m_holdName.isEmpty()
            && base::perfSessionId() == session)
            m_hold.emplace(m_holdName.constData(), context);
        if (base::perfSessionId() == session && session) {
            base::perfInstant(lane == base::HeavyWorkLane::Foreground
                                  ? "scheduler.permit_lane_foreground"
                                  : "scheduler.permit_lane_background",
                              context);
        }
    }

    ~TracedImageWorkPermit() noexcept {
        if (m_hold && cancelled()) m_hold->outcome("cancelled");
        m_permit.reset(); // Release before ending the caller-side hold span.
        m_hold.reset();
    }

    bool acquired() const noexcept { return m_permit->acquired(); }
    TracedImageWorkPermit(const TracedImageWorkPermit&) = delete;
    TracedImageWorkPermit& operator=(const TracedImageWorkPermit&) = delete;

private:
    bool cancelled() const noexcept {
        return m_cancel && m_cancel->load(std::memory_order_acquire);
    }
    const std::atomic_bool* m_cancel;
    QByteArray m_waitName, m_holdName;
    std::optional<base::CancelableHeavyWorkPermit> m_permit;
    std::optional<base::PerfScope> m_hold;
};

} // namespace janus::ui
