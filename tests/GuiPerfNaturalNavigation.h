#pragma once

// Test-only navigation workload. The caller owns the single QApplication::exec
// loop and performs setup/teardown outside this controller's measured phase.
#include <QCoreApplication>
#include <QEvent>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QVariant>
#include <QWidget>
#include <chrono>
#include <functional>
#include <utility>

namespace gui_perf_natural {

inline qint64 steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

enum class Event { DwellBegin, DwellEnd, CommandBegin, TargetObserved };
enum class Outcome { NotStarted, Running, Complete, InvalidArguments, TimedOut,
                     WindowDestroyed, ApplicationQuit, Cancelled, CallbackFailed };
inline QString outcomeName(Outcome outcome) {
    switch (outcome) {
    case Outcome::NotStarted: return QStringLiteral("not-started");
    case Outcome::Running: return QStringLiteral("running");
    case Outcome::Complete: return QStringLiteral("complete");
    case Outcome::InvalidArguments: return QStringLiteral("invalid-arguments");
    case Outcome::TimedOut: return QStringLiteral("timed-out");
    case Outcome::WindowDestroyed: return QStringLiteral("window-destroyed");
    case Outcome::ApplicationQuit: return QStringLiteral("application-quit");
    case Outcome::Cancelled: return QStringLiteral("cancelled");
    case Outcome::CallbackFailed: return QStringLiteral("callback-failed");
    }
    return QStringLiteral("invalid-arguments");
}

struct Options {
    // The native dwell workload uses 500/60000/60000. Fast diagnostics use
    // dwellMs=0: a zero-delay single-shot timer yields to QApplication::exec;
    // it does not promise an exactly zero elapsed interval or poll completion.
    int dwellMs = 500;
    int dwellTimeoutMs = 60000;
    int paintTimeoutMs = 60000;
};
struct Sample {
    int ordinal = 0, targetIndex = 0;
    bool forward = false;
    qint64 dwellStartedNs = 0, dwellEndedNs = 0;
    qint64 commandStartedNs = 0, commandReturnedNs = 0, observedNs = 0;
    QString status, error;
};
struct Report {
    Outcome outcome = Outcome::NotStarted;
    QString error;
    QList<Sample> samples;
    qint64 phaseStartedNs = 0, phaseEndedNs = 0;
    quint64 paintEvents = 0, queuedPaintChecks = 0, coalescedPaintEvents = 0;
    bool complete() const noexcept { return outcome == Outcome::Complete; }
};
struct Callbacks {
    // The harness verifies QTest::defaultKeyDelay()==0 before supplying keyClick.
    // Callbacks must not pump events or enter a nested event loop.
    std::function<void(QWidget*, Qt::Key)> command;
    std::function<void(Event, const Sample&)> event;
    std::function<void(const Report&)> finished;
};

class Navigation final : public QObject {
public:
    static constexpr int CommandCount = 50;
    Navigation(QWidget* window, QStringList paths, Options options, Callbacks callbacks,
               QObject* parent = nullptr)
        : QObject(parent), m_window(window), m_paths(std::move(paths)), m_options(options),
          m_callbacks(std::move(callbacks)) {
        m_dwellTimer.setSingleShot(true); m_dwellTimer.setTimerType(Qt::PreciseTimer);
        m_deadlineTimer.setSingleShot(true); m_deadlineTimer.setTimerType(Qt::PreciseTimer);
        connect(&m_dwellTimer, &QTimer::timeout, this, [this] { dwellReady(); });
        connect(&m_deadlineTimer, &QTimer::timeout, this, [this] { deadlineReached(); });
        if (window) connect(window, &QObject::destroyed, this, [this] {
            if (m_state != State::Idle) finish(Outcome::WindowDestroyed, QStringLiteral("slideshow was destroyed"));
        });
        if (auto* application = QCoreApplication::instance())
            connect(application, &QCoreApplication::aboutToQuit, this, [this] {
                if (m_state != State::Idle) finish(Outcome::ApplicationQuit, QStringLiteral("application quit during natural phase"));
            }, Qt::DirectConnection);
    }
    ~Navigation() override {
        m_dwellTimer.stop(); m_deadlineTimer.stop();
        if (m_window) m_window->removeEventFilter(this);
    }

    const Report& report() const noexcept { return m_report; }
    bool start() {
        // A rejected foreign-thread call does not touch timers, the QWidget,
        // report state or user callbacks. Other control methods require GUI use.
        if (!guiThread()) return false;
        if (m_state != State::Idle) return false;
        if (!m_window || m_window->thread() != QThread::currentThread()
                || m_paths.size() < 26 || !m_callbacks.command || m_options.dwellMs < 0
                || m_options.dwellTimeoutMs <= 0 || m_options.paintTimeoutMs <= 0) {
            finish(Outcome::InvalidArguments, QStringLiteral("invalid natural navigation arguments"));
            return false;
        }
        QSet<QString> unique;
        for (int i = 0; i < 26; ++i) unique.insert(m_paths[i]);
        if (unique.size() != 26 || unique.contains(QString())
                || m_window->property("perfPaintedPath").toString() != m_paths.first()) {
            finish(Outcome::InvalidArguments, QStringLiteral("initial target must be painted and 26 paths must be distinct"));
            return false;
        }
        m_report.outcome = Outcome::Running;
        m_report.phaseStartedNs = steadyNowNs();
        m_state = State::Scheduled;
        m_window->installEventFilter(this);
        const auto epoch = m_epoch;
        if (!QMetaObject::invokeMethod(this, [this, epoch] {
                if (m_epoch == epoch && m_state == State::Scheduled) beginDwell();
            }, Qt::QueuedConnection)) {
            finish(Outcome::CallbackFailed, QStringLiteral("could not schedule initial dwell"));
            return false;
        }
        return true;
    }
    void cancel(QString reason = QStringLiteral("natural navigation cancelled")) {
        if (guiThread()) finish(Outcome::Cancelled, std::move(reason));
    }

protected:
    bool eventFilter(QObject* receiver, QEvent* event) override {
        if (!guiThread() || m_state != State::AwaitingPaint || !m_window
                || receiver != m_window.data() || event->type() != QEvent::Paint) return false;
        ++m_report.paintEvents;
        if (m_paintQueued) { ++m_report.coalescedPaintEvents; return false; }
        m_paintQueued = true;
        ++m_report.queuedPaintChecks;
        const auto epoch = m_epoch;
        const int ordinal = m_report.samples.last().ordinal;
        // This filter runs before paint. Only the queued callback reads the
        // resulting property, after the event returns to the application loop.
        // It is an observation endpoint, NOT a paint-completion timestamp.
        QPointer<QObject> receiverGuard(receiver);
        if (!QMetaObject::invokeMethod(this, [this, epoch, ordinal] {
                if (m_epoch != epoch || m_state != State::AwaitingPaint
                        || m_report.samples.last().ordinal != ordinal) return;
                m_paintQueued = false;
                observeTarget();
            }, Qt::QueuedConnection)) {
            finish(Outcome::CallbackFailed, QStringLiteral("could not schedule post-paint observation"));
            return receiverGuard.isNull();
        }
        return false;
    }

private:
    enum class State { Idle, Scheduled, Dwelling, AwaitingPaint, Finished };
    bool guiThread() const noexcept {
        return QCoreApplication::instance()
            && QThread::currentThread() == QCoreApplication::instance()->thread()
            && thread() == QThread::currentThread();
    }
    static void startAt(QTimer& timer, qint64 timestampNs) {
        const qint64 remaining = timestampNs - steadyNowNs();
        timer.start(remaining > 0 ? int((remaining + 999999) / 1000000) : 0);
    }
    bool windowAlive() {
        if (m_window) return true;
        finish(Outcome::WindowDestroyed, QStringLiteral("slideshow was destroyed"));
        return false;
    }
    bool emitEvent(Event event) {
        QPointer<Navigation> guard(this);
        try {
            const auto callback = m_callbacks.event;
            const auto sample = m_report.samples.last();
            if (callback) callback(event, sample);
        } catch (...) {
            if (guard) finish(Outcome::CallbackFailed, QStringLiteral("navigation event callback failed"));
            return false;
        }
        return guard && m_state != State::Finished;
    }
    void beginDwell() {
        if (!windowAlive()) return;
        ++m_epoch; m_paintQueued = false;
        const int index = m_report.samples.size();
        Sample sample;
        sample.ordinal = index + 1; sample.forward = index < 25;
        sample.targetIndex = index < 25 ? index + 1 : 49 - index;
        sample.status = QStringLiteral("dwelling"); sample.dwellStartedNs = steadyNowNs();
        m_report.samples.append(sample);
        m_state = State::Dwelling;
        m_readyNs = sample.dwellStartedNs + qint64(m_options.dwellMs) * 1000000;
        m_deadlineNs = sample.dwellStartedNs + qint64(m_options.dwellTimeoutMs) * 1000000;
        if (!emitEvent(Event::DwellBegin)) return;
        startAt(m_deadlineTimer, m_deadlineNs);
        startAt(m_dwellTimer, m_readyNs);
    }
    void deadlineReached() {
        if (m_state != State::Dwelling && m_state != State::AwaitingPaint) return;
        if (steadyNowNs() < m_deadlineNs) { startAt(m_deadlineTimer, m_deadlineNs); return; }
        finish(Outcome::TimedOut, m_state == State::Dwelling
            ? QStringLiteral("natural dwell exceeded deadline")
            : QStringLiteral("target paint was not observed before deadline"));
    }
    void dwellReady() {
        if (m_state != State::Dwelling || !windowAlive()) return;
        const auto now = steadyNowNs();
        if (now >= m_deadlineNs) { deadlineReached(); return; }
        if (now < m_readyNs) { startAt(m_dwellTimer, m_readyNs); return; }
        // Only a successful dwell sets this field; timeout/cancelled dwell
        // remains zero and cannot be serialized as a fast successful wait.
        m_report.samples.last().dwellEndedNs = now;
        m_report.samples.last().status = QStringLiteral("dwell-complete");
        if (!emitEvent(Event::DwellEnd)) return;
        if (!windowAlive()) return;
        if (steadyNowNs() >= m_deadlineNs) { deadlineReached(); return; }
        m_deadlineTimer.stop();
        auto& sample = m_report.samples.last();
        sample.commandStartedNs = steadyNowNs();
        sample.status = QStringLiteral("awaiting-target");
        m_deadlineNs = sample.commandStartedNs + qint64(m_options.paintTimeoutMs) * 1000000;
        m_state = State::AwaitingPaint;
        startAt(m_deadlineTimer, m_deadlineNs);
        if (!emitEvent(Event::CommandBegin)) return;
        if (!windowAlive()) return;
        if (steadyNowNs() >= m_deadlineNs) { deadlineReached(); return; }
        QPointer<Navigation> guard(this);
        const auto window = m_window;
        const auto key = m_report.samples.last().forward ? Qt::Key_Right : Qt::Key_Left;
        try {
            const auto command = m_callbacks.command;
            command(window.data(), key);
        } catch (...) {
            if (guard) finish(Outcome::CallbackFailed, QStringLiteral("navigation command callback failed"));
            return;
        }
        if (!guard || m_state == State::Finished) return;
        m_report.samples.last().commandReturnedNs = steadyNowNs();
        if (!windowAlive()) return;
        if (steadyNowNs() >= m_deadlineNs) deadlineReached();
    }
    void observeTarget() {
        if (!windowAlive()) return;
        const QString painted = m_window->property("perfPaintedPath").toString();
        const qint64 now = steadyNowNs();
        if (now >= m_deadlineNs) { deadlineReached(); return; }
        if (painted != m_paths[m_report.samples.last().targetIndex]) return;
        m_deadlineTimer.stop();
        m_report.samples.last().observedNs = now;
        m_report.samples.last().status = QStringLiteral("complete");
        if (!emitEvent(Event::TargetObserved)) return;
        if (m_report.samples.size() == CommandCount) finish(Outcome::Complete, {});
        else beginDwell();
    }
    void finish(Outcome outcome, QString error) {
        if (m_state == State::Finished) return;
        m_state = State::Finished; ++m_epoch; m_paintQueued = false;
        m_dwellTimer.stop(); m_deadlineTimer.stop();
        if (m_window) m_window->removeEventFilter(this);
        m_report.outcome = outcome; m_report.error = std::move(error);
        m_report.phaseEndedNs = steadyNowNs();
        if (!m_report.samples.isEmpty() && m_report.samples.last().status != QLatin1String("complete")) {
            m_report.samples.last().status = QStringLiteral("failed");
            m_report.samples.last().error = m_report.error;
        }
        // aboutToQuit may not dispatch any further ordinary queued calls.
        // Deliver synchronously, using local copies so the recipient may delete
        // this controller; no access to members occurs after that callback.
        QPointer<Navigation> guard(this);
        try {
            const auto callback = m_callbacks.finished;
            const auto report = m_report;
            if (callback) callback(report);
        } catch (...) {
            if (guard) {
                m_report.outcome = Outcome::CallbackFailed;
                m_report.error = QStringLiteral("navigation finished callback failed");
            }
        }
    }

    QPointer<QWidget> m_window;
    QStringList m_paths;
    Options m_options;
    Callbacks m_callbacks;
    Report m_report;
    QTimer m_dwellTimer, m_deadlineTimer;
    State m_state = State::Idle;
    quint64 m_epoch = 0;
    qint64 m_readyNs = 0, m_deadlineNs = 0;
    bool m_paintQueued = false;
};
} // namespace gui_perf_natural
