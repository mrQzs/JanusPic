#pragma once

// Explicitly registered test roots only. No polling, native-handle creation,
// dispatch, repaint or window-state intervention; never linked into production.
#ifndef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
#error GuiWindowStateProbe requires the dedicated diagnostic target
#endif

#include "janus/base/PerfTrace.h"
#include "ComparePaintOwnerProbe.h"
#include "GuiWindowStackProbe.h"
#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QJsonObject>
#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <QThread>
#include <QWindow>
#include <QWindowStateChangeEvent>
#include <array>

class GuiWindowStateProbe final : private QAbstractNativeEventFilter {
public:
    static constexpr auto Environment = "JANUS_PERF_GUI_WINDOW_STATE_DIAGNOSTICS";
    static constexpr size_t MaximumRoots = 8;
    static constexpr quint64 MaximumRegistrations = 128; // Includes 50 sequential comparison roots.
    static constexpr qint64 CompareRootRole = 3;
    static constexpr quint64 MaximumQtNotifications = 1024;
    static constexpr quint64 MaximumNativeMessages = 1024;
    static constexpr quint64 MaximumCriticalQtNotifications = 1024;
    static constexpr quint64 MaximumCriticalNativeMessages = 1024;
    explicit GuiWindowStateProbe(QApplication* application, GuiWindowStackProbe* stack = nullptr)
        : m_application(application), m_stack(stack) {}
    ~GuiWindowStateProbe() { disable(); }

    bool active() const noexcept {
        return m_session && m_session == janus::base::perfSessionId();
    }
    bool enable() noexcept {
        if (!guiThread()) return false;
        if (!janus::base::perfEnabled() || qgetenv(Environment) != "1") {
            disable(); resetBudgetSession(janus::base::perfSessionId()); return false;
        }
        if (active()) return true;
        try {
            disable();
            m_session = janus::base::perfSessionId();
            resetBudgetSession(m_session);
            m_depth = 0; m_currentNotifySerial = 0;
            m_application->installNativeEventFilter(this);
            m_installed = true;
            if (!m_announced) {
                m_announced = true;
                janus::base::perfInstant("ui.window_state.enabled", {}, 1);
            }
            return true;
        } catch (...) { disable(); return false; }
    }
    bool registerRoot(QWidget* widget, qint64 role) noexcept {
        if (!guiThread() || !active() || !widget || widget->thread() != QThread::currentThread()) return false;
        ++m_registerCalls;
        Entry* target = nullptr;
        try {
            for (auto& entry : m_roots)
                if (entry.widget == widget) return entry.role == role;
            for (auto& entry : m_roots) if (!entry.widget) { target = &entry; break; }
            if (!target) {
                if (!m_inventoryFull) {
                    m_inventoryFull = true;
                    janus::base::perfInstant("ui.window_state.inventory_full", {}, MaximumRoots);
                }
                return false;
            }
            if (!admit(m_registered, MaximumRegistrations, "ui.window_state.registrations_truncated")) return false;
            QObject::disconnect(target->destroyed);
            *target = {};
            target->widget = widget; target->role = role; target->serial = ++m_rootSerial;
            const auto serial = target->serial, epoch = m_epoch, session = m_session;
            target->destroyed = QObject::connect(widget, &QObject::destroyed, m_application.data(), [this, serial, epoch, session] {
                if (!guiThread() || !active() || m_epoch != epoch || m_session != session) return;
                try {
                    if (auto* entry = findSerial(serial)) {
                        entry->widget.clear(); // Never inspect a widget during its destruction.
                        ++m_destroyedRoots;
                        snapshot(entry, serial, entry->role, "ui.window_state.root_destroyed", {}, {});
                    }
                } catch (...) { failed(); }
            }, Qt::DirectConnection);
            snapshot(target, target->serial, role, "ui.window_state.registered", {}, {});
            return true;
        } catch (...) {
            if (target) { QObject::disconnect(target->destroyed); *target = {}; }
            failed(); return false;
        }
    }
    void unregisterRoot(QWidget* widget) noexcept {
        if (!guiThread()) return;
        for (auto& entry : m_roots) if (entry.widget == widget && widget) {
            try { if (active()) snapshot(&entry, entry.serial, entry.role, "ui.window_state.unregistered", {}, {}); }
            catch (...) { failed(); }
            QObject::disconnect(entry.destroyed); entry = {};
            ++m_unregisteredRoots;
            return;
        }
    }
    QJsonObject diagnostics() const noexcept {
        if (!guiThread()) return {};
        try {
            int live = 0;
            for (const auto& entry : m_roots) if (entry.widget) ++live;
            return {{"schema", 1}, {"observerPresent", true}, {"active", active()},
                {"environmentSwitch", Environment}, {"exactSwitchEnabled", qgetenv(Environment) == "1"},
                {"registerCalls", qint64(m_registerCalls)}, {"acceptedRegistrations", qint64(m_registered.count)},
                {"liveRoots", live}, {"rootsDestroyed", qint64(m_destroyedRoots)}, {"rootsUnregistered", qint64(m_unregisteredRoots)},
                {"qtAccepted", qint64(m_qt.count)}, {"qtCriticalAccepted", qint64(m_qtCritical.count)},
                {"nativeAccepted", qint64(m_native.count)}, {"nativeCriticalAccepted", qint64(m_nativeCritical.count)},
                {"registrationBudget", qint64(MaximumRegistrations)}, {"rootCapacity", int(MaximumRoots)},
                {"qtBudget", qint64(MaximumQtNotifications)}, {"qtCriticalBudget", qint64(MaximumCriticalQtNotifications)},
                {"nativeBudget", qint64(MaximumNativeMessages)}, {"nativeCriticalBudget", qint64(MaximumCriticalNativeMessages)},
                {"registrationsTruncated", m_registered.truncated}, {"qtTruncated", m_qt.truncated},
                {"qtCriticalTruncated", m_qtCritical.truncated}, {"nativeTruncated", m_native.truncated},
                {"nativeCriticalTruncated", m_nativeCritical.truncated},
                {"inventoryFull", m_inventoryFull}, {"observationFailed", m_failed}};
        } catch (...) { return {}; }
    }

    class Notification final {
    public:
        Notification(GuiWindowStateProbe& probe, QObject* receiver, QEvent* event) noexcept {
            if (!probe.guiThread() || !probe.active() || !receiver || !event || !trackedEvent(event->type())) return;
            try {
                Entry* entry = nullptr;
                for (auto& root : probe.m_roots) {
                    if (!root.widget) continue;
                    if (receiver == root.widget) { entry = &root; m_meta.receiverKind = 1; break; }
                    if (receiver == root.widget->windowHandle()) { entry = &root; m_meta.receiverKind = 2; break; }
                }
                const bool critical = event->type() == QEvent::Show || event->type() == QEvent::Hide
                    || event->type() == QEvent::Close || event->type() == QEvent::WindowStateChange;
                if (!entry || !(critical
                    ? probe.admit(probe.m_qtCritical, MaximumCriticalQtNotifications, "ui.window_state.qt_critical_truncated")
                    : probe.admit(probe.m_qt, MaximumQtNotifications, "ui.window_state.qt_truncated"))) return;
                m_epoch = probe.m_epoch; m_session = probe.m_session;
                m_rootSerial = entry->serial; m_role = entry->role; m_receiver = receiver;
                m_previousNotify = probe.m_currentNotifySerial;
                m_meta.notifySerial = ++probe.m_notifySerial;
                probe.m_currentNotifySerial = m_meta.notifySerial;
                m_meta.depth = ++probe.m_depth;
                m_probe = &probe;
                m_meta.eventType = event->type(); m_meta.spontaneous = event->spontaneous();
                m_meta.oldState = event->type() == QEvent::WindowStateChange
                    ? qint64(static_cast<QWindowStateChangeEvent*>(event)->oldState()) : -1;
                m_meta.surfaceType = event->type() == QEvent::PlatformSurface
                    ? qint64(static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType()) : -1;
                m_context = janus::base::perfNewContext();
                probe.snapshot(entry, m_rootSerial, m_role, "ui.window_state.qt_before", m_context, m_meta);
            } catch (...) { probe.failed(); }
        }
        ~Notification() noexcept {
            if (!m_probe || m_probe->m_epoch != m_epoch) return;
            if (m_probe->guiThread() && m_probe->active() && m_probe->m_session == m_session) {
                try {
                    m_meta.receiverDeleted = m_receiver.isNull();
                    m_probe->snapshot(m_probe->findSerial(m_rootSerial), m_rootSerial, m_role,
                                      "ui.window_state.qt_after", m_context, m_meta);
                } catch (...) { m_probe->failed(); }
            }
            --m_probe->m_depth;
            m_probe->m_currentNotifySerial = m_previousNotify;
        }
        Notification(const Notification&) = delete;
        Notification& operator=(const Notification&) = delete;
    private:
        GuiWindowStateProbe* m_probe = nullptr;
        quint64 m_epoch = 0, m_session = 0, m_rootSerial = 0, m_previousNotify = 0;
        qint64 m_role = 0;
        QPointer<QObject> m_receiver;
        janus::base::PerfContext m_context;
        struct Metadata {
            qint64 eventType = 0, receiverKind = 0, spontaneous = -1, oldState = -1, surfaceType = -1;
            qint64 receiverDeleted = 0, messageHwnd = 0, wParam = 0, lParam = 0;
            quint64 notifySerial = 0;
            quint32 nativeChannel = 0;
            int depth = 0;
        } m_meta;
        friend class GuiWindowStateProbe;
    };
    Notification notification(QObject* receiver, QEvent* event) noexcept { return Notification(*this, receiver, event); }

private:
    using Metadata = Notification::Metadata;
    enum Field : size_t {
        WidgetId, QWindowId, WidgetVisible, WidgetHidden, WidgetMapped, WidgetUpdates, WidgetState,
        QWindowVisible, QWindowExposed, QWindowState, NativePid, NativeTid, NativeSameProcess,
        NativeValid, NativeVisible, NativeIconic, NativePlacement, NativeShowCommand, NativePlacementFlags,
        NativeNormalLeft, NativeNormalTop, NativeNormalRight, NativeNormalBottom, OwnFieldCount
    };
    static constexpr size_t FieldCount = size_t(OwnFieldCount) + size_t(compare_paint_owner_probe::FieldCount);
    using Values = std::array<qint64, FieldCount>;
    inline static constexpr std::array<const char*, OwnFieldCount> OwnNames{{
        "ui.window_state.widget_id", "ui.window_state.qwindow_id", "ui.window_state.widget_visible",
        "ui.window_state.widget_hidden", "ui.window_state.widget_mapped", "ui.window_state.widget_updates",
        "ui.window_state.widget_state", "ui.window_state.qwindow_visible", "ui.window_state.qwindow_exposed",
        "ui.window_state.qwindow_state", "ui.window_state.native_pid", "ui.window_state.native_tid",
        "ui.window_state.native_same_process", "ui.window_state.native_valid", "ui.window_state.native_visible",
        "ui.window_state.native_iconic", "ui.window_state.native_placement_available", "ui.window_state.native_show_command",
        "ui.window_state.native_placement_flags", "ui.window_state.native_normal_left", "ui.window_state.native_normal_top",
        "ui.window_state.native_normal_right", "ui.window_state.native_normal_bottom"}};
    // Reuse the existing public-API owner/Qt-parent scalar inspector, with a
    // separate root-observer namespace so comparison inventory is unnecessary.
    inline static constexpr std::array<const char*, compare_paint_owner_probe::FieldCount> OwnerNames{{
        "ui.window_state.native_supported", "ui.window_state.hwnd", "ui.window_state.hwnd_valid",
        "ui.window_state.owner_hwnd", "ui.window_state.owner_same_process", "ui.window_state.owner_pid",
        "ui.window_state.owner_tid", "ui.window_state.owner_valid", "ui.window_state.owner_visible",
        "ui.window_state.owner_iconic", "ui.window_state.owner_placement_available", "ui.window_state.owner_show_command",
        "ui.window_state.owner_placement_flags", "ui.window_state.owner_normal_left", "ui.window_state.owner_normal_top",
        "ui.window_state.owner_normal_right", "ui.window_state.owner_normal_bottom", "ui.window_state.owner_class_atom",
        "ui.window_state.owner_style", "ui.window_state.owner_ex_style", "ui.window_state.parent_present",
        "ui.window_state.parent_hwnd", "ui.window_state.parent_window_hwnd", "ui.window_state.parent_window_state",
        "ui.window_state.parent_visible", "ui.window_state.parent_mapped", "ui.window_state.owner_qt_widget_exists",
        "ui.window_state.owner_qt_window_state", "ui.window_state.owner_qt_visible", "ui.window_state.owner_qt_mapped",
        "ui.window_state.owner_matches_qt_parent_window"}};
    struct Entry {
        QPointer<QWidget> widget;
        QMetaObject::Connection destroyed;
        quint64 serial = 0, generation = 0;
        qint64 role = 0;
        quintptr lastWindow = 0;
        WId lastHwnd = 0;
        Values last{};
        bool hasState = false;
    };
    struct Budget { quint64 count = 0; bool truncated = false; };
    void resetBudgetSession(quint64 session) noexcept {
        if (!session || session == m_budgetSession) return;
        m_budgetSession = session;
        m_registered = {}; m_qt = {}; m_native = {}; m_qtCritical = {}; m_nativeCritical = {};
        m_rootSerial = m_notifySerial = m_currentNotifySerial = m_snapshotSerial = 0;
        m_registerCalls = m_destroyedRoots = m_unregisteredRoots = 0;
        m_depth = 0; m_inventoryFull = m_failed = m_announced = false;
    }
    bool guiThread() const noexcept {
        return m_application && QThread::currentThread() == m_application->thread();
    }
    void disable() noexcept {
        if (!guiThread()) return;
        for (auto& entry : m_roots) {
            try { if (active() && entry.widget) snapshot(&entry, entry.serial, entry.role, "ui.window_state.disabled", {}, {}); }
            catch (...) { failed(); }
            QObject::disconnect(entry.destroyed); entry = {};
        }
        if (m_installed) m_application->removeNativeEventFilter(this);
        m_installed = false; m_session = 0; ++m_epoch;
    }
    Entry* findSerial(quint64 serial) noexcept {
        for (auto& entry : m_roots) if (entry.serial == serial) return &entry;
        return nullptr;
    }
    bool admit(Budget& budget, quint64 maximum, const char* marker) {
        if (budget.count < maximum) { ++budget.count; return true; }
        if (!budget.truncated) { budget.truncated = true; janus::base::perfInstant(marker, {}, maximum); }
        return false;
    }
    void failed() noexcept {
        if (active() && !m_failed) { m_failed = true; janus::base::perfInstant("ui.window_state.observation_failed"); }
    }
    static bool trackedEvent(QEvent::Type type) noexcept {
        switch (type) {
        case QEvent::Show: case QEvent::Hide: case QEvent::WindowStateChange: case QEvent::Close:
        case QEvent::WinIdChange: case QEvent::PlatformSurface: case QEvent::Expose:
        case QEvent::Destroy: case QEvent::DeferredDelete: return true;
        default: return false;
        }
    }
    static Values inspect(QWidget* widget) noexcept {
        Values values; values.fill(-1);
        if (!widget || widget->thread() != QThread::currentThread()) return values;
        const auto* window = widget->windowHandle(); // Existing object only.
        values[WidgetId] = qint64(quintptr(widget)); values[QWindowId] = qint64(quintptr(window));
        values[WidgetVisible] = widget->isVisible(); values[WidgetHidden] = widget->isHidden();
        values[WidgetMapped] = widget->testAttribute(Qt::WA_Mapped); values[WidgetUpdates] = widget->updatesEnabled();
        values[WidgetState] = qint64(widget->windowState());
        if (window) {
            values[QWindowVisible] = window->isVisible(); values[QWindowExposed] = window->isExposed();
            values[QWindowState] = window->windowState();
        }
        const auto owner = compare_paint_owner_probe::inspect(widget);
        for (size_t i = 0; i < owner.size(); ++i) values[OwnFieldCount + i] = owner[i];
#ifdef Q_OS_WIN
        const auto hwnd = reinterpret_cast<HWND>(widget->internalWinId());
        if (hwnd) {
            DWORD pid = 0;
            values[NativeTid] = GetWindowThreadProcessId(hwnd, &pid); values[NativePid] = pid;
            values[NativeSameProcess] = pid ? qint64(pid == GetCurrentProcessId()) : -1;
            if (values[NativeSameProcess] == 1) {
                values[NativeValid] = IsWindow(hwnd) != FALSE;
                if (values[NativeValid]) {
                    values[NativeVisible] = IsWindowVisible(hwnd) != FALSE; values[NativeIconic] = IsIconic(hwnd) != FALSE;
                    WINDOWPLACEMENT placement{}; placement.length = sizeof(placement);
                    values[NativePlacement] = GetWindowPlacement(hwnd, &placement) != FALSE;
                    if (values[NativePlacement]) {
                        values[NativeShowCommand] = placement.showCmd; values[NativePlacementFlags] = placement.flags;
                        values[NativeNormalLeft] = placement.rcNormalPosition.left; values[NativeNormalTop] = placement.rcNormalPosition.top;
                        values[NativeNormalRight] = placement.rcNormalPosition.right; values[NativeNormalBottom] = placement.rcNormalPosition.bottom;
                    }
                }
            }
        }
#endif
        return values;
    }
    void snapshot(Entry* entry, quint64 serial, qint64 role, const char* reason,
                  janus::base::PerfContext context, Metadata meta) {
        if (!guiThread() || !active()) return;
        if (!context.operationId) context = janus::base::perfNewContext();
        const auto values = inspect(entry ? entry->widget.data() : nullptr);
        if (entry) {
            const auto handle = values[size_t(OwnFieldCount) + size_t(compare_paint_owner_probe::CompareHwnd)];
            const auto id = values[QWindowId];
            if (handle >= 0 && id >= 0 && (entry->lastHwnd != WId(handle) || entry->lastWindow != quintptr(id))) {
                ++entry->generation; entry->lastHwnd = WId(handle); entry->lastWindow = quintptr(id);
            }
        }
        const auto count = [&](const char* name, qint64 value) {
            janus::base::perfCounterForSession(name, value, context, m_session);
        };
        count("ui.window_state.root_serial", serial); count("ui.window_state.root_role", role);
        count("ui.window_state.snapshot_serial", ++m_snapshotSerial);
        count("ui.window_state.hwnd_generation", entry ? qint64(entry->generation) : -1);
        count("ui.window_state.notify_serial", meta.notifySerial ? meta.notifySerial : m_currentNotifySerial);
        count("ui.window_state.notify_depth", meta.depth ? meta.depth : m_depth);
        count("ui.window_state.receiver_kind", meta.receiverKind); count("ui.window_state.receiver_deleted", meta.receiverDeleted);
        count("ui.window_state.event_spontaneous", meta.spontaneous); count("ui.window_state.event_old_window_state", meta.oldState);
        count("ui.window_state.platform_surface_type", meta.surfaceType);
        count("ui.window_state.message_hwnd", meta.messageHwnd);
        count("ui.window_state.message_wparam", meta.wParam); count("ui.window_state.message_lparam", meta.lParam);
        for (size_t i = 0; i < values.size(); ++i)
            if (!entry || !entry->hasState || entry->last[i] != values[i])
                count(i < OwnFieldCount ? OwnNames[i] : OwnerNames[i - OwnFieldCount], values[i]);
        if (entry) { entry->last = values; entry->hasState = true; }
        janus::base::perfInstant(reason, context, meta.eventType);
        // Stack is independently opt-in. It observes this same root snapshot;
        // no new native filter, implicit root registration or window action.
        if (m_stack && m_stack->active() && entry && entry->widget) {
            const bool native = qstrcmp(reason, "ui.window_state.native") == 0;
            const bool qtBefore = qstrcmp(reason, "ui.window_state.qt_before") == 0;
            const bool close = m_stack->closeObservationActive();
            bool selected = false;
#ifdef Q_OS_WIN
            if (native) {
                const auto message = UINT(meta.eventType);
                selected = (message == WM_SHOWWINDOW && meta.wParam == 0)
                    || message == WM_DESTROY || message == WM_NCDESTROY
                    || (message == WM_SIZE && meta.wParam == SIZE_MINIMIZED)
                    || (message == WM_SYSCOMMAND && ((meta.wParam & 0xfff0) == SC_MINIMIZE
                        || (meta.wParam & 0xfff0) == SC_RESTORE || (meta.wParam & 0xfff0) == SC_CLOSE));
            }
#endif
            if (qtBefore) selected = meta.eventType == QEvent::WindowStateChange
                || meta.eventType == QEvent::Hide
                || (close && meta.eventType == QEvent::PlatformSurface
                    && meta.surfaceType == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed);
            if (selected) {
                GuiWindowStackProbe::Observation observation;
                observation.bucket = close ? GuiWindowStackProbe::Bucket::Close : GuiWindowStackProbe::Bucket::State;
                observation.trigger = native ? GuiWindowStackProbe::Trigger::NativeMessage : GuiWindowStackProbe::Trigger::QtNotification;
                observation.context = context; observation.rootSerial = serial; observation.rootRole = role;
                observation.snapshotSerial = m_snapshotSerial; observation.hwndGeneration = qint64(entry->generation);
                observation.notifySerial = meta.notifySerial ? meta.notifySerial : m_currentNotifySerial;
                observation.notifyDepth = meta.depth ? meta.depth : m_depth;
                observation.rootWidget = quintptr(entry->widget.data());
                observation.receiver = meta.receiverKind == 2 ? entry->lastWindow : observation.rootWidget;
                observation.hwnd = quintptr(meta.messageHwnd); observation.eventType = quint32(meta.eventType);
                observation.nativeChannel = meta.nativeChannel;
                observation.wParam = quintptr(meta.wParam); observation.lParam = quintptr(meta.lParam);
                m_stack->capture(observation);
            }
        }
    }
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override {
        Q_UNUSED(result);
#ifdef Q_OS_WIN
        if (!guiThread() || !active() || !message
                || (eventType != "windows_generic_MSG" && eventType != "windows_dispatcher_MSG")) return false;
        const auto& msg = *static_cast<const MSG*>(message);
        if (!compare_paint_owner_probe::trackedMessage(msg.message) && msg.message != WM_WINDOWPOSCHANGING
                && msg.message != WM_ACTIVATE && msg.message != WM_ENABLE) return false;
        try {
            for (auto& entry : m_roots) {
                if (!entry.widget) continue;
                const auto hwnd = reinterpret_cast<HWND>(entry.widget->internalWinId());
                if (!msg.hwnd || (msg.hwnd != hwnd && msg.hwnd != reinterpret_cast<HWND>(entry.lastHwnd))) continue;
                DWORD pid = 0; GetWindowThreadProcessId(msg.hwnd, &pid);
                if (pid && pid != GetCurrentProcessId()) continue;
                const bool critical = compare_paint_owner_probe::trackedMessage(msg.message)
                    && msg.message != WM_WINDOWPOSCHANGED;
                if (!(critical
                    ? admit(m_nativeCritical, MaximumCriticalNativeMessages, "ui.window_state.native_critical_truncated")
                    : admit(m_native, MaximumNativeMessages, "ui.window_state.native_truncated"))) break;
                Metadata meta; meta.eventType = msg.message; meta.receiverKind = 3;
                meta.nativeChannel = eventType == "windows_generic_MSG" ? 1 : 2;
                meta.messageHwnd = qint64(quintptr(msg.hwnd));
                // Pointer-bearing LPARAMs (WINDOWPOS etc.) are never dereferenced.
                if (msg.message == WM_SYSCOMMAND || msg.message == WM_SIZE || msg.message == WM_SHOWWINDOW
                        || msg.message == WM_ACTIVATE || msg.message == WM_ENABLE) {
                    meta.wParam = qint64(msg.wParam); meta.lParam = qint64(msg.lParam);
                }
                snapshot(&entry, entry.serial, entry.role, "ui.window_state.native", {}, meta);
                break;
            }
        } catch (...) { failed(); }
#else
        Q_UNUSED(eventType); Q_UNUSED(message);
#endif
        return false; // Observation never handles, forwards or consumes MSG.
    }
    QPointer<QApplication> m_application;
    GuiWindowStackProbe* m_stack = nullptr;
    std::array<Entry, MaximumRoots> m_roots;
    Budget m_registered, m_qt, m_native, m_qtCritical, m_nativeCritical;
    quint64 m_session = 0, m_budgetSession = 0, m_epoch = 0, m_rootSerial = 0, m_notifySerial = 0, m_currentNotifySerial = 0, m_snapshotSerial = 0;
    int m_depth = 0;
    quint64 m_registerCalls = 0, m_destroyedRoots = 0, m_unregisteredRoots = 0;
    bool m_installed = false, m_inventoryFull = false, m_failed = false, m_announced = false;
};
