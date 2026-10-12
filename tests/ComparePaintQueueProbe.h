#pragma once

// Read-only extension of the exact-Qt diagnostic target. This header never
// participates in ordinary application/benchmark builds.
#ifndef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
#error ComparePaintQueueProbe requires the dedicated diagnostic target
#endif

#include <QThread>
#include <QScopeGuard>
#include <QWidget>
#include <QWindow>
#include <QtCore/private/qobject_p.h>
#include <QtCore/private/qthread_p.h>
#include <QtGui/qpa/qplatformbackingstore.h>
#include <QtWidgets/private/qwidget_p.h>
#include <array>
#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#endif

namespace compare_paint_queue_probe {
static_assert(QT_VERSION == QT_VERSION_CHECK(6, 10, 1));
constexpr qsizetype MaximumScannedSlots = 4096;
enum Field : size_t {
    Available, MutexBusy, Truncated, ScannedSlots, ListSlots, ScannedLive,
    StartOffset, InsertionOffset, DispatchRecursion,
    WidgetUpdateRequests, WidgetUpdateLater, WindowUpdateRequests, WindowUpdateLater,
    TargetUpdatesInCurrentBatch, TargetUpdatesOutsideCurrentBatch,
    ScannedPriorityAboveLow, ScannedPriorityLowOrBelow,
    SyncDiscardCondition, TextureLists, LockedTextureLists,
    NativeValid, NativeVisible, NativeIconic, NativeHasUpdate,
    NativeUpdateLeft, NativeUpdateTop, NativeUpdateRight, NativeUpdateBottom,
    FieldCount
};
using Values = std::array<qint64, FieldCount>;
inline constexpr std::array<const char*, FieldCount> Names{{
    "ui.compare.queue.available", "ui.compare.queue.mutex_busy", "ui.compare.queue.truncated",
    "ui.compare.queue.scanned_slots", "ui.compare.queue.list_slots", "ui.compare.queue.scanned_live",
    "ui.compare.queue.start_offset", "ui.compare.queue.insertion_offset", "ui.compare.queue.dispatch_recursion",
    "ui.compare.queue.widget_update_request", "ui.compare.queue.widget_update_later",
    "ui.compare.queue.window_update_request", "ui.compare.queue.window_update_later",
    "ui.compare.queue.target_updates_current_batch", "ui.compare.queue.target_updates_outside_current_batch",
    "ui.compare.queue.scanned_priority_above_low", "ui.compare.queue.scanned_priority_low_or_below",
    "ui.compare.queue.sync_discard_condition", "ui.compare.queue.texture_lists", "ui.compare.queue.locked_texture_lists",
    "ui.compare.queue.native_valid", "ui.compare.queue.native_visible", "ui.compare.queue.native_iconic",
    "ui.compare.queue.native_has_update", "ui.compare.queue.native_update_left", "ui.compare.queue.native_update_top",
    "ui.compare.queue.native_update_right", "ui.compare.queue.native_update_bottom"}};

inline Values inspect(QWidget* widget) noexcept {
    Values values;
    values.fill(-1); // Unknown/unavailable must never look like an empty queue.
    values[Available] = values[MutexBusy] = values[Truncated] = 0;
    if (!widget || widget->thread() != QThread::currentThread()) return values;
    auto* handle = widget->windowHandle(); // Does not create a handle.
    const auto* priv = QWidgetPrivate::get(widget);
    values[SyncDiscardCondition] = priv->shouldDiscardSyncRequest();
    const auto* top = priv->maybeTopData(); // Never topData(), which can allocate.
    values[TextureLists] = top ? qint64(top->widgetTextures.size()) : 0;
    values[LockedTextureLists] = 0;
    if (top)
        for (const auto& texture : top->widgetTextures)
            if (texture && texture->isLocked()) ++values[LockedTextureLists];
#ifdef Q_OS_WIN
    const auto native = reinterpret_cast<HWND>(widget->internalWinId());
    values[NativeValid] = native && IsWindow(native);
    if (values[NativeValid]) {
        values[NativeVisible] = IsWindowVisible(native) != FALSE;
        values[NativeIconic] = IsIconic(native) != FALSE;
        RECT rectangle{};
        // FALSE: do not erase/validate/dispatch WM_PAINT or change the region.
        values[NativeHasUpdate] = GetUpdateRect(native, &rectangle, FALSE) != FALSE;
        values[NativeUpdateLeft] = rectangle.left;
        values[NativeUpdateTop] = rectangle.top;
        values[NativeUpdateRight] = rectangle.right;
        values[NativeUpdateBottom] = rectangle.bottom;
    }
#endif
    auto* data = QObjectPrivate::get(widget)->threadData.loadAcquire();
    if (!data) return values;
    auto& list = data->postEventList;
    if (!list.mutex.tryLock()) { values[MutexBusy] = 1; return values; }
    // All pointer inspection is protected by Qt's queue mutex; no logging,
    // QObject calls, allocation, event dispatch or retained pointers in here.
    const auto unlock = qScopeGuard([&list] { list.mutex.unlock(); });
    values[Available] = 1;
    values[ListSlots] = list.size();
    values[StartOffset] = list.startOffset;
    values[InsertionOffset] = list.insertionOffset;
    values[DispatchRecursion] = list.recursion;
    values[ScannedSlots] = qMin(list.size(), MaximumScannedSlots);
    values[Truncated] = list.size() > MaximumScannedSlots;
    for (size_t field = ScannedLive; field <= ScannedPriorityLowOrBelow; ++field)
        if (field != StartOffset && field != InsertionOffset && field != DispatchRecursion)
            values[field] = 0;
    for (qsizetype i = 0; i < values[ScannedSlots]; ++i) {
        const auto& posted = list.at(i);
        // Qt nulls pe.event before notify; the currently dispatched event is
        // intentionally absent. Counts of zero are not proof of lost updates.
        if (!posted.event) continue;
        ++values[ScannedLive];
        ++values[posted.priority > Qt::LowEventPriority ? ScannedPriorityAboveLow : ScannedPriorityLowOrBelow];
        if (posted.receiver != widget && (!handle || posted.receiver != handle)) continue;
        const auto type = posted.event->type();
        if (type != QEvent::UpdateRequest && type != QEvent::UpdateLater) continue;
        const bool isWidget = posted.receiver == widget;
        ++values[isWidget ? (type == QEvent::UpdateRequest ? WidgetUpdateRequests : WidgetUpdateLater)
                          : (type == QEvent::UpdateRequest ? WindowUpdateRequests : WindowUpdateLater)];
        ++values[list.recursion > 0 && i >= list.startOffset && i < list.insertionOffset
                     ? TargetUpdatesInCurrentBatch : TargetUpdatesOutsideCurrentBatch];
    }
    return values;
}
} // namespace compare_paint_queue_probe
