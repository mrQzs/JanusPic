#include "janus/uikit/ThemeTokens.h"

#include <QtTest/QtTest>

using janus::uikit::ChromeToken;
using janus::uikit::MetalBar;
using janus::uikit::chromeColor;
using janus::uikit::contrastRatio;
using janus::uikit::metalBarPalette;
using janus::uikit::tokenColor;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

namespace {

constexpr int kCount = static_cast<int>(ThemeToken::Count);

// UI 设计简报 §2.7 + B1-01 设计系统板全表转录(sRGB 十六进制,单一事实源)。
// 实现表若漂移,此处抓住。「绿白」(浅色)。
constexpr unsigned kLightExpected[kCount] = {
    /* Stage            */ 0xE6E6E6,
    /* StageEdge        */ 0xDADADC,
    /* Surface          */ 0xFFFFFF,
    /* SurfaceRaised    */ 0xFFFFFF,
    /* SurfaceSunken    */ 0xF5F5F6,
    /* SurfaceHover     */ 0xF0F0F2,
    /* SurfaceActive    */ 0xE4E4E8,
    /* Hairline         */ 0xE2E2E6,
    /* HairlineStrong   */ 0xC9CAD0,
    /* Text             */ 0x121722,
    /* TextMuted        */ 0x4B5161,
    /* TextFaint        */ 0x626876,
    /* TextOnAccent     */ 0x06222B,
    /* AccentCyan       */ 0x52E4FC,
    /* AccentCyanHover  */ 0x3CD9F5,
    /* AccentCyanPress  */ 0x1FC6E9,
    /* AccentCyanSoft   */ 0xDDF7FC,
    /* AccentCyanLine   */ 0x0089C7,
    /* AccentMagenta    */ 0x52E4FC,
    /* AccentMagentaHov */ 0x3CD9F5,
    /* AccentMagentaPrs */ 0x1FC6E9,
    /* AccentMagentaSft */ 0xDDF7FC,
    /* AccentMagentaLin */ 0x0089C7,
    /* Success          */ 0x1F7A47,
    /* Warning          */ 0x9A5800,
    /* Danger           */ 0xC0391B,
};

// 「红黑」(深色)。
constexpr unsigned kDarkExpected[kCount] = {
    /* Stage            */ 0x161616,
    /* StageEdge        */ 0x101011,
    /* Surface          */ 0x111113,
    /* SurfaceRaised    */ 0x1A1A1E,
    /* SurfaceSunken    */ 0x0D0D0F,
    /* SurfaceHover     */ 0x1F1F24,
    /* SurfaceActive    */ 0x26262B,
    /* Hairline         */ 0x26262B,
    /* HairlineStrong   */ 0x393A41,
    /* Text             */ 0xF2F2F4,
    /* TextMuted        */ 0xA9ACB5,
    /* TextFaint        */ 0x8B8E98,
    /* TextOnAccent     */ 0xFFFFFF,
    /* AccentCyan       */ 0xB60651,
    /* AccentCyanHover  */ 0xCC0A5D,
    /* AccentCyanPress  */ 0x9E0547,
    /* AccentCyanSoft   */ 0x3C0E23,
    /* AccentCyanLine   */ 0xFF4F9D,
    /* AccentMagenta    */ 0xB60651,
    /* AccentMagentaHov */ 0xCC0A5D,
    /* AccentMagentaPrs */ 0x9E0547,
    /* AccentMagentaSft */ 0x3C0E23,
    /* AccentMagentaLin */ 0xFF4F9D,
    /* Success          */ 0x4CC38A,
    /* Warning          */ 0xF0A43A,
    /* Danger           */ 0xFF7A5C,
};

QColor hex(unsigned rgb) { return QColor(QRgb(0xFF000000u | rgb)); }

}  // namespace

class ThemeTokensTest : public QObject {
    Q_OBJECT
private slots:
    // 简报 §2.7 全表逐项对照(浅 + 深),防实现表漂移;全部不透明。
    void fullTableMatchesDesignBrief() {
        for (int i = 0; i < kCount; ++i) {
            const auto t = static_cast<ThemeToken>(i);
            QVERIFY2(tokenColor(t, ThemeMode::Light) == hex(kLightExpected[i]),
                     qPrintable(QString("绿白 token %1 与简报不符:%2")
                                    .arg(i).arg(tokenColor(t, ThemeMode::Light).name())));
            QVERIFY2(tokenColor(t, ThemeMode::Dark) == hex(kDarkExpected[i]),
                     qPrintable(QString("红黑 token %1 与简报不符:%2")
                                    .arg(i).arg(tokenColor(t, ThemeMode::Dark).name())));
        }
    }
    // 每套主题只有一个强调族:旧「看图青 / 编辑品红」两组槽同值(简报 §2.8 C)。
    void singleAccentFamilyPerTheme() {
        const ThemeToken cyan[] = {ThemeToken::AccentCyan, ThemeToken::AccentCyanHover,
                                   ThemeToken::AccentCyanPress, ThemeToken::AccentCyanSoft,
                                   ThemeToken::AccentCyanLine};
        const ThemeToken magenta[] = {ThemeToken::AccentMagenta, ThemeToken::AccentMagentaHover,
                                      ThemeToken::AccentMagentaPress, ThemeToken::AccentMagentaSoft,
                                      ThemeToken::AccentMagentaLine};
        for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark})
            for (int i = 0; i < 5; ++i)
                QCOMPARE(tokenColor(magenta[i], mode), tokenColor(cyan[i], mode));
    }
    // 按压反馈:press 必须比 hover 更深。
    void pressStateDistinctFromHover() {
        for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
            const QColor hover = tokenColor(ThemeToken::AccentCyanHover, mode);
            const QColor press = tokenColor(ThemeToken::AccentCyanPress, mode);
            QVERIFY2(press.lightnessF() < hover.lightnessF(), "press 态应比 hover 更深");
        }
    }
    // 填充上的字:绿白青底深青字、红黑绯底白字。
    void onFillTextFollowsFillLightness() {
        QVERIFY(tokenColor(ThemeToken::TextOnAccent, ThemeMode::Light).lightnessF() < 0.5);
        QVERIFY(tokenColor(ThemeToken::TextOnAccent, ThemeMode::Dark).lightnessF() > 0.5);
    }
    void lightAndDarkSurfacesDiffer() {
        QVERIFY(tokenColor(ThemeToken::Surface, ThemeMode::Light)
                != tokenColor(ThemeToken::Surface, ThemeMode::Dark));
    }
    void everyTokenResolvesValid() {
        for (int i = 0; i < kCount; ++i) {
            const auto t = static_cast<ThemeToken>(i);
            QVERIFY(tokenColor(t, ThemeMode::Light).isValid());
            QVERIFY(tokenColor(t, ThemeMode::Dark).isValid());
        }
        for (int i = 0; i < static_cast<int>(ChromeToken::Count); ++i) {
            const auto t = static_cast<ChromeToken>(i);
            QVERIFY(chromeColor(t, ThemeMode::Light).isValid());
            QVERIFY(chromeColor(t, ThemeMode::Dark).isValid());
        }
    }

    // ---- 对比度规则(简报 §2.7「对比度实测」;调整色值时须仍满足) ----
    void contrastRatioMatchesWcagAnchors() {
        QCOMPARE(qRound(contrastRatio(Qt::black, Qt::white) * 10), 210);
        QCOMPARE(contrastRatio(hex(0x777777), hex(0x777777)), 1.0);
    }
    void textContrastOnSurfaces() {
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            const QColor surfaces[] = {tokenColor(ThemeToken::Surface, m),
                                       chromeColor(ChromeToken::Chrome, m),
                                       tokenColor(ThemeToken::SurfaceSunken, m)};
            for (const QColor& bg : surfaces) {
                QVERIFY(contrastRatio(tokenColor(ThemeToken::Text, m), bg) >= 7.0);
                QVERIFY(contrastRatio(tokenColor(ThemeToken::TextMuted, m), bg) >= 4.5);
                QVERIFY(contrastRatio(tokenColor(ThemeToken::TextFaint, m), bg) >= 4.5);
                QVERIFY2(contrastRatio(chromeColor(ChromeToken::AccentInk, m), bg) >= 4.5,
                         "强调字 accent.ink 在白/黑区须 ≥ 4.5:1");
            }
            const QColor soft = tokenColor(ThemeToken::AccentCyanSoft, m);
            QVERIFY(contrastRatio(tokenColor(ThemeToken::Text, m), soft) >= 7.0);
            QVERIFY(contrastRatio(chromeColor(ChromeToken::AccentInk, m), soft) >= 4.5);
            // 填充上的字 ≥ 4.5(悬停、按下同样)。
            for (ThemeToken fill : {ThemeToken::AccentCyan, ThemeToken::AccentCyanHover,
                                    ThemeToken::AccentCyanPress})
                QVERIFY(contrastRatio(tokenColor(ThemeToken::TextOnAccent, m),
                                      tokenColor(fill, m)) >= 4.5);
            QVERIFY(contrastRatio(tokenColor(ThemeToken::Danger, m),
                                  tokenColor(ThemeToken::Surface, m)) >= 4.5);
        }
    }
    // 「禁用」规则:绿白的青填充、红黑的绯填充都不能当字——所以才有 accent.ink。
    void accentFillIsNotLegibleAsText() {
        QVERIFY(contrastRatio(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light),
                              tokenColor(ThemeToken::Surface, ThemeMode::Light)) < 3.0);
        QVERIFY(contrastRatio(tokenColor(ThemeToken::AccentCyan, ThemeMode::Dark),
                              tokenColor(ThemeToken::Surface, ThemeMode::Dark)) < 3.0);
    }

    // ---- 金属栏(B1-01 规则 1、B2-12、B3-10) ----
    void titleAndStatusUseOppositeMetals() {
        const auto lt = metalBarPalette(MetalBar::Title, ThemeMode::Light);
        const auto ls = metalBarPalette(MetalBar::Status, ThemeMode::Light);
        const auto dt = metalBarPalette(MetalBar::Title, ThemeMode::Dark);
        const auto ds = metalBarPalette(MetalBar::Status, ThemeMode::Dark);
        // 材质取自拉丝金属 Logo:青栏 = Logo 青瓣上半段,绯栏 = 绯瓣中下段。
        const auto isCyan = [](const QColor& c) { return c.blue() > 200 && c.red() < 80; };
        const auto isCrimson = [](const QColor& c) { return c.red() > 150 && c.green() < 30; };
        QVERIFY(lt.bands.size() >= 3 && ls.bands.size() >= 3);
        for (const auto& stop : lt.bands) QVERIFY(isCyan(stop.second));      // 绿白标题栏:金属青
        for (const auto& stop : ls.bands) QVERIFY(isCrimson(stop.second));   // 绿白状态栏:金属绯
        for (const auto& stop : dt.bands) QVERIFY(isCrimson(stop.second));   // 红黑标题栏:金属绯
        for (const auto& stop : ds.bands) QVERIFY(isCyan(stop.second));      // 红黑状态栏:金属青
        QVERIFY(lt.bands == ds.bands);   // 同一种金属,两处复用
        QCOMPARE(lt.bands.first().first, 0.0);
        QCOMPARE(lt.bands.last().first, 1.0);
        QCOMPARE(lt.ink, hex(0x06222B));
        QCOMPARE(dt.ink, hex(0xFFFFFF));
        // 交界发丝线:标题栏底边本主题强调边,状态栏顶边设计专值。
        QCOMPARE(lt.edge, hex(0x0089C7));
        QCOMPARE(dt.edge, hex(0xFF4F9D));
        QCOMPARE(ls.edge, hex(0x86043C));
        QCOMPARE(ds.edge, hex(0x52E4FC));
    }
    void barInkReadableAcrossGradient() {
        for (MetalBar bar : {MetalBar::Title, MetalBar::Status})
            for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
                const auto p = metalBarPalette(bar, m);
                for (const auto& stop : p.bands) {
                    QVERIFY2(contrastRatio(p.ink, stop.second) >= 5.0, "栏上文字 ≥ 5:1");
                    QVERIFY2(contrastRatio(p.ink2, stop.second) >= 4.5, "栏上次要文字 ≥ 4.5:1");
                }
            }
    }
    void closeHoverReadable() {
        // 绿白系统红底白叉;红黑白底绯叉(系统红与绯栏只有 1.2:1)。
        const auto lt = metalBarPalette(MetalBar::Title, ThemeMode::Light);
        const auto dt = metalBarPalette(MetalBar::Title, ThemeMode::Dark);
        QCOMPARE(lt.closeHover, hex(0xC42B1C));
        QCOMPARE(lt.closeInk, hex(0xFFFFFF));
        QCOMPARE(dt.closeHover, hex(0xFFFFFF));
        QCOMPARE(dt.closeInk, hex(0xB60651));
        QVERIFY(contrastRatio(lt.closeInk, lt.closeHover) >= 4.5);
        QVERIFY(contrastRatio(dt.closeInk, dt.closeHover) >= 4.5);
    }
    void castIsShadowOnWhiteAndGlowOnBlack() {
        // 绿白:品牌深色调柔和阴影;红黑:黑区里阴影看不见,改品牌色微光。
        const auto lt = metalBarPalette(MetalBar::Title, ThemeMode::Light);
        const auto dt = metalBarPalette(MetalBar::Title, ThemeMode::Dark);
        QVERIFY(lt.cast.alpha() > 0 && lt.cast.alpha() < 128);
        QVERIFY(dt.cast.alpha() > 0 && dt.cast.alpha() < 128);
        QVERIFY(lt.cast.lightness() < 100);   // 深色阴影
        QVERIFY(dt.cast.red() > 150);         // 绯色光晕
    }
    void badgeDiscIsNeutral() {
        QCOMPARE(metalBarPalette(MetalBar::Title, ThemeMode::Light).badge, hex(0xFFFFFF));
        QCOMPARE(metalBarPalette(MetalBar::Title, ThemeMode::Dark).badge, hex(0x0A0A0B));
    }
    void overlayAccentFollowsTheme() {
        QCOMPARE(chromeColor(ChromeToken::OverlayAccent, ThemeMode::Light), hex(0x52E4FC));
        QCOMPARE(chromeColor(ChromeToken::OverlayAccent, ThemeMode::Dark), hex(0xFF4F9D));
        // 画布浮层底不随主题。
        QCOMPARE(chromeColor(ChromeToken::OverlayCanvas, ThemeMode::Light),
                 chromeColor(ChromeToken::OverlayCanvas, ThemeMode::Dark));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(ThemeTokens, ThemeTokensTest)
#include "ThemeTokensTest.moc"
