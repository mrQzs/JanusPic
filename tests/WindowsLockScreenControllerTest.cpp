#include "janus/ui/WindowsLockScreenController.h"

#include <QImage>
#include <QtTest>

using janus::ui::WindowsLockScreenController;
using janus::ui::WindowsLockScreenResult;

class WindowsLockScreenControllerTest final : public QObject {
    Q_OBJECT
private slots:
    void rejectsEmptyImageWithoutTouchingWindows();
    void nonWindowsReportsUnavailableForValidImage();
};

void WindowsLockScreenControllerTest::rejectsEmptyImageWithoutTouchingWindows() {
    WindowsLockScreenController controller;
    QFuture<WindowsLockScreenResult> future = controller.setImage(QImage());
    future.waitForFinished();
    const WindowsLockScreenResult result = future.result();
    QVERIFY(!result.changed);
    QVERIFY2(!result.errorMessage.trimmed().isEmpty(),
             "an empty image must produce a useful failure message");
}

void WindowsLockScreenControllerTest::nonWindowsReportsUnavailableForValidImage() {
#if defined(Q_OS_WIN)
    QSKIP("The Windows branch would change the interactive test machine lock screen.");
#else
    WindowsLockScreenController controller;
    QFuture<WindowsLockScreenResult> future = controller.setImage(QImage(8, 8, QImage::Format_ARGB32));
    future.waitForFinished();
    const WindowsLockScreenResult result = future.result();
    QVERIFY(!result.changed);
    QVERIFY(result.errorMessage.contains(QStringLiteral("Windows")));
#endif
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(WindowsLockScreenController, WindowsLockScreenControllerTest)
#include "WindowsLockScreenControllerTest.moc"
