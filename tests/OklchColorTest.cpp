#include "janus/core/OklchColor.h"

#include <QtTest/QtTest>

using janus::core::oklchToSrgb;

class OklchColorTest : public QObject {
    Q_OBJECT
private slots:
    void blackIsBlack() {
        const QColor c = oklchToSrgb(0.0, 0.0, 0.0);
        QCOMPARE(c.red(), 0);
        QCOMPARE(c.green(), 0);
        QCOMPARE(c.blue(), 0);
        QCOMPARE(c.alpha(), 255);
    }
    void whiteIsWhite() {
        const QColor c = oklchToSrgb(1.0, 0.0, 0.0);
        QCOMPARE(c.red(), 255);
        QCOMPARE(c.green(), 255);
        QCOMPARE(c.blue(), 255);
    }
    void achromaticIsNeutralGray() {
        const QColor c = oklchToSrgb(0.5, 0.0, 0.0);
        QCOMPARE(c.red(), c.green());
        QCOMPARE(c.green(), c.blue());
        QVERIFY(c.red() > 0 && c.red() < 255);
    }
    void alphaIsCarriedThrough() {
        const QColor c = oklchToSrgb(0.5, 0.0, 0.0, 0.5);
        QCOMPARE(c.alpha(), 128);
    }
    void janusCyanMatchesReference() {
        const QColor c = oklchToSrgb(0.66, 0.115, 220.0);
        QVERIFY2(qAbs(c.red()   - 27)  <= 2, qPrintable(QString::number(c.red())));
        QVERIFY2(qAbs(c.green() - 162) <= 2, qPrintable(QString::number(c.green())));
        QVERIFY2(qAbs(c.blue()  - 195) <= 2, qPrintable(QString::number(c.blue())));
    }
    void outOfGamutIsClamped() {
        const QColor c = oklchToSrgb(0.7, 0.4, 25.0);
        QVERIFY(c.red() >= 0 && c.red() <= 255);
        QVERIFY(c.green() >= 0 && c.green() <= 255);
        QVERIFY(c.blue() >= 0 && c.blue() <= 255);
    }
};

QTEST_APPLESS_MAIN(OklchColorTest)
#include "OklchColorTest.moc"
