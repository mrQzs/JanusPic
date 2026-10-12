#pragma once

// Test-harness-only workload waits. Completion polling and product timers are
// deliberately outside this helper: the experiment changes only the dwell.
#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QList>
#include <QString>
#include <QTimer>
#include <QtTest>
#include <algorithm>
#include <chrono>
#include <optional>

namespace gui_perf_wait {
enum class Mode { QWait, EventLoop, ApplicationExec };
enum class Outcome { Complete, TimedOut, Interrupted, InvalidArguments };

inline std::optional<Mode> parseMode(const QString& value) {
    if (value == QLatin1String("qwait")) return Mode::QWait;
    if (value == QLatin1String("event-loop")) return Mode::EventLoop;
    return std::nullopt;
}
inline QString modeName(Mode mode) {
    switch (mode) {
    case Mode::QWait: return QStringLiteral("qwait");
    case Mode::EventLoop: return QStringLiteral("event-loop");
    case Mode::ApplicationExec: return QStringLiteral("application-exec");
    }
    return {};
}
inline QString outcomeName(Outcome outcome) {
    switch (outcome) {
    case Outcome::Complete: return QStringLiteral("complete");
    case Outcome::TimedOut: return QStringLiteral("timed-out");
    case Outcome::Interrupted: return QStringLiteral("interrupted");
    case Outcome::InvalidArguments: return QStringLiteral("invalid-arguments");
    }
    return QStringLiteral("invalid-arguments");
}
inline qint64 steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Result {
    Mode mode = Mode::QWait;
    Outcome outcome = Outcome::InvalidArguments;
    int requestedMs = 0;
    int timeoutMs = 0;
    qint64 startedSteadyNs = 0;
    qint64 endedSteadyNs = 0;
    qint64 elapsedNs() const { return endedSteadyNs - startedSteadyNs; }
    bool complete() const { return outcome == Outcome::Complete; }
};

inline Result dwell(Mode mode, int requestedMs = 500, int timeoutMs = 60000) {
    Result result;
    result.mode = mode; result.requestedMs = requestedMs; result.timeoutMs = timeoutMs;
    result.startedSteadyNs = steadyNowNs();
    if (!QCoreApplication::instance() || requestedMs < 0 || timeoutMs <= 0
            || mode == Mode::ApplicationExec) {
        result.endedSteadyNs = steadyNowNs();
        return result;
    }
    const qint64 requestedNs = qint64(requestedMs) * 1000000;
    const qint64 timeoutNs = qint64(timeoutMs) * 1000000;
    if (mode == Mode::QWait) {
        // Keep the control's existing event pump, sleeps and deferred deletion
        // behavior, including the original 500ms qWait call in the benchmark.
        QTest::qWait(requestedMs);
        result.endedSteadyNs = steadyNowNs();
        result.outcome = result.elapsedNs() >= timeoutNs ? Outcome::TimedOut
            : result.elapsedNs() >= requestedNs ? Outcome::Complete : Outcome::Interrupted;
        return result;
    }

    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    deadline.setTimerType(Qt::PreciseTimer);
    result.outcome = Outcome::Interrupted;
    QObject::connect(&deadline, &QTimer::timeout, &loop, [&] {
        const qint64 elapsed = steadyNowNs() - result.startedSteadyNs;
        // A blocked event loop can deliver an overdue dwell timer after the
        // failure deadline. That is a timeout, never a fast/successful sample.
        if (elapsed >= timeoutNs) {
            result.outcome = Outcome::TimedOut;
            loop.quit();
        } else if (elapsed >= requestedNs) {
            result.outcome = Outcome::Complete;
            loop.quit();
        } else {
            // Enforce the monotonic deadline even if a timer wakes early.
            const qint64 remaining = std::min(requestedNs, timeoutNs) - elapsed;
            deadline.start(int((remaining + 999999) / 1000000));
        }
    });
    deadline.start(std::min(requestedMs, timeoutMs));
    loop.exec(QEventLoop::AllEvents);
    deadline.stop();
    // qWait explicitly services DeferredDelete while pumping. Objects posted
    // before entering this nested loop may otherwise remain at an outer level.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    result.endedSteadyNs = steadyNowNs();
    if (result.complete() && result.elapsedNs() >= timeoutNs)
        result.outcome = Outcome::TimedOut;
    if (result.complete() && result.elapsedNs() < requestedNs)
        result.outcome = Outcome::Interrupted;
    return result;
}

struct DwellWindow { qint64 startNs = 0, endNs = 0; };
enum class IntervalKind { Inside, Boundary, Outside, Invalid };
struct IntervalClass { IntervalKind kind = IntervalKind::Invalid; int ordinal = 0; };
inline IntervalClass classifyInterval(qint64 startNs, qint64 endNs,
                                     const QList<DwellWindow>& windows) {
    if (startNs < 0 || endNs < startNs) return {};
    bool intersects = false;
    for (qsizetype i = 0; i < windows.size(); ++i) {
        const auto& window = windows[i];
        if (window.startNs <= startNs && endNs <= window.endNs)
            return {IntervalKind::Inside, int(i + 1)};
        if (startNs < window.endNs && endNs > window.startNs) intersects = true;
    }
    return {intersects ? IntervalKind::Boundary : IntervalKind::Outside, 0};
}
} // namespace gui_perf_wait
