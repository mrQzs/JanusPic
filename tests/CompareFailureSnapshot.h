#pragma once

#include "GuiFailureSnapshot.h"
#include <QJsonArray>
#include <chrono>

namespace compare_failure_snapshot {
inline QJsonObject capture(const QWidget& parent, const QWidget* comparison,
                           int expectedPanes, quint64 beforePaintCount, double elapsedMs) {
    using namespace gui_failure_snapshot;
    if (!qApp || QThread::currentThread() != qApp->thread()
        || parent.thread() != QThread::currentThread()
        || (comparison && comparison->thread() != QThread::currentThread()))
        return {{"schema", 1}, {"captureFailed", "not_gui_thread"}};
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    QJsonObject result{{"schema", 1}, {"capturePhase", "after_failed_wait_before_window_destruction"},
        {"observation", "sequential_failure_snapshot_not_wait_history"},
        {"capturedSteadyNs", QString::number(now)}, {"elapsedMs", elapsedMs},
        {"expectedPaneCount", expectedPanes}, {"beforePaintCount", qint64(beforePaintCount)},
        {"parent", widgetState(parent)}, {"parentNative", nativeWindowState(parent)},
        {"comparison", QJsonValue::Null}, {"comparisonNative", QJsonValue::Null},
        {"properties", QJsonValue::Null}, {"loaders", QJsonValue::Null},
        {"activePopup", identity(QApplication::activePopupWidget())},
        {"activeModal", identity(QApplication::activeModalWidget())}};
    if (!comparison) return result;
    result.insert("comparison", widgetState(*comparison));
    result.insert("comparisonNative", nativeWindowState(*comparison));
    result.insert("properties", properties(*comparison, {"perfOperationId", "perfParentId",
        "perfPaintCount", "perfPaintedPaneCount", "perfCacheBytes", "perfHeldBytes", "perfHeldCount"}));
    QJsonArray loaders;
    for (const auto* child : comparison->findChildren<QObject*>()) {
        if (!child->property("perfInFlight").isValid()) continue;
        loaders.append(QJsonObject{{"identity", identity(child)},
            {"properties", properties(*child, {"perfInFlight", "perfQueued", "perfCacheBytes",
                "perfCacheCount", "perfPendingBytes", "perfProcessingBytes", "perfDrained"})}});
    }
    result.insert("loaders", loaders);
    return result;
}
} // namespace compare_failure_snapshot
