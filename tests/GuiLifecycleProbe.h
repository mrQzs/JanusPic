#pragma once

// Optional test-only observation. This never changes event dispatch, visibility,
// timer precision, scheduling, or the production benchmark's timing contract.
#ifndef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
#error GuiLifecycleProbe requires the independent diagnostic executable
#endif

#include "janus/base/PerfTrace.h"
#include <QAbstractEventDispatcher>
#include <QApplication>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QTimerEvent>
#include <QVariant>
#include <QWidget>
#include <QWindow>
#include <QWindowStateChangeEvent>
#include <optional>

class GuiLifecycleProbe final {
public:
    static constexpr quint64 MaximumObservations = 16384;
    static constexpr quint64 MaximumDispatcherObservations = 16384;
    static constexpr quint64 MaximumCriticalObservations = 256;
    static constexpr quint64 MaximumCloseObservations = 512;
    explicit GuiLifecycleProbe(QObject* lifetime) : m_lifetime(lifetime) {}
    ~GuiLifecycleProbe() { disable(); }
    bool enable() noexcept {
        if (!guiThread()) return false;
        if (!janus::base::perfEnabled()
            || qgetenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS") != "1") {
            disable();
            return false;
        }
        if (active()) return true;
        try {
            disable();
            m_session = janus::base::perfSessionId();
            m_notifications = {}; m_dispatcher = {}; m_critical = {};
            // Explicit close windows share one allowance for the entire trace
            // session, including disable/re-enable within that same session.
            if (m_closeBudgetSession != m_session) {
                m_close = {}; m_closeSerial = 0; m_closeBudgetSession = m_session;
            }
            if (auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread())) {
                m_awake = QObject::connect(dispatcher, &QAbstractEventDispatcher::awake,
                    m_lifetime, [this] { instant("ui.lifecycle.dispatcher_awake"); }, Qt::DirectConnection);
                m_block = QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock,
                    m_lifetime, [this] { instant("ui.lifecycle.dispatcher_about_to_block"); }, Qt::DirectConnection);
            }
            janus::base::perfInstant("ui.lifecycle.enabled", {}, 1);
            return true;
        } catch (...) {
            disable();
            janus::base::perfInstant("ui.lifecycle.setup_failed");
            return false;
        }
    }
    bool active() const noexcept {
        return m_session && janus::base::perfEnabled() && janus::base::perfSessionId() == m_session;
    }
    class ScopedCloseObservation final {
    public:
        ScopedCloseObservation(GuiLifecycleProbe& probe, QWidget* root) noexcept {
            if (!probe.guiThread() || !probe.active() || !root
                    || root->thread() != QThread::currentThread()
                    || qgetenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS") != "1") return;
            try {
                m_previousRoot = probe.m_closeRoot; m_previousSerial = probe.m_activeCloseSerial;
                probe.m_closeRoot = root;
                probe.m_activeCloseSerial = ++probe.m_closeSerial;
                m_probe = &probe; m_epoch = probe.m_epoch; m_session = probe.m_session;
            } catch (...) {
                probe.m_closeRoot = m_previousRoot;
                probe.m_activeCloseSerial = m_previousSerial;
                janus::base::perfInstant("ui.lifecycle.close_setup_failed");
            }
        }
        ~ScopedCloseObservation() noexcept {
            if (!m_probe || !m_probe->guiThread() || m_probe->m_epoch != m_epoch
                    || m_probe->m_session != m_session) return;
            m_probe->m_closeRoot = m_previousRoot;
            m_probe->m_activeCloseSerial = m_previousSerial;
        }
        ScopedCloseObservation(const ScopedCloseObservation&) = delete;
        ScopedCloseObservation& operator=(const ScopedCloseObservation&) = delete;
    private:
        GuiLifecycleProbe* m_probe = nullptr;
        QPointer<QWidget> m_previousRoot;
        quint64 m_epoch = 0, m_session = 0, m_previousSerial = 0;
    };
    ScopedCloseObservation scopedCloseObservation(QWidget* root) noexcept {
        return ScopedCloseObservation(*this, root);
    }
    class Notification final {
    public:
        Notification(GuiLifecycleProbe& probe, QObject* receiver, QEvent* event) noexcept {
            try {
            if (!probe.guiThread() || !probe.active() || !receiver || !event) return;
            const auto type = event->type();
            const char* name = nullptr;
            QWidget* widget = nullptr;
            QTimer* timer = nullptr;
            if (type == QEvent::Timer && receiver->objectName() == QLatin1String("perfHeartbeat")) {
                timer = qobject_cast<QTimer*>(receiver);
                if (timer) name = "ui.lifecycle.heartbeat_notify";
            } else if (type == QEvent::Close || type == QEvent::Hide || type == QEvent::Show
                       || type == QEvent::WindowStateChange || type == QEvent::Paint
                       || type == QEvent::UpdateRequest) {
                widget = qobject_cast<QWidget*>(receiver);
                if (widget && widget->inherits("janus::ui::FileBrowserWindow"))
                    name = "ui.lifecycle.browser_notify";
                else if (widget && widget->inherits("janus::ui::ThumbnailGridView")
                         && (type == QEvent::Hide || type == QEvent::Show))
                    name = "ui.lifecycle.grid_notify";
                else if (widget && widget->inherits("janus::ui::SlideshowWindow"))
                    name = "ui.lifecycle.slideshow_notify";
                else if (widget && widget->inherits("janus::ui::DualPageWindow"))
                    name = "ui.lifecycle.dual_page_notify";
            }
            QWidget* closeWidget = nullptr;
            const bool closeCandidate = probe.matchesClose(receiver, type, closeWidget);
            const bool closeObserved = closeCandidate && probe.admit(probe.m_close, MaximumCloseObservations,
                "ui.lifecycle.close_notifications_truncated");
            if (!name && !closeObserved) return;
            // Reserve a small independent allowance for actual lifecycle
            // transitions of the already selected widgets. A long scrolling
            // scene can exhaust paint/heartbeat observations before it closes.
            // Each notification consumes exactly one allowance; no replay or
            // event dispatch is added when either allowance has been exhausted.
            const bool critical = widget && (type == QEvent::Show || type == QEvent::Hide
                || type == QEvent::Close || type == QEvent::WindowStateChange);
            if (!closeObserved && !(critical
                    ? probe.admit(probe.m_critical, MaximumCriticalObservations,
                                  "ui.lifecycle.critical_truncated")
                    : probe.admit(probe.m_notifications, MaximumObservations,
                                  "ui.lifecycle.notifications_truncated"))) return;
            // Existing browser/grid scope names stay intact. A selected event
            // is observed once and consumes one allowance, not two nested scopes.
            if (!name) name = "ui.lifecycle.close_notify";
            if (!widget) widget = closeWidget;
            m_probe = &probe; m_session = probe.m_session; m_epoch = probe.m_epoch;
            m_receiver = receiver; m_widget = widget;
            m_context = janus::base::perfNewContext();
            m_scope.emplace(name, m_context);
            counter("ui.lifecycle.event_type", type);
            counter("ui.lifecycle.event_spontaneous", event->spontaneous());
            counter("ui.lifecycle.event_old_window_state", type == QEvent::WindowStateChange
                ? qint64(static_cast<QWindowStateChangeEvent*>(event)->oldState()) : -1);
            counter("ui.lifecycle.receiver_id", qint64(quintptr(receiver)));
            if (closeObserved) {
                counter("ui.lifecycle.close_observation_serial", probe.m_activeCloseSerial);
                counter("ui.lifecycle.close_root_id", qint64(quintptr(probe.m_closeRoot.data())));
                counter("ui.lifecycle.close_receiver_kind", qobject_cast<QWindow*>(receiver) ? 2 : 1);
                counter("ui.lifecycle.close_widget_id", qint64(quintptr(closeWidget)));
            }
            if (timer) {
                counter("ui.lifecycle.timer_type", timer->timerType());
                counter("ui.lifecycle.timer_interval_ms", timer->interval());
                counter("ui.lifecycle.timer_id", static_cast<QTimerEvent*>(event)->timerId());
            }
            if (widget) counter("ui.lifecycle.qt_flags_before", flags(widget));
            } catch (...) {
                if (m_scope) m_scope->outcome("observation_failed");
                m_scope.reset(); // Restore the previous TLS scope before continuing notify.
                m_probe = nullptr;
                janus::base::perfInstant("ui.lifecycle.observation_failed");
            }
        }
        ~Notification() {
            if (!m_probe || !m_probe->active() || m_probe->m_session != m_session
                    || m_probe->m_epoch != m_epoch) return;
            counter("ui.lifecycle.receiver_deleted", m_receiver.isNull());
            if (m_widget) counter("ui.lifecycle.qt_flags_after", flags(m_widget));
        }
        Notification(const Notification&) = delete;
        Notification& operator=(const Notification&) = delete;
    private:
        static qint64 flags(const QWidget* widget) {
            const auto* handle = widget->windowHandle(); // Does not create HWND.
            return qint64(widget->isVisible()) | (qint64(widget->isMinimized()) << 1)
                | (qint64(widget->isActiveWindow()) << 2) | (qint64(handle != nullptr) << 3)
                | (qint64(handle && handle->isVisible()) << 4)
                | (qint64(handle && handle->isExposed()) << 5);
        }
        void counter(const char* name, qint64 value) {
            janus::base::perfCounterForSession(name, value, m_context, m_session);
        }
        GuiLifecycleProbe* m_probe = nullptr;
        quint64 m_session = 0, m_epoch = 0;
        QPointer<QObject> m_receiver;
        QPointer<QWidget> m_widget;
        janus::base::PerfContext m_context;
        std::optional<janus::base::PerfScope> m_scope;
    };
    Notification notification(QObject* receiver, QEvent* event) {
        return Notification(*this, receiver, event);
    }
private:
    struct Budget { quint64 count = 0; bool truncated = false; };
    bool guiThread() const noexcept {
        return m_lifetime && QThread::currentThread() == m_lifetime->thread();
    }
    static bool closeEvent(QEvent::Type type) noexcept {
        switch (type) {
        case QEvent::Close: case QEvent::Hide: case QEvent::HideToParent:
        case QEvent::Show: case QEvent::ShowToParent: case QEvent::WindowStateChange:
        case QEvent::ParentAboutToChange: case QEvent::ParentChange:
        case QEvent::FocusIn: case QEvent::FocusOut: case QEvent::Enter: case QEvent::Leave:
        case QEvent::WindowActivate: case QEvent::WindowDeactivate: case QEvent::ActivationChange:
        case QEvent::Expose: case QEvent::WinIdChange: case QEvent::PlatformSurface:
        case QEvent::Destroy: case QEvent::DeferredDelete:
            return true;
        default: return false;
        }
    }
    static QWidget* existingWindowWidget(QObject* object, const QWindow* window) noexcept {
        if (!object || object->thread() != QThread::currentThread()) return nullptr;
        if (auto* widget = qobject_cast<QWidget*>(object); widget && widget->windowHandle() == window)
            return widget;
        // Inspect the current QObject tree without creating handles, copying an
        // inventory, keeping descendants alive, or following detached children.
        for (auto* child : object->children())
            if (auto* widget = existingWindowWidget(child, window)) return widget;
        return nullptr;
    }
    bool matchesClose(QObject* receiver, QEvent::Type type, QWidget*& widget) const noexcept {
        if (!m_closeRoot || !m_activeCloseSerial || !closeEvent(type)
                || qgetenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS") != "1") return false;
        if (auto* candidate = qobject_cast<QWidget*>(receiver)) {
            if (candidate == m_closeRoot || m_closeRoot->isAncestorOf(candidate)) {
                widget = candidate; return true;
            }
        } else if (auto* window = qobject_cast<QWindow*>(receiver)) {
            widget = existingWindowWidget(m_closeRoot.data(), window);
            return widget != nullptr;
        }
        return false;
    }
    void disable() noexcept {
        QObject::disconnect(m_awake); QObject::disconnect(m_block);
        m_awake = {}; m_block = {}; m_session = 0;
        m_closeRoot.clear(); m_activeCloseSerial = 0; ++m_epoch;
    }
    bool admit(Budget& budget, quint64 maximum, const char* truncatedName) {
        if (!active()) return false;
        if (budget.count < maximum) { ++budget.count; return true; }
        if (!budget.truncated) {
            budget.truncated = true;
            janus::base::perfInstant(truncatedName, {}, maximum);
        }
        return false;
    }
    void instant(const char* name) {
        // Frequent dispatcher wakeups must not exhaust the quota reserved for
        // window lifecycle and heartbeat notifications later in a long scene.
        if (admit(m_dispatcher, MaximumDispatcherObservations, "ui.lifecycle.dispatcher_truncated"))
            janus::base::perfInstant(name);
    }
    QObject* m_lifetime;
    quint64 m_session = 0, m_epoch = 0, m_closeBudgetSession = 0, m_closeSerial = 0, m_activeCloseSerial = 0;
    QPointer<QWidget> m_closeRoot;
    Budget m_notifications, m_dispatcher, m_critical, m_close;
    QMetaObject::Connection m_awake, m_block;
};
