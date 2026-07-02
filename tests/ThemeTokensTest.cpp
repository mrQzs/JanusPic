#include "janus/core/ThemeTokens.h"
#include "janus/core/OklchColor.h"

#include <QtTest/QtTest>

using janus::core::oklchToSrgb;
using janus::core::tokenColor;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

namespace {

struct Oklch { double l, c, h, a; };

constexpr int kCount = static_cast<int>(ThemeToken::Count);

// tokens.css 全表转录（单一事实源，README §6）。实现表若漂移，此处抓住。
// 浅色 :root / [data-theme="light"]。
constexpr Oklch kLightExpected[kCount] = {
    /* Stage            */ {0.925, 0.004, 240, 1.0},
    /* StageEdge        */ {0.90,  0.004, 240, 1.0},
    /* Surface          */ {0.992, 0.002, 240, 1.0},
    /* SurfaceRaised    */ {1.0,   0.0,   0,   1.0},
    /* SurfaceSunken    */ {0.965, 0.003, 240, 1.0},
    /* SurfaceHover     */ {0.955, 0.004, 240, 1.0},
    /* SurfaceActive    */ {0.93,  0.006, 240, 1.0},
    /* Hairline         */ {0.90,  0.004, 240, 1.0},
    /* HairlineStrong   */ {0.84,  0.005, 240, 1.0},
    /* Text             */ {0.28,  0.012, 250, 1.0},
    /* TextMuted        */ {0.50,  0.010, 250, 1.0},
    /* TextFaint        */ {0.64,  0.008, 250, 1.0},
    /* TextOnAccent     */ {0.99,  0.005, 220, 1.0},
    /* AccentCyan       */ {0.62,  0.115, 222, 1.0},
    /* AccentCyanHover  */ {0.56,  0.120, 222, 1.0},
    /* AccentCyanPress  */ {0.50,  0.120, 222, 1.0},
    /* AccentCyanSoft   */ {0.93,  0.035, 220, 1.0},
    /* AccentCyanLine   */ {0.78,  0.075, 220, 1.0},
    /* AccentMagenta    */ {0.56,  0.175, 352, 1.0},
    /* AccentMagentaHov */ {0.50,  0.180, 352, 1.0},
    /* AccentMagentaPrs */ {0.44,  0.175, 352, 1.0},
    /* AccentMagentaSft */ {0.94,  0.045, 350, 1.0},
    /* AccentMagentaLin */ {0.80,  0.090, 350, 1.0},
    /* Success          */ {0.60,  0.13,  155, 1.0},
    /* Warning          */ {0.70,  0.14,  75,  1.0},
    /* Danger           */ {0.58,  0.18,  25,  1.0},
};

// 深色 [data-theme="dark"]。注意 TextOnAccent 为深色字（亮 accent 压深字）。
constexpr Oklch kDarkExpected[kCount] = {
    /* Stage            */ {0.155, 0.006, 250, 1.0},
    /* StageEdge        */ {0.12,  0.006, 250, 1.0},
    /* Surface          */ {0.215, 0.007, 250, 1.0},
    /* SurfaceRaised    */ {0.255, 0.008, 250, 1.0},
    /* SurfaceSunken    */ {0.185, 0.006, 250, 1.0},
    /* SurfaceHover     */ {0.275, 0.009, 250, 1.0},
    /* SurfaceActive    */ {0.315, 0.010, 250, 1.0},
    /* Hairline         */ {0.30,  0.008, 250, 1.0},
    /* HairlineStrong   */ {0.38,  0.010, 250, 1.0},
    /* Text             */ {0.93,  0.004, 250, 1.0},
    /* TextMuted        */ {0.70,  0.008, 250, 1.0},
    /* TextFaint        */ {0.55,  0.008, 250, 1.0},
    /* TextOnAccent     */ {0.16,  0.01,  250, 1.0},
    /* AccentCyan       */ {0.74,  0.115, 220, 1.0},
    /* AccentCyanHover  */ {0.80,  0.110, 220, 1.0},
    /* AccentCyanPress  */ {0.68,  0.115, 220, 1.0},
    /* AccentCyanSoft   */ {0.74,  0.115, 220, 0.16},
    /* AccentCyanLine   */ {0.74,  0.115, 220, 0.40},
    /* AccentMagenta    */ {0.70,  0.165, 352, 1.0},
    /* AccentMagentaHov */ {0.76,  0.160, 352, 1.0},
    /* AccentMagentaPrs */ {0.64,  0.165, 352, 1.0},
    /* AccentMagentaSft */ {0.70,  0.165, 352, 0.16},
    /* AccentMagentaLin */ {0.70,  0.165, 352, 0.40},
    /* Success          */ {0.72,  0.13,  155, 1.0},
    /* Warning          */ {0.78,  0.13,  75,  1.0},
    /* Danger           */ {0.68,  0.17,  25,  1.0},
};

}  // namespace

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
        // AccentCyan 即浅色交互主色（tokens.css --accent）：oklch(0.62 0.115 222)。
        // oklchToSrgb 的正确性由 OklchColorTest 独立锚定。
        QCOMPARE(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light),
                 oklchToSrgb(0.62, 0.115, 222.0));
    }
    // tokens.css 全表逐项对照（浅 + 深），防实现表漂移。
    void fullTableMatchesTokensCss() {
        for (int i = 0; i < kCount; ++i) {
            const auto t = static_cast<ThemeToken>(i);
            const Oklch& le = kLightExpected[i];
            QVERIFY2(tokenColor(t, ThemeMode::Light)
                         == oklchToSrgb(le.l, le.c, le.h, le.a),
                     qPrintable(QString("light token %1 与 tokens.css 不符").arg(i)));
            const Oklch& de = kDarkExpected[i];
            QVERIFY2(tokenColor(t, ThemeMode::Dark)
                         == oklchToSrgb(de.l, de.c, de.h, de.a),
                     qPrintable(QString("dark token %1 与 tokens.css 不符").arg(i)));
        }
    }
    // 设计的按压反馈：press 必须比 hover 更深（曾被误写成 press==hover）。
    void pressStateDistinctFromHover() {
        const ThemeToken hovers[]  = {ThemeToken::AccentCyanHover,
                                      ThemeToken::AccentMagentaHover};
        const ThemeToken presses[] = {ThemeToken::AccentCyanPress,
                                      ThemeToken::AccentMagentaPress};
        for (int i = 0; i < 2; ++i) {
            for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
                const QColor hover = tokenColor(hovers[i], mode);
                const QColor press = tokenColor(presses[i], mode);
                QVERIFY2(press.lightnessF() < hover.lightnessF(),
                         "press 态应比 hover 更深（tokens.css press L 恒低于 hover）");
            }
        }
    }
    // 深色主题 accent 明度高（0.7+），设计要求压深色字而非白字。
    void darkTextOnAccentIsDark() {
        const QColor c = tokenColor(ThemeToken::TextOnAccent, ThemeMode::Dark);
        QVERIFY2(c.lightnessF() < 0.5,
                 "深色主题 TextOnAccent 应为深色字（tokens.css: oklch(0.16 …)）");
    }
    // 浅色 soft/line 为不透明浅调（非半透明 accent），压非白表面不偏色。
    void lightSoftAndLineAreOpaque() {
        QCOMPARE(tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Light).alpha(), 255);
        QCOMPARE(tokenColor(ThemeToken::AccentCyanLine, ThemeMode::Light).alpha(), 255);
        QCOMPARE(tokenColor(ThemeToken::AccentMagentaSoft, ThemeMode::Light).alpha(), 255);
        QCOMPARE(tokenColor(ThemeToken::AccentMagentaLine, ThemeMode::Light).alpha(), 255);
    }
    void darkSoftTokenCarriesAlpha() {
        const QColor c = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Dark);
        QCOMPARE(c.alpha(), 41);   // qRound(0.16 * 255) == 41
    }
    void lightAndDarkSurfacesDiffer() {
        QVERIFY(tokenColor(ThemeToken::Surface, ThemeMode::Light)
                != tokenColor(ThemeToken::Surface, ThemeMode::Dark));
    }
    void cyanAndMagentaDiffer() {
        QVERIFY(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light)
                != tokenColor(ThemeToken::AccentMagenta, ThemeMode::Light));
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
