#pragma once

#include "OrtOptimizerLog.h"
#include "janus/base/PerfTrace.h"
#include <onnxruntime_c_api.h>
#include <QThread>
#include <atomic>
#include <mutex>

namespace janus::ai::detail {

// Session-owned state, declared before OrtEnv/OrtSession so callback storage
// outlives every ORT logger. There are no files, allocated log strings, timers,
// or extra worker threads. The existing PerfTrace admission bounds all events.
class OrtOptimizerObserver final {
public:
    void configure(const OrtApi* api, OrtSessionOptions* options, bool enabled) noexcept {
        if (!enabled) return;
        try {
        auto consumeStatus = [api](OrtStatus* status) {
            if (!status) return true;
            api->ReleaseStatus(status);
            base::perfCounter("ai.ort.optimizer.setup_failed", 1);
            return false;
        };
        if (!consumeStatus(api->SetUserLoggingFunction(options, &log, this))) return;
        if (!consumeStatus(api->SetSessionLogSeverityLevel(options, ORT_LOGGING_LEVEL_VERBOSE))) return;
        m_configured = true;
        base::perfCounter("ai.ort.optimizer.diagnostic_only", 1);
        base::perfCounter("ai.ort.optimizer.observer_schema", 2);
        } catch (...) { base::perfCounter("ai.ort.optimizer.setup_failed", 1); }
    }

    void start(base::PerfContext context) noexcept {
        if (!m_configured) return;
        try {
            std::lock_guard lock(m_mutex);
            m_context = context;
            m_active.store(true, std::memory_order_release);
            base::perfInstant("ai.ort.optimizer.capture_begin", context);
        } catch (...) { ++m_callbackErrors; }
    }

    void stop() noexcept {
        if (!m_configured) return;
        m_active.store(false, std::memory_order_release);
        try {
            std::lock_guard lock(m_mutex);
            qint64 pending = 0;
            for (const auto& thread : m_threads) pending += qint64(thread.stack.size());
            const qint64 errors = m_callbackErrors.load(std::memory_order_relaxed);
            base::perfCounter("ai.ort.optimizer.begin_count", m_begins, m_context);
            base::perfCounter("ai.ort.optimizer.impl_end_count", m_ends, m_context);
            base::perfCounter("ai.ort.optimizer.unknown_log_count", m_unknown, m_context);
            base::perfCounter("ai.ort.optimizer.truncated_log_count", m_truncated, m_context);
            base::perfCounter("ai.ort.optimizer.unmatched_end_count", m_unmatched, m_context);
            base::perfCounter("ai.ort.optimizer.unclosed_begin_count", pending, m_context);
            base::perfCounter("ai.ort.optimizer.stack_overflow_count", m_stackOverflow, m_context);
            base::perfCounter("ai.ort.optimizer.thread_overflow_count", m_threadOverflow, m_context);
            base::perfCounter("ai.ort.optimizer.callback_error_count", errors, m_context);
            base::perfCounter("ai.ort.optimizer.milestone_count", m_milestones, m_context);
            base::perfCounter("ai.ort.optimizer.execution_fallback_count", m_executionFallbacks, m_context);
            base::perfCounter("ai.ort.optimizer.pairing_complete",
                m_begins > 0 && m_begins == m_ends && !pending && !m_unknown && !m_truncated
                && !m_unmatched && !m_stackOverflow && !m_threadOverflow && !errors, m_context);
            base::perfInstant("ai.ort.optimizer.capture_end", m_context);
        } catch (...) { base::perfCounter("ai.ort.optimizer.stop_failed", 1, m_context); }
    }

private:
    struct ThreadState {
        quintptr id = 0;
        OptimizerLogStack stack;
        int level = 0;
        int step = 0;
    };
    static void ORT_API_CALL log(void* opaque, OrtLoggingLevel, const char*, const char*,
                                 const char*, const char* message) noexcept {
        auto* self = static_cast<OrtOptimizerObserver*>(opaque);
        if (!self || !self->m_active.load(std::memory_order_acquire)) return;
        try { self->record(parseOptimizerLog(message)); }
        catch (...) { ++self->m_callbackErrors; }
    }

    void record(const OptimizerLogEvent& event) {
        if (event.kind == OptimizerLogKind::Ignored) return;
        std::lock_guard lock(m_mutex);
        if (!m_active.load(std::memory_order_acquire)) return;
        if (event.kind == OptimizerLogKind::ExecutionFallback) {
            ++m_executionFallbacks;
            base::perfInstant("ai.ort.optimizer.execution_fallback", m_context, 1);
            return;
        }
        if (event.kind == OptimizerLogKind::Milestone) {
            // Repeated subgraph boundaries remain distinct events. No text,
            // node names, or per-milestone dynamic storage is retained.
            ++m_milestones;
            base::perfInstant("ai.ort.optimizer.session_milestone", m_context,
                              int(event.milestone));
            return;
        }
        if (event.kind == OptimizerLogKind::Invalid || event.kind == OptimizerLogKind::Truncated) {
            if (event.kind == OptimizerLogKind::Invalid) ++m_unknown; else ++m_truncated;
            base::perfInstant("ai.ort.optimizer.unknown", m_context, int(event.kind));
            return;
        }
        const auto tid = reinterpret_cast<quintptr>(QThread::currentThreadId());
        ThreadState* thread = nullptr;
        for (auto& candidate : m_threads) {
            if (candidate.id == tid) { thread = &candidate; break; }
            if (!candidate.id && !thread) thread = &candidate;
        }
        if (!thread) {
            ++m_threadOverflow;
            base::perfInstant("ai.ort.optimizer.thread_overflow", m_context);
            return;
        }
        thread->id = tid;
        switch (event.kind) {
        case OptimizerLogKind::Begin: {
            const auto context = base::perfNewContext(m_context);
            if (!thread->stack.push({event.nameId, context.operationId, context.parentId})) {
                ++m_stackOverflow;
                base::perfInstant("ai.ort.optimizer.stack_overflow", m_context, event.nameId);
                break;
            }
            ++m_begins;
            base::perfCounter("ai.ort.optimizer.level", thread->level, context);
            base::perfCounter("ai.ort.optimizer.step", event.step, context);
            base::perfInstant("ai.ort.optimizer.begin", context, event.nameId);
            break;
        }
        case OptimizerLogKind::ImplEnd: {
            const auto frame = thread->stack.pop(event.nameId);
            if (!frame) {
                ++m_unmatched;
                base::perfInstant("ai.ort.optimizer.unmatched_end", m_context, event.nameId);
                break;
            }
            ++m_ends;
            const base::PerfContext context{frame->operationId, frame->parentId};
            // This marks ApplyImpl completion, BEFORE ORT's optional Resolve.
            base::perfInstant("ai.ort.optimizer.impl_end", context, event.nameId);
            base::perfCounter("ai.ort.optimizer.modified", event.modified, context);
            base::perfCounter("ai.ort.optimizer.status_ok", event.succeeded, context);
            break;
        }
        case OptimizerLogKind::StepBegin:
        case OptimizerLogKind::StepEnd:
            thread->level = event.level;
            thread->step = event.step;
            base::perfCounter("ai.ort.optimizer.manager_level", event.level, m_context);
            base::perfCounter("ai.ort.optimizer.manager_step", event.step, m_context);
            if (event.kind == OptimizerLogKind::StepEnd)
                base::perfCounter("ai.ort.optimizer.manager_modified", event.modified, m_context);
            base::perfInstant(event.kind == OptimizerLogKind::StepBegin
                ? "ai.ort.optimizer.manager_step_begin" : "ai.ort.optimizer.manager_step_end", m_context);
            break;
        case OptimizerLogKind::OuterLoop:
            base::perfCounter("ai.ort.optimizer.loop_level", event.level, m_context);
            base::perfInstant("ai.ort.optimizer.outer_loop", m_context, event.step);
            break;
        default: break;
        }
    }

    bool m_configured = false;
    std::atomic_bool m_active{false};
    std::atomic<qint64> m_callbackErrors{0};
    std::mutex m_mutex;
    std::array<ThreadState, 32> m_threads{};
    base::PerfContext m_context;
    qint64 m_begins = 0, m_ends = 0, m_unknown = 0, m_truncated = 0;
    qint64 m_unmatched = 0, m_stackOverflow = 0, m_threadOverflow = 0;
    qint64 m_milestones = 0;
    qint64 m_executionFallbacks = 0;
};

} // namespace janus::ai::detail
