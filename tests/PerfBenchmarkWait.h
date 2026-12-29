#pragma once

#include <QAbstractEventDispatcher>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEvent>
#include <QEventLoop>
#include <QObject>
#include <QScopeGuard>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <exception>
#include <functional>
#include <limits>

namespace perf_wait {

// Event-driven wait for benchmark harnesses without QThread::msleep OS timer
// quantization. Blocks in the thread's Qt event dispatcher only while
// canBlockForEvents() holds; yields without timer sleep when only a non-event
// completion tail (such as QThreadPool activeThreadCount unwind) remains.
inline bool waitFor(const std::function<bool()>& ready,
                    const std::function<bool()>& canBlockForEvents,
                    int timeoutMs = 120000) {
    if (!ready || !canBlockForEvents || timeoutMs < 0)
        return false;
    if (ready())
        return true;

    const QDeadlineTimer deadline(timeoutMs, Qt::PreciseTimer);
    auto* app = QCoreApplication::instance();
    auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread());
    if (!app || !dispatcher) {
        if (timeoutMs == 0)
            return false;
        while (!deadline.hasExpired()) {
            QThread::yieldCurrentThread();
            if (ready())
                return true;
        }
        return ready();
    }

    dispatcher->processEvents(QEventLoop::AllEvents);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    if (ready())
        return true;
    if (timeoutMs == 0 || deadline.hasExpired())
        return false;

    static thread_local const void* activeWaiter = nullptr;
    std::exception_ptr callbackError;
    bool interruptedByWaiter = false;
    int awakeSinceArm = 0;
    bool disarmedForCall = false;
    QTimer deadlineTimer;
    deadlineTimer.setSingleShot(true);
    QObject guard;

    const auto interruptWait = [&] {
        interruptedByWaiter = true;
        dispatcher->interrupt();
    };

    QObject::connect(&deadlineTimer, &QTimer::timeout, &guard, [&] {
        if (activeWaiter == &guard)
            interruptWait();
    });
    QObject::connect(dispatcher, &QAbstractEventDispatcher::awake, &guard, [&] {
        if (activeWaiter == &guard)
            ++awakeSinceArm;
    });
    QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, &guard, [&] {
        if (activeWaiter != &guard || disarmedForCall)
            return;
        // Each WaitForMoreEvents pass needs at most one pre-block check for this
        // waiter. Disarm immediately so any nested QEventLoop::exec() entered from
        // a callback dispatched during this pass (after Glib's entry aboutToBlock,
        // UNIX's post-poll activateTimers, or Win32/CF wakeup) cannot be
        // interrupted by outer's predicate; awakeSinceArm >= 2 also skips nested
        // loops entered before outer reaches its own block point.
        disarmedForCall = true;
        if (awakeSinceArm >= 2)
            return;
        try {
            if (ready() || !canBlockForEvents() || deadline.hasExpired()) {
                interruptWait();
                return;
            }
        } catch (...) {
            callbackError = std::current_exception();
            interruptWait();
            return;
        }
        const auto remaining = deadline.remainingTimeAsDuration();
        if (remaining <= std::chrono::nanoseconds::zero()) {
            interruptWait();
            return;
        }
        if (!deadlineTimer.isActive()) {
            const auto ceilMs = std::chrono::ceil<std::chrono::milliseconds>(remaining).count();
            deadlineTimer.start(int(std::min<qint64>(ceilMs, std::numeric_limits<int>::max())));
        }
    });

    const auto drainPostWait = [&](bool afterInterrupt, bool forRethrow) {
#if defined(Q_OS_MACOS) || defined(Q_OS_DARWIN)
        // QEventDispatcherCoreFoundation does not support ExcludeSocketNotifiers
        // and emits a QWARN when that flag is passed.
        const auto flags = forRethrow
            ? QEventLoop::ProcessEventsFlags(QEventLoop::ExcludeUserInputEvents)
            : QEventLoop::ProcessEventsFlags(QEventLoop::AllEvents);
#else
        const auto flags = forRethrow
            ? (QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers)
            : QEventLoop::ProcessEventsFlags(QEventLoop::AllEvents);
#endif
        dispatcher->processEvents(flags);
#ifdef Q_OS_WIN
        if (afterInterrupt) {
            // QEventDispatcherWin32::processEvents() returns early when clearing
            // d->interrupt, leaving interrupt()'s WM_QT_SENDPOSTEDEVENTS queued;
            // consume that message and run sendPostedEvents() once more to kill
            // sendPostedEventsTimerId.
            if (dispatcher->processEvents(flags))
                dispatcher->processEvents(flags);
        }
#else
        Q_UNUSED(afterInterrupt);
#endif
        if (!forRethrow)
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };

    const auto rethrowIfNeeded = [&] {
        if (callbackError) {
            deadlineTimer.stop();
            std::rethrow_exception(callbackError);
        }
    };

    while (!ready() && !deadline.hasExpired()) {
        rethrowIfNeeded();
        bool mayBlock = false;
        try {
            mayBlock = canBlockForEvents();
        } catch (...) {
            deadlineTimer.stop();
            throw;
        }
        if (mayBlock) {
            interruptedByWaiter = false;
            awakeSinceArm = 0;
            disarmedForCall = false;
            const void* const previousWaiter = activeWaiter;
            activeWaiter = &guard;
            {
                const auto restoreWaiter = qScopeGuard([&] { activeWaiter = previousWaiter; });
                dispatcher->processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents);
            }
            if (callbackError) {
                deadlineTimer.stop();
                drainPostWait(interruptedByWaiter, /*forRethrow=*/true);
                std::rethrow_exception(callbackError);
            }
            drainPostWait(interruptedByWaiter, /*forRethrow=*/false);
        } else {
            deadlineTimer.stop();
            dispatcher->processEvents(QEventLoop::AllEvents);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            if (!ready() && !deadline.hasExpired())
                QThread::yieldCurrentThread();
        }
    }
    deadlineTimer.stop();
    rethrowIfNeeded();
    return ready();
}

inline bool waitFor(const std::function<bool()>& ready, int timeoutMs = 120000) {
    return waitFor(ready, [] { return true; }, timeoutMs);
}

}  // namespace perf_wait
