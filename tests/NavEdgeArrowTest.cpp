#include "NavEdgeArrow.h"

#include <QCoreApplication>
#include <QEnterEvent>
#include <QEvent>
#include <QFont>
#include <QImage>
#include <QSignalSpy>
#include <QtTest>

using janus::ui::NavEdgeArrow;

class NavEdgeArrowTest : public QObject {
    Q_OBJECT
private slots:
    void directionsSetObjectNamesTooltipsAndClickSignal();
    void sizeHintScalesWithFont();
    void retintAndHoverChangeRenderedPixels();
};

void NavEdgeArrowTest::directionsSetObjectNamesTooltipsAndClickSignal() {
    NavEdgeArrow prev(NavEdgeArrow::Direction::Prev);
    NavEdgeArrow next(NavEdgeArrow::Direction::Next);

    QCOMPARE(prev.objectName(), QStringLiteral("navPrevArrow"));
    QCOMPARE(next.objectName(), QStringLiteral("navNextArrow"));
    QVERIFY(prev.toolTip().contains(QStringLiteral("←")));
    QVERIFY(next.toolTip().contains(QStringLiteral("→")));
    QVERIFY(!prev.accessibleName().isEmpty());
    QVERIFY(!next.accessibleName().isEmpty());

    QSignalSpy prevSpy(&prev, &NavEdgeArrow::clicked);
    QSignalSpy nextSpy(&next, &NavEdgeArrow::clicked);
    prev.click();
    next.click();
    QCOMPARE(prevSpy.count(), 1);
    QCOMPARE(nextSpy.count(), 1);
}

void NavEdgeArrowTest::sizeHintScalesWithFont() {
    NavEdgeArrow arrow(NavEdgeArrow::Direction::Prev);
    const QSize base = arrow.sizeHint();
    QVERIFY(base.width() >= 28);
    QCOMPARE(base.width(), base.height());

    QFont large = arrow.font();
    large.setPixelSize(28);
    arrow.setFont(large);
    const QSize scaled = arrow.sizeHint();
    QVERIFY(scaled.width() > base.width());
    QCOMPARE(scaled.width(), scaled.height());
}

void NavEdgeArrowTest::retintAndHoverChangeRenderedPixels() {
    NavEdgeArrow arrow(NavEdgeArrow::Direction::Next);
    arrow.resize(arrow.sizeHint());
    arrow.retint({QColor(0x18, 0x1a, 0x20), QColor(0xe8, 0xec, 0xf2), QColor(0x70, 0x76, 0x84)});

    const QImage normal = arrow.grab().toImage();
    QVERIFY(!normal.isNull());

    QEnterEvent enterEv(QPointF(10, 10), QPointF(10, 10), QPointF(10, 10));
    QCoreApplication::sendEvent(&arrow, &enterEv);
    const QImage hovered = arrow.grab().toImage();
    QVERIFY(hovered != normal);

    QEvent leaveEv(QEvent::Leave);
    QCoreApplication::sendEvent(&arrow, &leaveEv);
    const QImage left = arrow.grab().toImage();
    QCOMPARE(left, normal);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(NavEdgeArrow, NavEdgeArrowTest)
#include "NavEdgeArrowTest.moc"
