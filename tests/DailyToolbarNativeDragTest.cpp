#include "DailyToolbarLayoutDialog.h"

#include <QtTest>
#include <QApplication>
#include <QListWidget>
#include <QLabel>
#include <QPushButton>
#include <QPointer>
#include <QScreen>
#include <QTreeWidget>
#include <QDir>
#include <QDrag>
#include <QDropEvent>
#include <QMimeData>
#include <QScopeGuard>
#include <atomic>
#include <thread>
#include <chrono>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

using namespace janus::ui;
using namespace std::chrono_literals;

namespace {
class DragTrace final : public QObject {
public:
    int enters = 0;
    int moves = 0;
    int drops = 0;
    QPointF dropPosition;
    QByteArray payload;
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() == QEvent::DragEnter) ++enters;
        if (event->type() == QEvent::DragMove) ++moves;
        if (event->type() == QEvent::Drop) {
            ++drops;
            auto* drop = static_cast<QDropEvent*>(event);
            dropPosition = drop->position();
            payload = drop->mimeData()->data("application/x-janus-daily-toolbar-tools");
        }
        return false;
    }
};
QList<QPointer<QDrag>> existingDrags() {
    QList<QPointer<QDrag>> result;
    for (auto* drag : qApp->findChildren<QDrag*>()) result.append(drag);
    return result;
}

bool hasNewDrag(const QList<QPointer<QDrag>>& previous) {
    for (auto* drag : qApp->findChildren<QDrag*>()) {
        bool old = false;
        for (const auto& value : previous) old |= value.data() == drag;
        if (!old) return true;
    }
    return false;
}

QTreeWidgetItem* toolItem(QTreeWidget* tree, const QString& id) {
    QTreeWidgetItemIterator it(tree);
    while (*it) {
        if ((*it)->data(0, Qt::UserRole).toStringList() == QStringList{id}) return *it;
        ++it;
    }
    return nullptr;
}

bool physicalPoint(QWidget* widget, QPoint local, POINT& point) {
    QCursor::setPos(widget->mapToGlobal(local));
    return GetCursorPos(&point);
}

bool nativeMouse(DWORD flags) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = flags;
    return SendInput(1, &input, sizeof(input)) == 1;
}

void capture(QWidget* widget, const QString& name) {
    const QString directory = qEnvironmentVariable("JANUS_DAILY_CAPTURE_DIR");
    if (directory.isEmpty()) return;
    QDir().mkpath(directory);
    qInfo() << "Native capture DPR" << widget->devicePixelRatioF()
            << "logical size" << widget->size();
    QVERIFY(widget->grab().save(QDir(directory).filePath(name + QStringLiteral(".png"))));
}

void present(QWidget* widget) {
    widget->setWindowFlag(Qt::WindowStaysOnTopHint);
    widget->resize(850, 650);
    widget->move(widget->screen()->availableGeometry().center() - widget->rect().center());
    widget->show();
    widget->raise();
    widget->activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(widget));
    QTRY_COMPARE(GetForegroundWindow(), reinterpret_cast<HWND>(widget->winId()));
    // Consecutive test processes place the same row at the same screen point.
    // Let Windows' previous click expire, or the next press is a double-click
    // (QAbstractItemView intentionally suppresses dragging that gesture).
    QTest::qWait(int(GetDoubleClickTime()) + 50);
}

// These are OS mouse packets, not calls to the layout model or synthetic
// QDropEvent. Qt starts a real QDrag/OLE operation from its item view.
void nativeDrag(QWidget* source, QPoint from, QWidget* target, QPoint to) {
    source->window()->raise();
    source->window()->activateWindow();
    QTRY_COMPARE(GetForegroundWindow(), reinterpret_cast<HWND>(source->window()->winId()));
    QTest::qWait(int(GetDoubleClickTime()) + 50);
    POINT original{};
    QVERIFY(GetCursorPos(&original));
    const auto cleanup = qScopeGuard([&] {
        nativeMouse(MOUSEEVENTF_LEFTUP);
        SetCursorPos(original.x, original.y);
    });
    POINT start{}, end{};
    QVERIFY(physicalPoint(source, from, start));
    QVERIFY(physicalPoint(target, to, end));
    std::atomic_bool finished = false;
    std::atomic_bool sent = true;
    std::atomic_bool dragStarted = false;
    DragTrace trace;
    target->installEventFilter(&trace);
    const auto previousDrags = existingDrags();
    QTimer observeDrag;
    observeDrag.setInterval(5);
    QObject::connect(&observeDrag, &QTimer::timeout, qApp, [&] {
        if (hasNewDrag(previousDrags)) dragStarted = true;
    });
    observeDrag.start();
    std::jthread input([&] {
        if (!SetCursorPos(start.x, start.y)) sent = false;
        std::this_thread::sleep_for(60ms);
        if (!nativeMouse(MOUSEEVENTF_LEFTDOWN)) sent = false;
        std::this_thread::sleep_for(100ms);
        // Wait for actual drag construction instead of assuming the UI thread
        // has consumed the first move packet by an arbitrary short deadline.
        for (int attempt = 0; attempt < 40 && !dragStarted.load(); ++attempt) {
            if (!SetCursorPos(start.x + 24 + (attempt % 2) * 4, start.y)) sent = false;
            std::this_thread::sleep_for(25ms);
        }
        for (int step = 1; step <= 12; ++step) {
            if (!SetCursorPos(start.x + (end.x - start.x) * step / 12,
                              start.y + (end.y - start.y) * step / 12)) sent = false;
            std::this_thread::sleep_for(25ms);
        }
        std::this_thread::sleep_for(100ms);
        if (!nativeMouse(MOUSEEVENTF_LEFTUP)) sent = false;
        finished = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(finished.load(), 4000);
    QVERIFY(sent.load());
    QVERIFY(dragStarted.load());
    QTest::qWait(100);
    qInfo() << "Native drag" << from << "->" << to << "physical"
            << start.x << start.y << end.x << end.y << "events"
            << trace.enters << trace.moves << trace.drops << trace.dropPosition << trace.payload;
}
}

class DailyToolbarNativeDragTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void nativeGroupingSplitAndCrossList();
    void nativeDragCloseDoesNotUseDestroyedEditor();
};

void DailyToolbarNativeDragTest::initTestCase() {
    if (qEnvironmentVariableIntValue("JANUS_TEST_NATIVE_DRAG") != 1)
        QSKIP("OS mouse injection is opt-in: set JANUS_TEST_NATIVE_DRAG=1 on an interactive test desktop");
    if (qEnvironmentVariable("QT_QPA_PLATFORM") != QStringLiteral("windows"))
        QSKIP("Requires native Windows OLE drag/drop");
    const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) QSKIP("No accessible interactive input desktop");
    CloseDesktop(desktop);
}

void DailyToolbarNativeDragTest::nativeGroupingSplitAndCrossList() {
    if (qEnvironmentVariable("QT_QPA_PLATFORM") != QStringLiteral("windows"))
        QSKIP("Requires native Windows OLE drag/drop and a visible desktop");
    DailyToolbarLayoutDialog dialog(DailyToolbarLayoutModel::defaults());
    present(&dialog);
    for (auto* label : dialog.findChildren<QLabel*>()) {
        QVERIFY(label->isVisible());
        QVERIFY(dialog.rect().contains(QRect(label->mapTo(&dialog, QPoint()), label->size())));
    }
    for (auto* button : dialog.findChildren<QPushButton*>()) {
        QVERIFY(button->isVisible());
        QVERIFY(dialog.rect().contains(QRect(button->mapTo(&dialog, QPoint()), button->size())));
        QVERIFY(button->width() >= button->fontMetrics().horizontalAdvance(button->text()));
    }
    auto* visible = dialog.findChild<QTreeWidget*>(QStringLiteral("dailyToolbarVisibleList"));
    auto* hidden = dialog.findChild<QListWidget*>(QStringLiteral("dailyToolbarHiddenList"));
    QVERIFY(visible && hidden);
    auto* browse = toolItem(visible, QStringLiteral("browse"));
    auto* open = toolItem(visible, QStringLiteral("open"));
    QVERIFY(browse && open);
    nativeDrag(visible->viewport(), visible->visualItemRect(browse).center(),
               visible->viewport(), visible->visualItemRect(open).center());
    QCOMPARE(dialog.result().positions.first(), (QStringList{"open", "browse"}));
    capture(&dialog, QStringLiteral("daily-layout-native-group"));
    browse = toolItem(visible, QStringLiteral("browse"));
    QVERIFY(browse && browse->parent());
    nativeDrag(visible->viewport(), visible->visualItemRect(browse).center(),
               hidden->viewport(), QPoint(40, 40));
    QCOMPARE(dialog.result().hidden, QStringList{"browse"});
    QCOMPARE(dialog.result().positions.first(), QStringList{"open"});
    open = toolItem(visible, QStringLiteral("open"));
    nativeDrag(hidden->viewport(), hidden->visualItemRect(hidden->item(0)).center(),
               visible->viewport(), visible->visualItemRect(open).center());
    QCOMPARE(dialog.result().positions.first(), (QStringList{"open", "browse"}));
    QVERIFY(dialog.result().hidden.isEmpty());
    // Split by dropping a group member onto a top-level row edge.
    browse = toolItem(visible, QStringLiteral("browse"));
    auto* prev = toolItem(visible, QStringLiteral("prev"));
    QVERIFY(browse && prev);
    const QRect prevRect = visible->visualItemRect(prev);
    const QPoint splitTarget(prevRect.center().x(), prevRect.top() + qMax(2, prevRect.height() / 8));
    nativeDrag(visible->viewport(), visible->visualItemRect(browse).center(),
               visible->viewport(), splitTarget);
    qInfo() << "Native split target" << splitTarget << "row" << prevRect
            << "positions" << dialog.result().positions;
    QCOMPARE(dialog.result().positions[0], QStringList{"open"});
    QCOMPARE(dialog.result().positions[1], QStringList{"browse"});
    QCOMPARE(dialog.result().positions[2], QStringList{"prev"});
}

void DailyToolbarNativeDragTest::nativeDragCloseDoesNotUseDestroyedEditor() {
    if (qEnvironmentVariable("QT_QPA_PLATFORM") != QStringLiteral("windows"))
        QSKIP("Requires native Windows OLE drag/drop and a visible desktop");
    QPointer<DailyToolbarLayoutDialog> dialog = new DailyToolbarLayoutDialog(DailyToolbarLayoutModel::defaults());
    POINT original{};
    QVERIFY(GetCursorPos(&original));
    const auto cleanup = qScopeGuard([&] {
        nativeMouse(MOUSEEVENTF_LEFTUP);
        SetCursorPos(original.x, original.y);
        delete dialog.data();
    });
    present(dialog);
    auto* visible = dialog->findChild<QTreeWidget*>(QStringLiteral("dailyToolbarVisibleList"));
    auto* browse = toolItem(visible, QStringLiteral("browse"));
    POINT start{};
    QVERIFY(physicalPoint(visible->viewport(), visible->visualItemRect(browse).center(), start));
    std::atomic_bool finished = false;
    std::atomic_bool sent = true;
    std::atomic_bool enteredDrag = false;
    const auto previousDrags = existingDrags();
    std::jthread input([&] {
        if (!SetCursorPos(start.x, start.y)) sent = false;
        if (!nativeMouse(MOUSEEVENTF_LEFTDOWN)) sent = false;
        std::this_thread::sleep_for(100ms);
        for (int attempt = 0; attempt < 60 && !enteredDrag.load(); ++attempt) {
            if (!SetCursorPos(start.x + 35 + (attempt % 2) * 4, start.y)) sent = false;
            std::this_thread::sleep_for(25ms);
        }
        std::this_thread::sleep_for(80ms);
        if (!nativeMouse(MOUSEEVENTF_LEFTUP)) sent = false;
        finished = true;
    });
    QTimer closeDuringDrag;
    closeDuringDrag.setInterval(10);
    connect(&closeDuringDrag, &QTimer::timeout, qApp, [&] {
        if (!dialog || !hasNewDrag(previousDrags)
            || !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return;
        enteredDrag = true;
        closeDuringDrag.stop();
        delete dialog.data(); // actual active drag source, not a timing guess
    });
    closeDuringDrag.start();
    QTRY_VERIFY_WITH_TIMEOUT(finished.load(), 4000);
    QVERIFY(sent.load());
    QVERIFY(enteredDrag.load());
    QTRY_VERIFY(dialog.isNull());
}

int main(int argc, char** argv) {
    // Qt's Windows logger may use the debugger without a console. An explicit
    // process code lets CTest report the opt-in gate as Skipped reliably.
    if (qEnvironmentVariableIntValue("JANUS_TEST_NATIVE_DRAG") != 1) return 77;
    if (qEnvironmentVariable("QT_QPA_PLATFORM") != QStringLiteral("windows")) return 77;
    const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) return 77;
    CloseDesktop(desktop);
    QApplication application(argc, argv);
    DailyToolbarNativeDragTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "DailyToolbarNativeDragTest.moc"
