#include "janus/ui/WindowsFileExplorerController.h"
#include "janus/ui/WindowsOpenWithController.h"

#include <QtTest>
#include <QCoreApplication>
#include <QFuture>

using janus::ui::WindowsFileExplorerController;
using janus::ui::WindowsFileExplorerResult;
using janus::ui::WindowsOpenWithController;

class WindowsShellActionsTest : public QObject {
    Q_OBJECT
private slots:
    void openWithRejectsMissingFileWithoutThrowing();
    void openWithRejectsEmptyPathWithoutThrowing();
    void fileExplorerRejectsMissingFileOnWorker();
    void fileExplorerRejectsEmptyPathOnWorker();
};

void WindowsShellActionsTest::openWithRejectsMissingFileWithoutThrowing() {
    QString error;
    QVERIFY(!WindowsOpenWithController::show(
        0, QStringLiteral("Z:/no/such/januspic-open-with.png"), &error));
    QVERIFY(!error.isEmpty());
}

void WindowsShellActionsTest::openWithRejectsEmptyPathWithoutThrowing() {
    QString error;
    QVERIFY(!WindowsOpenWithController::show(0, {}, &error));
    QVERIFY(!error.isEmpty());
}

void WindowsShellActionsTest::fileExplorerRejectsMissingFileOnWorker() {
    QFuture<WindowsFileExplorerResult> future =
        WindowsFileExplorerController::open(
            QStringLiteral("Z:/no/such/januspic-file-explorer.png"));
    future.waitForFinished();
    QVERIFY(!future.result().opened);
    QVERIFY(!future.result().errorMessage.isEmpty());
}

void WindowsShellActionsTest::fileExplorerRejectsEmptyPathOnWorker() {
    QFuture<WindowsFileExplorerResult> future =
        WindowsFileExplorerController::open({});
    future.waitForFinished();
    QVERIFY(!future.result().opened);
    QVERIFY(!future.result().errorMessage.isEmpty());
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(WindowsShellActions) {
    QCoreApplication app(argc, argv);
    WindowsShellActionsTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "WindowsShellActionsTest.moc"
