#include "janus/core/ThemeTokens.h"
#include "janus/core/OklchColor.h"

#include <QtTest/QtTest>

using janus::core::tokenColor;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

class ThemeTokensTest : public QObject {
    Q_OBJECT
private slots:
    void surfaceRaisedLightIsWhite() {
        const QColor c = tokenColor(ThemeToken::SurfaceRaised, ThemeMode::Light);
        QCOMPARE(c.red(), 255);
        QCOMPARE(c.green(), 255);
        QCOMPARE(c.blue(), 255);
        QCOMPARE(c.alpha(), 255);
    }
    void accentCyanLightMatchesReference() {
        const QColor c = tokenColor(ThemeToken::AccentCyan, ThemeMode::Light);
        QVERIFY(qAbs(c.red() - 27) <= 2);
        QVERIFY(qAbs(c.green() - 162) <= 2);
        QVERIFY(qAbs(c.blue() - 195) <= 2);
    }
    void lightAndDarkSurfacesDiffer() {
        QVERIFY(tokenColor(ThemeToken::Surface, ThemeMode::Light)
                != tokenColor(ThemeToken::Surface, ThemeMode::Dark));
    }
    void cyanAndMagentaDiffer() {
        QVERIFY(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light)
                != tokenColor(ThemeToken::AccentMagenta, ThemeMode::Light));
    }
    void darkSoftTokenCarriesAlpha() {
        const QColor c = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Dark);
        QCOMPARE(c.alpha(), 41);   // qRound(0.16 * 255) == 41
    }
    void lightSoftTokenIsOpaque() {
        const QColor c = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Light);
        QCOMPARE(c.alpha(), 255);
    }
    void everyTokenResolvesValid() {
        for (int i = 0; i < static_cast<int>(ThemeToken::Count); ++i) {
            const auto t = static_cast<ThemeToken>(i);
            QVERIFY2(tokenColor(t, ThemeMode::Light).isValid(),
                     qPrintable(QString("light token %1 invalid").arg(i)));
            QVERIFY2(tokenColor(t, ThemeMode::Dark).isValid(),
                     qPrintable(QString("dark token %1 invalid").arg(i)));
        }
    }
};

QTEST_APPLESS_MAIN(ThemeTokensTest)
#include "ThemeTokensTest.moc"
