#pragma once

// Failure-only, public-Qt observation. Never dispatch events, change widget
// state, or create native handles. This is one sequential sample, not a history
// of the preceding wait and not an atomic Qt/Win32 snapshot.
#include "GuiFailureSnapshot.h"
#include <QAbstractScrollArea>
#include <QApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QScrollBar>
#include <QThread>
#include <QVariant>
#include <QWindow>
#include <chrono>
#include <initializer_list>
#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#endif

namespace browse_failure_snapshot {
using gui_failure_snapshot::identity;
using gui_failure_snapshot::property;
using gui_failure_snapshot::properties;
using gui_failure_snapshot::rectangle;
using gui_failure_snapshot::widgetState;
inline QJsonObject browserNativeState(const QWidget& browser) {
    return gui_failure_snapshot::nativeWindowState(browser);
}
inline QJsonObject capture(const QWidget& browser, const QAbstractScrollArea& grid,
                           quint64 beforePaintCount, int targetScroll, const QString& direction,
                           double elapsedMs) {
    const auto capturedAt = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto paint = grid.property("perfPaintCount");
    const auto complete = grid.property("perfVisibleComplete");
    const bool advanced = paint.toULongLong() > beforePaintCount;
    bool noPositiveInFlight = true;
    QJsonArray inFlight;
    const auto children = browser.findChildren<QObject*>();
    // Evaluate B even when A or C is false. Match the benchmark's full child
    // scan, while leaving missing properties null instead of inventing zeros.
    for (const auto* child : children) {
        const auto count = child->property("perfInFlight");
        if (count.toLongLong() > 0) noPositiveInFlight = false;
        if (!count.isValid()) continue;
        inFlight.append(QJsonObject{{"identity", identity(child)}, {"objectName", child->objectName()},
            {"properties", properties(*child, {"perfInFlight", "perfQueuedTasks", "perfActiveTasks",
                "perfPendingDeliveries", "perfWorkingImageBytes", "perfPendingDeliveryBytes",
                "perfGuiDeliveryImages", "perfGuiDeliveryBytes", "perfDrained"})}});
    }
    const auto* bar = grid.verticalScrollBar();
    return {{"schema", 1}, {"capturePhase", "after_failed_wait_before_browser_destruction"},
        {"observation", "sequential_failure_snapshot_not_wait_history"},
        {"capturedSteadyNs", QString::number(capturedAt)}, {"elapsedMs", elapsedMs}, {"direction", direction},
        {"predicates", QJsonObject{
            {"A_paintCountAdvanced", paint.isValid() ? QJsonValue(advanced) : QJsonValue(QJsonValue::Null)},
            {"B_noPositiveChildInFlight", noPositiveInFlight},
            {"C_visibleComplete", complete.isValid() ? QJsonValue(complete.toBool()) : QJsonValue(QJsonValue::Null)},
            {"waitPredicate", advanced && noPositiveInFlight && complete.toBool()}}},
        {"beforePaintCount", QJsonValue::fromVariant(QVariant::fromValue(beforePaintCount))},
        {"afterPaintCount", property(grid, "perfPaintCount")},
        {"scroll", QJsonObject{{"target", targetScroll}, {"actual", bar->value()},
            {"minimum", bar->minimum()}, {"maximum", bar->maximum()}, {"pageStep", bar->pageStep()}}},
        {"gridProperties", properties(grid, {"perfPaintCount", "perfFullPaintCount", "perfVisibleComplete",
            "perfVisibleImageCount", "perfPaintedCells", "perfCachePixelBytes", "perfCacheCount",
            "perfCacheBudgetBytes", "perfWindowPixelBytes", "perfOperationId", "perfParentId"})},
        {"childObjectCount", children.size()}, {"inFlightObjects", inFlight},
        {"browser", widgetState(browser)}, {"grid", widgetState(grid)}, {"viewport", widgetState(*grid.viewport())},
        {"browserNative", browserNativeState(browser)},
        {"activePopup", identity(QApplication::activePopupWidget())},
        {"activeModal", identity(QApplication::activeModalWidget())}};
}
} // namespace browse_failure_snapshot
