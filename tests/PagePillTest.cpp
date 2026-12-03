#include "PagePill.h"

#include <QCoreApplication>
#include <QLabel>
#include <QSignalSpy>
#include <QToolButton>
#include <QWidget>
#include <QtTest>

using janus::ui::PagePill;

class PagePillTest : public QObject {
    Q_OBJECT
private slots:
    void nullParentAndSingleOrInvalidTotalHides();
    void multiPageBoundsAndSignals();
    void loadingVsSettledAndAccentStyling();
    void topInsetAndParentResizePositioning();
};

void PagePillTest::nullParentAndSingleOrInvalidTotalHides() {
    PagePill nullPill(nullptr);
    QCOMPARE(nullPill.objectName(), QStringLiteral("pagePill"));
    QVERIFY(!nullPill.isVisible());
    nullPill.setPage(1, 3, false);
    QVERIFY(nullPill.isVisible());
    nullPill.setPage(1, 1, false);
    QVERIFY(!nullPill.isVisible());

    QWidget host;
    host.resize(800, 600);
    PagePill pill(&host);
    QVERIFY(!pill.isVisibleTo(&host));

    pill.setPage(1, 1, false);
    QVERIFY(!pill.isVisibleTo(&host));
    pill.setPage(0, 0, false);
    QVERIFY(!pill.isVisibleTo(&host));
    pill.setPage(1, -5, false);
    QVERIFY(!pill.isVisibleTo(&host));
}

void PagePillTest::multiPageBoundsAndSignals() {
    QWidget host;
    host.resize(800, 600);
    PagePill pill(&host);
    auto* prev = pill.findChild<QToolButton*>(QStringLiteral("pagePillPrev"));
    auto* next = pill.findChild<QToolButton*>(QStringLiteral("pagePillNext"));
    QVERIFY(prev && next);

    QSignalSpy prevSpy(&pill, &PagePill::prevRequested);
    QSignalSpy nextSpy(&pill, &PagePill::nextRequested);

    pill.setPage(1, 5, false);
    QVERIFY(pill.isVisibleTo(&host));
    QCOMPARE(pill.text(), QStringLiteral("第 1 / 5 页"));
    QVERIFY(!prev->isEnabled());
    QVERIFY(next->isEnabled());

    pill.setPage(3, 5, false);
    QCOMPARE(pill.text(), QStringLiteral("第 3 / 5 页"));
    QVERIFY(prev->isEnabled());
    QVERIFY(next->isEnabled());
    prev->click();
    next->click();
    QCOMPARE(prevSpy.count(), 1);
    QCOMPARE(nextSpy.count(), 1);

    pill.setPage(5, 5, false);
    QVERIFY(prev->isEnabled());
    QVERIFY(!next->isEnabled());
}

void PagePillTest::loadingVsSettledAndAccentStyling() {
    QWidget host;
    host.resize(800, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    PagePill pill(&host);
    auto* label = pill.findChild<QLabel*>(QStringLiteral("pagePillText"));
    QVERIFY(label);

    pill.setPage(2, 5, true);
    QVERIFY(label->text().contains(QStringLiteral("#A9ACB5")));

    pill.setAccent(QColor(0x12, 0xab, 0x34));
    pill.setPage(2, 5, false);
    QVERIFY(label->text().contains(QStringLiteral("#12ab34")));

    pill.setAccent(QColor(0xfe, 0x10, 0x20));
    QVERIFY(label->text().contains(QStringLiteral("#fe1020")));
}

void PagePillTest::topInsetAndParentResizePositioning() {
    QWidget host;
    host.resize(800, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    PagePill pill(&host);
    pill.setPage(2, 6, false);
    QCOMPARE(pill.y(), 16);

    pill.setTopInset(48);
    QCOMPARE(pill.y(), 64);
    pill.setTopInset(48);  // no-op branch
    QCOMPARE(pill.y(), 64);

    host.resize(500, 400);
    QCoreApplication::processEvents();
    const int expectedX = (host.width() - pill.width()) / 2;
    QVERIFY2(qAbs(pill.x() - expectedX) <= 1,
             qPrintable(QStringLiteral("expected x~%1 got %2").arg(expectedX).arg(pill.x())));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PagePill, PagePillTest)
#include "PagePillTest.moc"
