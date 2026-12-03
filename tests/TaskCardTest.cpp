#include "TaskCard.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QImage>
#include <QLabel>
#include <QSignalSpy>
#include <QToolButton>
#include <QWidget>
#include <QtTest>

using janus::ui::TaskCard;

class TaskCardTest : public QObject {
    Q_OBJECT
private slots:
    void constructsHiddenWithNamedChildren();
    void nullParentSafe();
    void setTaskFormattingAndClamping();
    void popupAutoHidesAfterTimeout();
    void viewButtonDismissesAndEmitsSignal();
    void setColorsFontChangeAndPaint();
    void parentResizeRecentersWhenVisible();
};

void TaskCardTest::constructsHiddenWithNamedChildren() {
    QWidget host;
    host.resize(800, 600);
    TaskCard card(&host);
    QCOMPARE(card.objectName(), QStringLiteral("taskCard"));
    QVERIFY(!card.isVisibleTo(&host));
    QVERIFY(card.findChild<QLabel*>(QStringLiteral("taskCardTitle")));
    QVERIFY(card.findChild<QLabel*>(QStringLiteral("taskCardReadout")));
    QVERIFY(card.findChild<QToolButton*>(QStringLiteral("taskCardView")));
}

void TaskCardTest::nullParentSafe() {
    TaskCard card(nullptr);
    card.setTask(QStringLiteral("Export"), 1, 4, 3);
    card.setColors(QColor(0x11, 0x22, 0x33), QColor(0x44, 0x55, 0x66),
                   QColor(0x77, 0x88, 0x99), QColor(0xaa, 0xbb, 0xcc));
    card.popup(50);
    QVERIFY(card.isVisible());
    card.dismiss();
    QVERIFY(!card.isVisible());
}

void TaskCardTest::setTaskFormattingAndClamping() {
    QWidget host;
    host.resize(800, 600);
    TaskCard card(&host);
    auto* title = card.findChild<QLabel*>(QStringLiteral("taskCardTitle"));
    auto* readout = card.findChild<QLabel*>(QStringLiteral("taskCardReadout"));
    QVERIFY(title && readout);

    card.setTask(QStringLiteral("Batch"), 2, 10, 15);
    QVERIFY(title->text().contains(QStringLiteral("Batch")));
    QCOMPARE(readout->text(), QStringLiteral("3 / 10 · 剩余 ~15s"));
    QVERIFY(!card.accessibleName().isEmpty());
    QVERIFY(card.toolTip().contains(QStringLiteral("Batch")));

    card.setTask(QStringLiteral("Batch"), 0, 5, -1);
    QCOMPARE(readout->text(), QStringLiteral("1 / 5"));
    QVERIFY(!readout->text().contains(QStringLiteral("剩余")));

    // done > total clamps displayed position to total
    card.setTask(QStringLiteral("Batch"), 12, 5, 0);
    QCOMPARE(readout->text(), QStringLiteral("5 / 5 · 剩余 ~0s"));

    // total == 0 boundary
    card.setTask(QStringLiteral("Batch"), 0, 0, -1);
    QCOMPARE(readout->text(), QStringLiteral("1 / 0"));

    // negative done with total == 0
    card.setTask(QStringLiteral("Batch"), -1, 0, -1);
    QCOMPARE(readout->text(), QStringLiteral("0 / 0"));
}

void TaskCardTest::popupAutoHidesAfterTimeout() {
    QWidget host;
    host.resize(800, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    TaskCard card(&host);
    card.setTask(QStringLiteral("Convert"), 1, 5, 4);
    card.popup(60);
    QVERIFY(card.isVisibleTo(&host));
    QTRY_VERIFY(!card.isVisibleTo(&host));
}

void TaskCardTest::viewButtonDismissesAndEmitsSignal() {
    QWidget host;
    host.resize(800, 600);
    TaskCard card(&host);
    card.setTask(QStringLiteral("Batch"), 1, 3, 2);
    card.popup(5000);
    QVERIFY(card.isVisibleTo(&host));

    auto* viewBtn = card.findChild<QToolButton*>(QStringLiteral("taskCardView"));
    QVERIFY(viewBtn);
    QSignalSpy spy(&card, &TaskCard::viewRequested);
    viewBtn->click();
    QCOMPARE(spy.count(), 1);
    QVERIFY(!card.isVisibleTo(&host));
}

void TaskCardTest::setColorsFontChangeAndPaint() {
    QWidget host;
    host.resize(800, 600);
    TaskCard card(&host);
    card.setTask(QStringLiteral("Paint"), 3, 10, 7);
    card.setColors(QColor(0x00, 0xaa, 0xcc), QColor(0x20, 0x24, 0x2c),
                   QColor(0x40, 0x48, 0x54), QColor(0x00, 0xd4, 0xff));
    card.popup(5000);

    QFont f = card.font();
    f.setPixelSize(18);
    card.setFont(f);
    QEvent fontEv(QEvent::FontChange);
    QCoreApplication::sendEvent(&card, &fontEv);

    const QImage rendered = card.grab().toImage();
    QVERIFY(!rendered.isNull());
    QVERIFY(rendered.width() > 0 && rendered.height() > 0);
}

void TaskCardTest::parentResizeRecentersWhenVisible() {
    QWidget host;
    host.resize(800, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    TaskCard card(&host);
    card.setTask(QStringLiteral("Resize"), 0, 2, 1);
    card.popup(5000);

    host.resize(520, 400);
    QCoreApplication::processEvents();
    const int expectedX = (host.width() - card.width()) / 2;
    QVERIFY2(qAbs(card.x() - expectedX) <= 2,
             qPrintable(QStringLiteral("expected x~%1 got %2").arg(expectedX).arg(card.x())));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(TaskCard, TaskCardTest)
#include "TaskCardTest.moc"
