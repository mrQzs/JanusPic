#pragma once

// Failure-only public Qt/Win32 observations. The caller must run on the GUI
// thread. No event dispatch, native-handle creation or widget state changes.
#include <QApplication>
#include <QJsonObject>
#include <QThread>
#include <QVariant>
#include <QWidget>
#include <QWindow>
#include <initializer_list>
#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#endif

namespace gui_failure_snapshot {
inline QJsonObject rectangle(const QRect& value) {
    return {{"x", value.x()}, {"y", value.y()}, {"width", value.width()}, {"height", value.height()}};
}
inline QJsonValue identity(const QObject* object) {
    if (!object) return QJsonValue::Null;
    return QJsonObject{{"id", QString::number(reinterpret_cast<quintptr>(object))},
        {"class", QString::fromLatin1(object->metaObject()->className())}};
}
inline QJsonValue property(const QObject& object, const char* name) {
    const auto value = object.property(name);
    return value.isValid() ? QJsonValue::fromVariant(value) : QJsonValue(QJsonValue::Null);
}
inline QJsonObject properties(const QObject& object, std::initializer_list<const char*> names) {
    QJsonObject result;
    for (const auto* name : names) result.insert(QString::fromLatin1(name), property(object, name));
    return result;
}
inline QJsonObject widgetState(const QWidget& widget) {
    QJsonValue window = QJsonValue::Null;
    if (const auto* existing = widget.windowHandle()) {
        window = QJsonObject{{"identity", identity(existing)}, {"visible", existing->isVisible()},
            {"exposed", existing->isExposed()}, {"windowState", int(existing->windowState())},
            {"geometry", rectangle(existing->geometry())}};
    }
    return {{"identity", identity(&widget)}, {"parent", identity(widget.parentWidget())},
        {"objectName", widget.objectName()}, {"visible", widget.isVisible()},
        {"hidden", widget.isHidden()}, {"updatesEnabled", widget.updatesEnabled()},
        {"mapped", widget.testAttribute(Qt::WA_Mapped)}, {"windowState", int(widget.windowState())},
        {"rect", rectangle(widget.rect())}, {"geometry", rectangle(widget.geometry())},
        {"existingQWindow", window}};
}
#ifdef Q_OS_WIN
inline QJsonObject nativeState(HWND hwnd) {
    QJsonObject result{{"hwnd", QString::number(reinterpret_cast<quintptr>(hwnd))},
        {"pid", QJsonValue::Null}, {"tid", QJsonValue::Null}, {"sameProcess", QJsonValue::Null},
        {"valid", QJsonValue::Null}, {"visible", QJsonValue::Null}, {"iconic", QJsonValue::Null},
        {"placement", QJsonValue::Null}, {"qtWidget", QJsonValue::Null}};
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (!pid || !tid) return result;
    result.insert("pid", qint64(pid)); result.insert("tid", qint64(tid));
    const bool sameProcess = pid == GetCurrentProcessId();
    result.insert("sameProcess", sameProcess);
    // Owner identity may be foreign. No state/placement/Qt lookup until its
    // process identity is known to be ours; no titles or external enumeration.
    if (!sameProcess) return result;
    const bool valid = IsWindow(hwnd) != FALSE;
    result.insert("valid", valid);
    if (!valid) return result;
    result.insert("visible", IsWindowVisible(hwnd) != FALSE);
    result.insert("iconic", IsIconic(hwnd) != FALSE);
    WINDOWPLACEMENT placement{}; placement.length = sizeof(placement);
    if (GetWindowPlacement(hwnd, &placement)) {
        const auto& rect = placement.rcNormalPosition;
        result.insert("placement", QJsonObject{{"showCommand", int(placement.showCmd)},
            {"flags", qint64(placement.flags)},
            {"normalRect", rectangle(QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top))}});
    }
    const auto* widget = QWidget::find(reinterpret_cast<WId>(hwnd));
    if (widget && widget->thread() == QThread::currentThread()) result.insert("qtWidget", widgetState(*widget));
    return result;
}
#endif
inline QJsonObject nativeWindowState(const QWidget& windowWidget) {
    QJsonObject result{{"supported", false}, {"existingHandle", QJsonValue::Null},
        {"window", QJsonValue::Null}, {"owner", QJsonValue::Null}};
#ifdef Q_OS_WIN
    result.insert("supported", true);
    // Inspect only this widget's existing HWND; never create native handles.
    const auto hwnd = reinterpret_cast<HWND>(windowWidget.internalWinId());
    result.insert("existingHandle", hwnd != nullptr);
    if (hwnd) {
        const auto window = nativeState(hwnd);
        result.insert("window", window);
        if (window.value("valid").toBool())
            if (const auto owner = GetWindow(hwnd, GW_OWNER)) result.insert("owner", nativeState(owner));
    }
#else
    Q_UNUSED(windowWidget);
#endif
    return result;
}
} // namespace gui_failure_snapshot
