#include "janus/ui/WindowsShareController.h"

#include <QtTest>
#include <QTemporaryDir>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

using janus::ui::WindowsShareController;

class WindowsShareControllerTest final : public QObject {
    Q_OBJECT
private slots:
    void rejectsInvalidOwnerWithoutThrowing();
    void rejectsMissingImageWithoutThrowing();
};

void WindowsShareControllerTest::rejectsInvalidOwnerWithoutThrowing() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("share.png"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("png-placeholder");
    file.close();

    WindowsShareController controller;
    QString error;
    QVERIFY(!controller.showShareUI(0, path, &error));
    QVERIFY(!error.trimmed().isEmpty());
}

void WindowsShareControllerTest::rejectsMissingImageWithoutThrowing() {
    WindowsShareController controller;
    QString error;
#if defined(Q_OS_WIN)
    const auto owner = reinterpret_cast<quintptr>(GetDesktopWindow());
#else
    const auto owner = quintptr(0);
#endif
    QVERIFY(!controller.showShareUI(owner,
                                   QStringLiteral("C:/januspic-share-missing.png"),
                                   &error));
    QVERIFY(!error.trimmed().isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(WindowsShareController, WindowsShareControllerTest)
#include "WindowsShareControllerTest.moc"
