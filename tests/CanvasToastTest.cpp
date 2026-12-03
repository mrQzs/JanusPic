#include "CanvasToast.h"

#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QSignalSpy>
#include <QToolButton>
#include <QWidget>
#include <QtTest>

using janus::ui::CanvasToast;

class CanvasToastTest : public QObject {
    Q_OBJECT
private slots:
    void constructsHiddenAndNullParentSafe();
    void twoArgAndFourArgPopupControlsVisibility();
    void actionButtonsDismissAndEmitSignals();
    void topAnchoredBottomInsetAndResizePositioning();
    void busySpinnerIconChangesAndTimeout();
};

void CanvasToastTest::constructsHiddenAndNullParentSafe() {
    CanvasToast nullToast(nullptr);
    QCOMPARE(nullToast.objectName(), QStringLiteral("canvasToast"));
    QVERIFY(!nullToast.isVisible());
    nullToast.setTopAnchored(true);
    nullToast.setBottomInset(24);
    nullToast.setIconId(QStringLiteral("clock"));
    nullToast.setIconColor(QColor(0x11, 0xaa, 0x55));
    nullToast.setBusy(true);
    nullToast.setBusy(false);
    nullToast.popup(QStringLiteral("Toast"), QStringLiteral("Undo"));
    QVERIFY(nullToast.isVisible());
    nullToast.dismiss();
    QVERIFY(!nullToast.isVisible());
}

void CanvasToastTest::twoArgAndFourArgPopupControlsVisibility() {
    QWidget host;
    host.resize(800, 600);
    CanvasToast toast(&host);
    auto* text = toast.findChild<QLabel*>(QStringLiteral("canvasToastText"));
    auto* detail = toast.findChild<QLabel*>(QStringLiteral("canvasToastDetail"));
    auto* act1 = toast.findChild<QToolButton*>(QStringLiteral("canvasToastAction"));
    auto* act2 = toast.findChild<QToolButton*>(QStringLiteral("canvasToastAction2"));
    QVERIFY(text && detail && act1 && act2);

    toast.popup(QStringLiteral("Switched"), QStringLiteral("Undo"));
    QCOMPARE(text->text(), QStringLiteral("Switched"));
    QVERIFY(!detail->isVisibleTo(&toast));
    QVERIFY(act1->isVisibleTo(&toast));
    QCOMPARE(act1->text(), QStringLiteral("Undo"));
    QVERIFY(!act2->isVisibleTo(&toast));

    toast.popup(QStringLiteral("Saved"), QStringLiteral("pic.png"),
                QStringLiteral("Open"), QStringLiteral("Reveal"));
    QVERIFY(detail->isVisibleTo(&toast));
    QCOMPARE(detail->text(), QStringLiteral("pic.png"));
    QVERIFY(act1->isVisibleTo(&toast));
    QVERIFY(act2->isVisibleTo(&toast));
    QCOMPARE(act2->text(), QStringLiteral("Reveal"));

    toast.popup(QStringLiteral("Done"));
    QVERIFY(!detail->isVisibleTo(&toast));
    QVERIFY(!act1->isVisibleTo(&toast));
    QVERIFY(!act2->isVisibleTo(&toast));
}

void CanvasToastTest::actionButtonsDismissAndEmitSignals() {
    QWidget host;
    host.resize(800, 600);
    CanvasToast toast(&host);
    auto* act1 = toast.findChild<QToolButton*>(QStringLiteral("canvasToastAction"));
    auto* act2 = toast.findChild<QToolButton*>(QStringLiteral("canvasToastAction2"));
    QVERIFY(act1 && act2);

    QSignalSpy spy1(&toast, &CanvasToast::actionTriggered);
    QSignalSpy spy2(&toast, &CanvasToast::secondaryTriggered);

    toast.popup(QStringLiteral("Ready"), QStringLiteral("Act1"));
    act1->click();
    QCOMPARE(spy1.count(), 1);
    QVERIFY(!toast.isVisibleTo(&host));

    toast.popup(QStringLiteral("Ready"), QStringLiteral("d"),
                QStringLiteral("Act1"), QStringLiteral("Act2"));
    act2->click();
    QCOMPARE(spy2.count(), 1);
    QVERIFY(!toast.isVisibleTo(&host));
}

void CanvasToastTest::topAnchoredBottomInsetAndResizePositioning() {
    QWidget host;
    host.resize(800, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    CanvasToast toast(&host);
    toast.setTimeout(5000);
    toast.popup(QStringLiteral("Bottom"));
    const int bottomY = toast.y();
    QVERIFY(bottomY > host.height() / 2);

    toast.setBottomInset(80);
    QCOMPARE(toast.y(), bottomY - 80);

    toast.setTopAnchored(true);
    QVERIFY(toast.y() < host.height() / 3);

    host.resize(520, 420);
    QCoreApplication::processEvents();
    const int expectedX = (host.width() - toast.width()) / 2;
    QVERIFY2(qAbs(toast.x() - expectedX) <= 1,
             qPrintable(QStringLiteral("expected x~%1 got %2").arg(expectedX).arg(toast.x())));
}

void CanvasToastTest::busySpinnerIconChangesAndTimeout() {
    QWidget host;
    host.resize(800, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    CanvasToast toast(&host);
    auto* icon = toast.findChild<QLabel*>(QStringLiteral("canvasToastIcon"));
    QVERIFY(icon);

    toast.setTimeout(5000);
    toast.popup(QStringLiteral("Processing"));
    toast.setBusy(true);
    QTest::qWait(140);  // allow spin timer ticks while visible
    QVERIFY(!icon->pixmap().isNull());

    toast.setBusy(false);
    toast.setIconId(QStringLiteral("clock"));
    toast.setIconId(QStringLiteral("clock"));  // no-op branch
    toast.setIconColor(QColor(0x00, 0xcc, 0xaa));
    QEvent fontEv(QEvent::FontChange);
    QCoreApplication::sendEvent(&toast, &fontEv);
    QVERIFY(!icon->pixmap().isNull());

    toast.setTimeout(50);
    toast.popup(QStringLiteral("AutoHide"));
    QVERIFY(toast.isVisibleTo(&host));
    QTRY_VERIFY(!toast.isVisibleTo(&host));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(CanvasToast, CanvasToastTest)
#include "CanvasToastTest.moc"
