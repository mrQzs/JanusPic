#pragma once

// Only the dedicated diagnostic target uses this read-only observer. No native
// hooks, window creation, message dispatch, repaint, or cross-process inspection.
#ifndef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
#error ComparePaintOwnerProbe requires the dedicated diagnostic target
#endif

#include <QThread>
#include <QWidget>
#include <array>
#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#endif

namespace compare_paint_owner_probe {
enum Field : size_t {
    NativeSupported, CompareHwnd, CompareValid, OwnerHwnd, OwnerSameProcess,
    OwnerPid, OwnerTid, OwnerValid, OwnerVisible, OwnerIconic,
    OwnerPlacementAvailable, OwnerShowCommand, OwnerPlacementFlags,
    OwnerNormalLeft, OwnerNormalTop, OwnerNormalRight, OwnerNormalBottom,
    OwnerClassAtom, OwnerStyle, OwnerExStyle,
    ParentPresent, ParentHwnd, ParentWindowHwnd, ParentWindowState,
    ParentVisible, ParentMapped, OwnerQtWidgetExists, OwnerQtWindowState,
    OwnerQtVisible, OwnerQtMapped, OwnerMatchesQtParentWindow,
    FieldCount
};
using Values = std::array<qint64, FieldCount>;
inline constexpr std::array<const char*, FieldCount> Names{{
    "ui.compare.owner.native_supported", "ui.compare.owner.compare_hwnd", "ui.compare.owner.compare_valid",
    "ui.compare.owner.owner_hwnd", "ui.compare.owner.owner_same_process", "ui.compare.owner.owner_pid",
    "ui.compare.owner.owner_tid", "ui.compare.owner.owner_valid",
    "ui.compare.owner.owner_visible", "ui.compare.owner.owner_iconic", "ui.compare.owner.owner_placement_available",
    "ui.compare.owner.owner_show_command", "ui.compare.owner.owner_placement_flags",
    "ui.compare.owner.owner_normal_left", "ui.compare.owner.owner_normal_top",
    "ui.compare.owner.owner_normal_right", "ui.compare.owner.owner_normal_bottom",
    "ui.compare.owner.owner_class_atom", "ui.compare.owner.owner_style", "ui.compare.owner.owner_ex_style",
    "ui.compare.owner.parent_present", "ui.compare.owner.parent_hwnd", "ui.compare.owner.parent_window_hwnd",
    "ui.compare.owner.parent_window_state", "ui.compare.owner.parent_visible", "ui.compare.owner.parent_mapped",
    "ui.compare.owner.owner_qt_widget_exists", "ui.compare.owner.owner_qt_window_state",
    "ui.compare.owner.owner_qt_visible", "ui.compare.owner.owner_qt_mapped",
    "ui.compare.owner.owner_matches_qt_parent_window"}};

inline Values inspect(QWidget* widget) noexcept {
    Values values;
    values.fill(-1); // Missing/unavailable is never a false claim of visibility.
    if (!widget || widget->thread() != QThread::currentThread()) return values;
    values[NativeSupported] = 0;
    values[CompareHwnd] = qint64(widget->internalWinId());
    auto* parent = widget->parentWidget();
    values[ParentPresent] = parent != nullptr;
    if (parent) {
        values[ParentHwnd] = qint64(parent->internalWinId());
        auto* top = parent->window(); // Existing QWidget hierarchy; no native creation.
        values[ParentWindowHwnd] = qint64(top->internalWinId());
        values[ParentWindowState] = qint64(top->windowState());
        values[ParentVisible] = top->isVisible();
        values[ParentMapped] = top->testAttribute(Qt::WA_Mapped);
    }
#ifdef Q_OS_WIN
    values[NativeSupported] = 1;
    const auto native = reinterpret_cast<HWND>(widget->internalWinId());
    values[CompareValid] = native && IsWindow(native);
    if (!values[CompareValid]) return values;
    const auto owner = GetWindow(native, GW_OWNER);
    values[OwnerHwnd] = qint64(reinterpret_cast<quintptr>(owner));
    if (!owner) { values[OwnerSameProcess] = 0; values[OwnerValid] = 0; return values; }
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(owner, &pid);
    values[OwnerPid] = pid;
    values[OwnerTid] = tid;
    values[OwnerSameProcess] = pid && pid == GetCurrentProcessId();
    // Check identity first. Never query another process's state, class, style,
    // placement or Qt mapping, even if it owns the comparison HWND.
    if (!values[OwnerSameProcess]) return values;
    values[OwnerValid] = IsWindow(owner) != FALSE;
    if (!values[OwnerValid]) return values;
    values[OwnerVisible] = IsWindowVisible(owner) != FALSE;
    values[OwnerIconic] = IsIconic(owner) != FALSE;
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    values[OwnerPlacementAvailable] = GetWindowPlacement(owner, &placement) != FALSE;
    if (values[OwnerPlacementAvailable]) {
        values[OwnerShowCommand] = placement.showCmd;
        values[OwnerPlacementFlags] = placement.flags;
        values[OwnerNormalLeft] = placement.rcNormalPosition.left;
        values[OwnerNormalTop] = placement.rcNormalPosition.top;
        values[OwnerNormalRight] = placement.rcNormalPosition.right;
        values[OwnerNormalBottom] = placement.rcNormalPosition.bottom;
    }
    values[OwnerClassAtom] = GetClassLongPtrW(owner, GCW_ATOM);
    values[OwnerStyle] = quint32(GetWindowLongPtrW(owner, GWL_STYLE));
    values[OwnerExStyle] = quint32(GetWindowLongPtrW(owner, GWL_EXSTYLE));
    auto* ownerWidget = QWidget::find(reinterpret_cast<WId>(owner));
    values[OwnerQtWidgetExists] = ownerWidget != nullptr;
    // Native state can belong to another application thread. Only inspect Qt
    // object state when its affinity is this thread; otherwise retain unknown.
    if (ownerWidget && ownerWidget->thread() == QThread::currentThread()) {
        values[OwnerQtWindowState] = qint64(ownerWidget->windowState());
        values[OwnerQtVisible] = ownerWidget->isVisible();
        values[OwnerQtMapped] = ownerWidget->testAttribute(Qt::WA_Mapped);
    }
    values[OwnerMatchesQtParentWindow] = parent && values[ParentWindowHwnd] == values[OwnerHwnd];
#endif
    return values;
}

#ifdef Q_OS_WIN
inline bool trackedMessage(UINT type) noexcept {
    // Include WM_PAINT so an owner-window paint cadence can be compared with
    // the child comparison window during a suspected stop-paint interval.
    // This observer is confined to the diagnostic target and never consumes
    // or dispatches the message.
    // Redraw suppression and synchronous-paint messages are particularly
    // useful when a comparison window has a long paint gap while the GUI
    // heartbeat is still advancing.  Keep this list diagnostic-only and
    // bounded to window-state/paint scheduling messages; input messages would
    // make the observer noisy without explaining a missing paint.
    return type == WM_PAINT || type == WM_SYSCOMMAND || type == WM_SIZE || type == WM_SHOWWINDOW
        || type == WM_WINDOWPOSCHANGED || type == WM_WINDOWPOSCHANGING
        || type == WM_SETREDRAW || type == WM_SYNCPAINT || type == WM_ERASEBKGND
        || type == WM_NCPAINT || type == WM_DPICHANGED
        || type == WM_DESTROY || type == WM_NCDESTROY;
}
inline int nativeReceiverKind(const Values& values, HWND receiver) noexcept {
    const auto id = qint64(reinterpret_cast<quintptr>(receiver));
    if (!receiver) return 0;
    if (values[CompareValid] == 1 && values[CompareHwnd] == id) return 1;
    return values[OwnerSameProcess] == 1 && values[OwnerValid] == 1 && values[OwnerHwnd] == id ? 2 : 0;
}
#endif
} // namespace compare_paint_owner_probe
