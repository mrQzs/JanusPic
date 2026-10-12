#pragma once

// This observer belongs only to tGuiPerfQtDiagnostic, never the application or
// the ordinary benchmark. Build against the exact Qt 6.10.1 private headers and
// DLLs; set JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS=1 with tracing enabled.
// Its additional event observation/watchdog makes results diagnostic only.
#ifndef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
#error ComparePaintProbe requires the dedicated diagnostic target
#endif

#include "janus/base/PerfTrace.h"
#include "ComparePaintQueueProbe.h"
#include "ComparePaintOwnerProbe.h"
#include "GuiLifecycleProbe.h"
#include "GuiWindowStateProbe.h"

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QPointer>
#include <QScopeGuard>
#include <QTimer>
#include <QVariant>
#include <QWindow>
#include <QWindowStateChangeEvent>
#include <QtCore/private/qobject_p.h>
#include <QtWidgets/private/qwidget_p.h>
#include <QtWidgets/private/qwidgetrepaintmanager_p.h>
#include <array>
#include <memory>

static_assert(QT_VERSION == QT_VERSION_CHECK(6, 10, 1),
              "Compare paint observation requires matching Qt 6.10.1 private ABI");

class ComparePaintProbeApplication final : public QApplication, private QAbstractNativeEventFilter {
public:
    ComparePaintProbeApplication(int& argc, char** argv)
        : QApplication(argc, argv), m_lifecycle(this), m_windowStack(this), m_windowState(this, &m_windowStack) {}
    ~ComparePaintProbeApplication() override { removeNativeEventFilter(this); }

    // Call once after PerfSession startup. Off creates no timer and does not
    // inspect widget internals. Exact string matching agrees with the runner.
    bool enableComparePaintProbe() noexcept {
        m_windowStack.enable();
        enableGuiWindowStateProbe();
        m_lifecycle.enable();
        if (!janus::base::perfEnabled()
            || qgetenv("JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS") != "1"
            || qstrcmp(qVersion(), "6.10.1") != 0) return false;
        if (active()) return true;
        try {
            m_watchdog.reset();
            removeNativeEventFilter(this);
            m_windows = {};
            m_session = janus::base::perfSessionId();
            m_queueEnabled = qgetenv("JANUS_PERF_COMPARE_QT_QUEUE_DIAGNOSTICS") == "1";
            m_ownerEnabled = qgetenv("JANUS_PERF_COMPARE_OWNER_DIAGNOSTICS") == "1";
            m_watchdog = std::make_unique<QTimer>();
            m_watchdog->setInterval(100);
            m_watchdog->setTimerType(Qt::PreciseTimer);
            connect(m_watchdog.get(), &QTimer::timeout, this, [this] {
                if (!active()) { m_watchdog->stop(); return; }
                try {
                    // Read only; never create a native window/top-level data,
                    // flush posted events, call sync(), update() or repaint().
                    discoverWindows();
                    for (auto& window : m_windows) {
                        if (!window.widget) continue;
                        snapshot(window, window.widget, 0, "ui.compare.qt.watchdog", 0);
                        if (m_queueEnabled) snapshotQueue(window);
                        if (m_ownerEnabled) snapshotOwner(window, "ui.compare.owner.watchdog", 0);
                    }
                } catch (...) { observationFailed(); }
            });
            m_watchdog->start();
            janus::base::perfInstant("ui.compare.qt.enabled", {}, 1); // schema 1
            if (m_queueEnabled) janus::base::perfInstant("ui.compare.queue.enabled", {}, 1);
            if (m_ownerEnabled) {
                installNativeEventFilter(this);
                janus::base::perfInstant("ui.compare.owner.enabled", {}, 1);
            }
            return true;
        } catch (...) {
            m_watchdog.reset(); m_session = 0;
            removeNativeEventFilter(this);
            janus::base::perfInstant("ui.compare.qt.setup_failed");
            return false;
        }
    }

    bool notify(QObject* receiver, QEvent* event) override {
        // Worker DeferredDelete/events also pass through QApplication::notify.
        // The observer's window inventory and QWidget reads belong to GUI only.
        if (QThread::currentThread() != thread()) return QApplication::notify(receiver, event);
        const auto windowState = m_windowState.notification(receiver, event);
        const auto lifecycle = m_lifecycle.notification(receiver, event);
        if (!active() || !m_ownerEnabled || !trackedOwnerEvent(event->type()))
            return notifyCompare(receiver, event);
        // Retain only QPointers and scalar identities across notify. It may
        // recurse, delete the receiver/comparison, or replace the native HWND.
        struct Match { QPointer<QWidget> widget; quint64 serial = 0; int kind = 0; };
        std::array<Match, 16> matches{};
        QPointer<QObject> receiverGuard = receiver;
        const auto type = event->type();
        // Read event metadata before dispatch: notify may destroy the event.
        // Spontaneous distinguishes a window-system notification, not its caller.
        const qint64 spontaneous = event->spontaneous();
        const qint64 oldState = type == QEvent::WindowStateChange
            ? qint64(static_cast<QWindowStateChangeEvent*>(event)->oldState()) : -1;
        const quint64 previousNotify = m_currentOwnerNotifySerial;
        m_currentOwnerNotifySerial = ++m_ownerNotifySerial;
        ++m_ownerDepth;
        const auto leave = qScopeGuard([&] { --m_ownerDepth; m_currentOwnerNotifySerial = previousNotify; });
        try {
            discoverWindows();
            size_t count = 0;
            for (auto& window : m_windows) {
                if (!window.widget) continue;
                const auto values = compare_paint_owner_probe::inspect(window.widget);
                const int kind = ownerQtReceiverKind(window.widget, receiver, values);
                if (!kind) continue;
                matches[count++] = {window.widget, window.serial, kind};
                snapshotOwner(window, "ui.compare.owner.qt_before", type, kind, &values,
                              0, 0, 0, spontaneous, oldState);
            }
        } catch (...) { observationFailed(); }
        const bool handled = notifyCompare(receiver, event);
        if (!active()) return handled;
        try {
            for (const auto& match : matches) {
                if (!match.widget) continue;
                for (auto& window : m_windows) {
                    if (window.widget != match.widget || window.serial != match.serial) continue;
                    snapshotOwner(window, "ui.compare.owner.qt_after", type,
                                  receiverGuard ? match.kind : -match.kind, nullptr,
                                  0, 0, 0, spontaneous, oldState);
                    break;
                }
            }
        } catch (...) { observationFailed(); }
        return handled;
    }

private:
    bool notifyCompare(QObject* receiver, QEvent* event) {
        if (!active() || !trackedEvent(event->type())) return QApplication::notify(receiver, event);
        QPointer<QWidget> widget;
        QPointer<QObject> receiverGuard;
        janus::base::PerfContext context;
        quint64 serial = 0;
        int receiverKind = 0;
        const auto type = event->type(); // event may also be destroyed by notify.
        try {
            if (auto* window = findWindow(receiver, receiverKind)) {
                widget = window->widget;
                receiverGuard = receiver;
                ++m_depth;
                snapshot(*window, receiver, receiverKind,
                    receiverKind == 1 ? "ui.compare.qt.widget_before" : "ui.compare.qt.window_before", type);
                context = window->context;
                serial = window->serial;
            }
        } catch (...) { observationFailed(); }
        if (!widget) return QApplication::notify(receiver, event);
        const auto leave = qScopeGuard([&] { --m_depth; });
        const bool handled = QApplication::notify(receiver, event);
        if (!active()) return handled;
        // DeferredDelete and user callbacks can synchronously delete either
        // receiver. Never reuse its private pointer or event after notify.
        if (!widget) {
            janus::base::perfCounterForSession("ui.compare.qt.window_serial", serial, context, m_session);
            janus::base::perfInstant("ui.compare.qt.widget_deleted_during_notify", context, type);
            return handled;
        }
        try {
            if (auto* window = track(widget))
                snapshot(*window, receiverGuard, receiverKind,
                    receiverKind == 1 ? "ui.compare.qt.widget_after" : "ui.compare.qt.window_after", type);
        } catch (...) { observationFailed(); }
        return handled;
    }

    static constexpr size_t FieldCount = 31;
    struct Observation {
        QPointer<QWidget> widget;
        QPointer<QWindow> handle;
        janus::base::PerfContext context;
        quint64 serial = 0, handleGeneration = 0, snapshotSerial = 0;
        std::array<qint64, FieldCount> last{};
        compare_paint_queue_probe::Values queueLast{};
        quint64 queueSampleSerial = 0;
        bool queueHasState = false;
        compare_paint_owner_probe::Values ownerLast{};
        janus::base::PerfContext ownerContext;
        quint64 ownerSampleSerial = 0;
        bool ownerHasState = false;
        bool hasState = false;
    };

    bool active() const noexcept {
        return m_session != 0 && m_session == janus::base::perfSessionId();
    }
    void observationFailed() noexcept {
        if (active()) janus::base::perfInstant("ui.compare.qt.observation_failed");
    }
    static bool trackedEvent(QEvent::Type type) noexcept {
        switch (type) {
        case QEvent::UpdateRequest: case QEvent::UpdateLater: case QEvent::Paint:
        case QEvent::Expose: case QEvent::Show: case QEvent::Hide:
        case QEvent::Resize: case QEvent::Move: case QEvent::WindowStateChange:
        case QEvent::WinIdChange: case QEvent::EnabledChange: case QEvent::Close:
        case QEvent::PlatformSurface: case QEvent::DeferredDelete: case QEvent::Destroy:
            return true;
        default: return false;
        }
    }
    static bool trackedOwnerEvent(QEvent::Type type) noexcept {
        switch (type) {
        case QEvent::Show: case QEvent::Hide: case QEvent::WindowStateChange:
        case QEvent::WinIdChange: case QEvent::Close: case QEvent::PlatformSurface:
        case QEvent::DeferredDelete: case QEvent::Destroy: return true;
        default: return false;
        }
    }
    static int ownerQtReceiverKind(QWidget* compare, QObject* receiver,
                                   const compare_paint_owner_probe::Values& values) noexcept {
        if (receiver == compare) return 1;
        if (compare->windowHandle() && receiver == compare->windowHandle()) return 2;
        const auto matches = [receiver](QWidget* widget) {
            if (!widget) return 0;
            if (receiver == widget) return 1;
            return widget->windowHandle() && receiver == widget->windowHandle() ? 2 : 0;
        };
        auto* parent = compare->parentWidget();
        if (parent) {
            const int kind = matches(parent) ? matches(parent) : matches(parent->window());
            if (kind) return kind + 2;
        }
#ifdef Q_OS_WIN
        if (values[compare_paint_owner_probe::OwnerSameProcess] == 1
            && values[compare_paint_owner_probe::OwnerValid] == 1) {
            const int kind = matches(QWidget::find(WId(values[compare_paint_owner_probe::OwnerHwnd])));
            if (kind) return kind + 4;
        }
#else
        Q_UNUSED(values);
#endif
        return 0;
    }
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override {
        Q_UNUSED(result);
#ifdef Q_OS_WIN
        if (!active() || !m_ownerEnabled || !message
            || (eventType != "windows_generic_MSG" && eventType != "windows_dispatcher_MSG")) return false;
        const auto* msg = static_cast<const MSG*>(message);
        if (!compare_paint_owner_probe::trackedMessage(msg->message)) return false;
        try {
            // Do not enumerate HWNDs. Only tracked comparisons and their current
            // same-process direct owner qualify. The filter never consumes MSG.
            for (auto& window : m_windows) {
                if (!window.widget) continue;
                const auto values = compare_paint_owner_probe::inspect(window.widget);
                const int kind = compare_paint_owner_probe::nativeReceiverKind(values, msg->hwnd);
                if (!kind) continue;
                const bool scalarParameters = msg->message == WM_SHOWWINDOW || msg->message == WM_SIZE
                    || msg->message == WM_SYSCOMMAND;
                snapshotOwner(window, "ui.compare.owner.native", msg->message, kind, &values,
                              qint64(reinterpret_cast<quintptr>(msg->hwnd)),
                              scalarParameters ? qint64(msg->wParam) : 0,
                              scalarParameters ? qint64(msg->lParam) : 0);
                // Read the update region at the exact native message boundary.
                // This is deliberately separate from the Qt private dirty
                // region: it is a physical HWND observation and is never
                // validated, erased, or repainted by the probe.
                RECT rect{};
                const bool hasUpdate = GetUpdateRect(msg->hwnd, &rect, FALSE) != FALSE;
                const janus::base::PerfContext context{
                    window.widget->property("perfOperationId").toULongLong(),
                    window.widget->property("perfParentId").toULongLong()};
                if (!context.operationId) continue;
                janus::base::perfCounterForSession("ui.compare.owner.native_has_update",
                    hasUpdate, context, m_session);
                janus::base::perfCounterForSession("ui.compare.owner.native_update_x",
                    rect.left, context, m_session);
                janus::base::perfCounterForSession("ui.compare.owner.native_update_y",
                    rect.top, context, m_session);
                janus::base::perfCounterForSession("ui.compare.owner.native_update_width",
                    rect.right - rect.left, context, m_session);
                janus::base::perfCounterForSession("ui.compare.owner.native_update_height",
                    rect.bottom - rect.top, context, m_session);
            }
        } catch (...) { observationFailed(); }
#else
        Q_UNUSED(eventType); Q_UNUSED(message);
#endif
        return false;
    }
    Observation* track(QWidget* widget) {
        for (auto& entry : m_windows) if (entry.widget == widget) return &entry;
        for (auto& entry : m_windows) if (!entry.widget) {
            entry = {};
            entry.widget = widget;
            entry.serial = ++m_nextSerial;
            return &entry;
        }
        // A fixed inventory prevents the observer growing with closed windows.
        janus::base::perfInstant("ui.compare.qt.window_inventory_full");
        return nullptr;
    }
    void discoverWindows() {
        for (auto* widget : topLevelWidgets())
            if (widget->objectName() == QStringLiteral("compareWindow")) track(widget);
    }
    Observation* findWindow(QObject* receiver, int& receiverKind) {
        // CompareWindow is deliberately not exported by janus-ui. Observe the
        // existing QWidget identity without importing its business metaobject.
        if (auto* widget = qobject_cast<QWidget*>(receiver);
            widget && widget->objectName() == QStringLiteral("compareWindow")) {
            receiverKind = 1;
            return track(widget);
        }
        if (auto* handle = qobject_cast<QWindow*>(receiver)) {
            receiverKind = 2;
            // Existing handles only. windowHandle() does not create an HWND.
            for (auto& entry : m_windows)
                if (entry.widget && entry.widget->windowHandle() == handle) return &entry;
            discoverWindows();
            for (auto& entry : m_windows)
                if (entry.widget && entry.widget->windowHandle() == handle) return &entry;
        }
        return nullptr;
    }
    void snapshot(Observation& entry, QObject* receiver, int receiverKind,
                  const char* reason, qint64 eventType) {
        auto* widget = entry.widget.data();
        if (!widget || !active()) return;
        const janus::base::PerfContext context{
            widget->property("perfOperationId").toULongLong(),
            widget->property("perfParentId").toULongLong()};
        if (context.operationId != entry.context.operationId || context.parentId != entry.context.parentId) {
            entry.hasState = false;
            entry.queueHasState = false;
            entry.ownerHasState = false;
        }
        entry.context = context;
        auto* handle = widget->windowHandle();
        if (entry.handle != handle) { entry.handle = handle; ++entry.handleGeneration; }
        const auto* priv = QWidgetPrivate::get(widget);
        const auto* manager = priv->maybeRepaintManager(); // never topData()
        const auto widgetDirty = priv->dirty.boundingRect();
        const auto managerDirty = manager ? manager->dirtyRegion() : QRegion();
        const auto managerBounds = managerDirty.boundingRect();
        const auto dirtyWidgets = manager ? manager->dirtyWidgetList() : QList<QWidget*>();
        // This ALL-EVENT atomic is NOT repaintManager::updateRequestSent and
        // cannot prove which event is pending. sendPostedEvents decrements it
        // before notify, so a before-snapshot excludes the dispatched event.
        const qint64 widgetPosted = QObjectPrivate::get(widget)->postedEvents.loadAcquire();
        const qint64 handlePosted = handle ? QObjectPrivate::get(handle)->postedEvents.loadAcquire() : -1;
        const qint64 receiverPosted = receiver ? QObjectPrivate::get(receiver)->postedEvents.loadAcquire() : -1;
        // state_flags: visible, updates enabled, mapped, in paint, pending-update
        // widget attribute, native id exists, QWindow exists/visible/exposed.
        const qint64 flags = qint64(widget->isVisible()) | (qint64(widget->updatesEnabled()) << 1)
            | (qint64(widget->testAttribute(Qt::WA_Mapped)) << 2)
            | (qint64(widget->testAttribute(Qt::WA_WState_InPaintEvent)) << 3)
            | (qint64(widget->testAttribute(Qt::WA_PendingUpdate)) << 4)
            | (qint64(widget->internalWinId() != 0) << 5) | (qint64(handle != nullptr) << 6)
            | (qint64(handle && handle->isVisible()) << 7) | (qint64(handle && handle->isExposed()) << 8);
        const std::array<qint64, FieldCount> values{{
            qint64(entry.serial), qint64(entry.handleGeneration), flags, qint64(widget->windowState()),
            widgetPosted, handlePosted, receiverPosted, priv->dirty.rectCount(),
            widgetDirty.x(), widgetDirty.y(), widgetDirty.width(), widgetDirty.height(), priv->inDirtyList,
            manager != nullptr, manager ? qint64(manager->isDirty()) : -1, managerDirty.rectCount(),
            managerBounds.x(), managerBounds.y(), managerBounds.width(), managerBounds.height(),
            dirtyWidgets.size(), dirtyWidgets.contains(widget), manager && manager->backingStore(),
            widget->width(), widget->height(), handle ? handle->width() : -1, handle ? handle->height() : -1,
            receiverKind, m_depth, qint64(++entry.snapshotSerial), qint64(widget->internalWinId())}};
        static constexpr std::array<const char*, FieldCount> names{{
            "ui.compare.qt.window_serial", "ui.compare.qt.handle_generation", "ui.compare.qt.state_flags",
            "ui.compare.qt.window_state", "ui.compare.qt.widget_posted_all", "ui.compare.qt.window_posted_all",
            "ui.compare.qt.receiver_posted_all", "ui.compare.qt.widget_dirty_rects",
            "ui.compare.qt.widget_dirty_x", "ui.compare.qt.widget_dirty_y", "ui.compare.qt.widget_dirty_width",
            "ui.compare.qt.widget_dirty_height", "ui.compare.qt.in_dirty_list", "ui.compare.qt.manager_exists",
            "ui.compare.qt.manager_is_dirty", "ui.compare.qt.manager_dirty_rects", "ui.compare.qt.manager_dirty_x",
            "ui.compare.qt.manager_dirty_y", "ui.compare.qt.manager_dirty_width", "ui.compare.qt.manager_dirty_height",
            "ui.compare.qt.dirty_widget_count", "ui.compare.qt.dirty_widgets_contains_compare",
            "ui.compare.qt.backing_store_exists", "ui.compare.qt.widget_width", "ui.compare.qt.widget_height",
            "ui.compare.qt.window_width", "ui.compare.qt.window_height", "ui.compare.qt.receiver_kind",
            "ui.compare.qt.notify_depth", "ui.compare.qt.snapshot_serial", "ui.compare.qt.native_id"}};
        // Replay deltas by operationId/window_serial. The closing instant marks
        // a complete snapshot. Watchdog values describe that sample, not an
        // unseen intermediate state or physical DWM presentation.
        for (size_t i = 0; i < values.size(); ++i)
            if (!entry.hasState || entry.last[i] != values[i])
                janus::base::perfCounterForSession(names[i], values[i], context, m_session);
        entry.last = values; entry.hasState = true;
        janus::base::perfInstant(reason, context, eventType);
    }

    void snapshotQueue(Observation& entry) {
        if (!entry.widget || !active()) return;
        const auto values = compare_paint_queue_probe::inspect(entry.widget);
        // The queue lock has already been released. Keep this a separate
        // schema so the sealed 31-field observer is unchanged when disabled.
        janus::base::perfCounterForSession("ui.compare.queue.window_serial", entry.serial, entry.context, m_session);
        janus::base::perfCounterForSession("ui.compare.queue.sample_serial", ++entry.queueSampleSerial, entry.context, m_session);
        janus::base::perfCounterForSession("ui.compare.queue.tracked_notify_depth", m_depth, entry.context, m_session);
        for (size_t i = 0; i < values.size(); ++i)
            if (!entry.queueHasState || entry.queueLast[i] != values[i])
                janus::base::perfCounterForSession(compare_paint_queue_probe::Names[i], values[i], entry.context, m_session);
        entry.queueLast = values;
        entry.queueHasState = true;
        janus::base::perfInstant("ui.compare.queue.sample", entry.context);
    }

    void snapshotOwner(Observation& entry, const char* reason, qint64 eventType,
                       int receiverKind = 0, const compare_paint_owner_probe::Values* captured = nullptr,
                       qint64 messageHwnd = 0, qint64 wParam = 0, qint64 lParam = 0,
                       qint64 spontaneous = -1, qint64 oldState = -1) {
        if (!entry.widget || !active()) return;
        // Owner observations can precede the old private observer's notify.
        // Do not mutate its context/delta state; keep the streams independent.
        const janus::base::PerfContext context{
            entry.widget->property("perfOperationId").toULongLong(),
            entry.widget->property("perfParentId").toULongLong()};
        if (!context.operationId) return;
        if (context.operationId != entry.ownerContext.operationId || context.parentId != entry.ownerContext.parentId)
            entry.ownerHasState = false;
        entry.ownerContext = context;
        const auto values = captured ? *captured : compare_paint_owner_probe::inspect(entry.widget);
#ifdef Q_OS_WIN
        // GetQueueStatus is a read-only snapshot of the current GUI thread's
        // queue.  Sampling it alongside the owner state distinguishes an idle
        // queue from a queued paint/update during a long native paint gap;
        // unlike PeekMessage it does not remove or dispatch messages.
        const DWORD queueStatus = GetQueueStatus(QS_ALLINPUT);
        janus::base::perfCounterForSession("ui.compare.owner.gui_thread_id",
            qint64(GetCurrentThreadId()), context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.gui_queue_current",
            qint64(LOWORD(queueStatus)), context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.gui_queue_changed",
            qint64(HIWORD(queueStatus)), context, m_session);
#endif
        janus::base::perfCounterForSession("ui.compare.owner.window_serial", entry.serial, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.sample_serial", ++entry.ownerSampleSerial, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.notify_depth", m_ownerDepth, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.notify_serial", m_currentOwnerNotifySerial, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.receiver_kind", receiverKind, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.message_hwnd", messageHwnd, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.message_wparam", wParam, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.message_lparam", lParam, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.event_spontaneous", spontaneous, context, m_session);
        janus::base::perfCounterForSession("ui.compare.owner.event_old_window_state", oldState, context, m_session);
        for (size_t i = 0; i < values.size(); ++i)
            if (!entry.ownerHasState || entry.ownerLast[i] != values[i])
                janus::base::perfCounterForSession(compare_paint_owner_probe::Names[i], values[i], context, m_session);
        entry.ownerLast = values;
        entry.ownerHasState = true;
        janus::base::perfInstant(reason, context, eventType);
    }

public:
    bool lifecycleDiagnosticsActive() const noexcept { return m_lifecycle.active(); }
    GuiLifecycleProbe::ScopedCloseObservation scopedLifecycleCloseObservation(QWidget* root) noexcept {
        return m_lifecycle.scopedCloseObservation(root);
    }
    bool enableGuiWindowStateProbe() noexcept { return m_windowState.enable(); }
    bool registerGuiWindowStateRoot(QWidget* widget, qint64 role) noexcept { return m_windowState.registerRoot(widget, role); }
    void unregisterGuiWindowStateRoot(QWidget* widget) noexcept { m_windowState.unregisterRoot(widget); }
    bool guiWindowStateDiagnosticsActive() const noexcept { return m_windowState.active(); }
    QJsonObject guiWindowStateDiagnostics() const noexcept { return m_windowState.diagnostics(); }
    GuiWindowStackProbe::ScopedClose scopedWindowStackCloseObservation(QWidget* root) noexcept {
        return m_windowStack.scopedClose(quintptr(root));
    }
    QJsonObject guiWindowStackDiagnostics() const noexcept {
        auto result = m_windowStack.diagnostics();
        result.insert("rootWindowStateActive", m_windowState.active());
        result.insert("captureHookDependency", "JANUS_PERF_GUI_WINDOW_STATE_DIAGNOSTICS=1 and stack switch=1; explicit registered roots only");
        return result;
    }
private:
    GuiLifecycleProbe m_lifecycle;
    GuiWindowStackProbe m_windowStack;
    GuiWindowStateProbe m_windowState;
    quint64 m_session = 0, m_nextSerial = 0;
    int m_depth = 0;
    bool m_queueEnabled = false;
    bool m_ownerEnabled = false;
    int m_ownerDepth = 0;
    quint64 m_ownerNotifySerial = 0, m_currentOwnerNotifySerial = 0;
    std::array<Observation, 16> m_windows;
    std::unique_ptr<QTimer> m_watchdog;
};
