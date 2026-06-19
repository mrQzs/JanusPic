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
    void accentCyanLightMatchesAccentToken() {
        // AccentCyan is the light interactive accent (tokens.css --accent):
        // oklch(0.575 0.135 232). Guards the table's oklch triple for this slot;
        // oklchToSrgb is independently anchored in OklchColorTest.
        QCOMPARE(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light),
                 janus::core::oklchToSrgb(0.575, 0.135, 232.0));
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
        QCOMPARE(c.alpha(), 46);   // qRound(0.18 * 255) == 46
    }
    void lightSoftTokenCarriesAlpha() {
        // New tokens.css makes light --accent-soft alpha-based: oklch(... / 0.12).
        const QColor c = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Light);
        QCOMPARE(c.alpha(), 31);   // qRound(0.12 * 255) == 31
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
