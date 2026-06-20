#include "PrintLayout.h"

#include <QtTest/QtTest>

using janus::ui::computePrintTarget;

namespace {
// 整数化比较，容许浮点末位误差。
void cmpRect(const QRectF& got, const QRectF& want) {
    QCOMPARE(qRound(got.x()),      qRound(want.x()));
    QCOMPARE(qRound(got.y()),      qRound(want.y()));
    QCOMPARE(qRound(got.width()),  qRound(want.width()));
    QCOMPARE(qRound(got.height()), qRound(want.height()));
}
}

class PrintLayoutTest : public QObject {
    Q_OBJECT
private slots:
    void landscapeFitsWidthCentered() {
        const QRectF t = computePrintTarget(QSizeF(4000, 2000), QRectF(0, 0, 800, 1000));
        cmpRect(t, QRectF(0, 300, 800, 400));   // 宽受限，竖向居中
    }
    void portraitFitsHeightCentered() {
        const QRectF t = computePrintTarget(QSizeF(2000, 4000), QRectF(0, 0, 800, 1000));
        cmpRect(t, QRectF(150, 0, 500, 1000));  // 高受限，横向居中
    }
    void squareCentered() {
        const QRectF t = computePrintTarget(QSizeF(1000, 1000), QRectF(0, 0, 800, 1000));
        cmpRect(t, QRectF(0, 100, 800, 800));
    }
    void offsetPageContainsAndCenters() {
        const QRectF page(40, 40, 720, 920);
        const QRectF t = computePrintTarget(QSizeF(1000, 1000), page);
        QVERIFY(page.contains(t));                                   // 完全落在可打印区内
        QCOMPARE(qRound(t.center().x()), qRound(page.center().x())); // 居中
        QCOMPARE(qRound(t.center().y()), qRound(page.center().y()));
    }
    void emptyInputsReturnEmpty() {
        QVERIFY(computePrintTarget(QSizeF(), QRectF(0, 0, 800, 1000)).isEmpty());
        QVERIFY(computePrintTarget(QSizeF(100, 100), QRectF()).isEmpty());
    }
};

QTEST_MAIN(PrintLayoutTest)
#include "PrintLayoutTest.moc"
