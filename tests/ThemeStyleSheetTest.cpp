#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"

#include <QRegularExpression>
#include <QtTest/QtTest>

using janus::uikit::ChromeToken;
using janus::uikit::MetalBar;
using janus::uikit::buildPalette;
using janus::uikit::chromeColor;
using janus::uikit::generateStyleSheet;
using janus::uikit::metalBarPalette;
using janus::uikit::tokenColor;

namespace {
// css() 口径:不透明 #rrggbb,半透明 rgba(r, g, b, a.aaa)。
QString cssOf(const QColor& c) {
    if (c.alpha() == 255) return c.name(QColor::HexRgb);
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(c.red()).arg(c.green()).arg(c.blue())
        .arg(QString::number(c.alphaF(), 'f', 3));
}
}  // namespace
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

class ThemeStyleSheetTest : public QObject {
    Q_OBJECT
private slots:
    void styleSheetIsNonEmpty() {
        QVERIFY(!generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer).isEmpty());
    }
    void styleSheetCarriesSurfaceAndAccent() {
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(tokenColor(ThemeToken::Surface, ThemeMode::Light).name()));
        QVERIFY(qss.contains(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light).name()));
    }
    void editorAccentNoLongerSwitchesStyle() {
        // 简报 §2.8 C:每套主题只有一个强调族,打开编辑工具不换色——
        // Viewer / Editor 两个强调参数生成同一份样式表与调色板。
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            QCOMPARE(generateStyleSheet(m, ThemeAccent::Editor),
                     generateStyleSheet(m, ThemeAccent::Viewer));
            QCOMPARE(buildPalette(m, ThemeAccent::Editor).color(QPalette::Highlight),
                     buildPalette(m, ThemeAccent::Viewer).color(QPalette::Highlight));
        }
    }
    void lightAndDarkDiffer() {
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer)
                != generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer));
    }
    void paletteWindowMatchesSurface() {
        const QPalette p = buildPalette(ThemeMode::Light, ThemeAccent::Viewer);
        QCOMPARE(p.color(QPalette::Window), tokenColor(ThemeToken::Surface, ThemeMode::Light));
    }
    void paletteSplitsAccentFillInkAndRing() {
        // Highlight = 强调填充(选区/实底);Link = accent.ink(强调字/图标);
        // Accent = accent.ring(焦点环/选中描边)——青填充当字只有 1.5:1。
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            const QPalette p = buildPalette(m, ThemeAccent::Viewer);
            QCOMPARE(p.color(QPalette::Highlight), tokenColor(ThemeToken::AccentCyan, m));
            QCOMPARE(p.color(QPalette::HighlightedText), tokenColor(ThemeToken::TextOnAccent, m));
            QCOMPARE(p.color(QPalette::Link), chromeColor(ChromeToken::AccentInk, m));
            QCOMPARE(p.color(QPalette::Accent), chromeColor(ChromeToken::AccentRing, m));
        }
    }
    void styleSheetCarriesSemanticDanger() {
        // 语义危险色经动态属性选择器接入全局 QSS：选择器存在且色值为 Danger 令牌。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("janusRole=\"danger\"")));
        QVERIFY(qss.contains(tokenColor(ThemeToken::Danger, ThemeMode::Light).name()));
    }
    void dangerFollowsMode() {
        // 危险色随明暗模式切换（Danger 令牌明/暗两套取值不同）。
        const QString light = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        const QString dark  = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        QVERIFY(light.contains(tokenColor(ThemeToken::Danger, ThemeMode::Light).name()));
        QVERIFY(dark.contains(tokenColor(ThemeToken::Danger, ThemeMode::Dark).name()));
    }
    void styleSheetCarriesSegmentedRule() {
        // 分段控件选中段经 janusSegment 属性选择器取强调色。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("janusSegment=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("janusSegmentPos=\"first\"")));
    }
    void styleSheetCarriesQuickBarAndSeparator() {
        // qbar 按钮与细分隔线的主题 QSS 规则存在(视觉打磨)。
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("janusQuickBtn=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("QFrame#qbSep")));
        QVERIFY(qss.contains(QStringLiteral("QFrame#sbSep")));
        QVERIFY(qss.contains(QStringLiteral("janusWinBtn=\"true\"")));    // 窗口控制
    }
    void menuBarCarriesTitleBarPills() {
        // B2-12 标题栏 40 高:QMenuBar 无 padding,菜单项上下 6px 外边距 + 6 圆角
        // 胶囊(28 高),窗控占满栏高——栏高不被 40 高的窗控撑大。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("QMenuBar { padding: 0px;")));
        QVERIFY(qss.contains(QStringLiteral(
            "QMenuBar::item { background: transparent; margin: 6px 0px; padding: 5px 10px; border-radius: 6px;")));
    }
    void menuBarIsTransparentOverPaintedMetal() {
        // 金属底色由 MetalBar 自绘(三停渐变 + 高光 + 拉丝 QSS 叠不出):
        // QSS 只给前景;旧黑→白渐变字面量不得残留。
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            const QString qss = generateStyleSheet(m, ThemeAccent::Viewer);
            const auto bar = metalBarPalette(MetalBar::Title, m);
            QVERIFY(qss.contains(QStringLiteral(
                "QMenuBar { padding: 0px; background: transparent; border: none; color: %1; }")
                    .arg(bar.ink.name())));
            QVERIFY2(!qss.contains(QStringLiteral("#060709")), "旧黑→白渐变应移除");
            QVERIFY2(!qss.contains(QStringLiteral("#82868e")), "旧黑→白渐变应移除");
        }
    }
    void menuBarForegroundFollowsBarInk() {
        // 栏上悬停/按下洗色 bar.hover / bar.press;窗控是品牌圆钮,按钮底始终透明
        // (悬停只靠圆钮提亮),不再有关闭键红底。
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            const QString qss = generateStyleSheet(m, ThemeAccent::Viewer);
            const auto bar = metalBarPalette(MetalBar::Title, m);
            QVERIFY(qss.contains(QStringLiteral("QMenuBar::item:selected { background-color: %1;")
                                     .arg(cssOf(bar.hover))));
            QVERIFY(qss.contains(QStringLiteral("QMenuBar::item:pressed { background-color: %1;")
                                     .arg(cssOf(bar.press))));
            QVERIFY(qss.contains(QStringLiteral(
                "QToolButton[janusWinBtn=\"true\"]:hover, QToolButton[janusWinBtn=\"true\"]:pressed"
                " { background: transparent; }")));
            QVERIFY(!qss.contains(QStringLiteral("janusWinClose")));
        }
    }
    void menuBarCornerWidgetsTransparent() {
        // 金属栏上的角部件须透底,防止 QWidget 基底 surface 色刷出矩形色块。
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        for (const char* id : {"#brandBadge", "#menuRightCluster", "#windowControls"})
            QVERIFY2(qss.contains(QLatin1String(id)), id);
        // 主工具栏是白/黑区的独立一行:chrome 底。
        QVERIFY(qss.contains(QStringLiteral("QToolBar#quickBar { background: %1;")
                                 .arg(chromeColor(ChromeToken::Chrome, ThemeMode::Dark).name())));
    }
    void fontScaleScalesBaseFontSize() {
        // P25 字号缩放:应用级 QSS 的 QWidget{font-size} 会钉死全部部件字号
        // (样式表字体压过 QApplication::setFont),故缩放必须进 QSS——
        // generateStyleSheet 第三参按百分比等比缩放 13px 基准(qRound)。
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer)
                    .contains(QStringLiteral("font-size: 13px")));   // 双参重载 = 100%
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, 100)
                    .contains(QStringLiteral("font-size: 13px")));
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, 85)
                    .contains(QStringLiteral("font-size: 11px")));   // 11.05 → 11
        const QString qss130 =
            generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, 130);
        QVERIFY(qss130.contains(QStringLiteral("font-size: 17px"))); // 16.9 → 17
        // 基准声明(QWidget 块)必须被参数化:片2 起多档字号令牌并存
        // (2xs@130%=13px 合法),不再全局断言无 13px,改钉 QWidget 块本体。
        const int blockAt = qss130.indexOf(QStringLiteral("QWidget {"));
        QVERIFY(blockAt >= 0);
        const QString baseBlock =
            qss130.mid(blockAt, qss130.indexOf(QLatin1Char('}'), blockAt) - blockAt);
        QVERIFY(baseBlock.contains(QStringLiteral("font-size: 17px")));
        QVERIFY2(!baseBlock.contains(QStringLiteral("font-size: 13px")),
                 "基准字号声明必须被参数化,不得残留 13px");
    }
    void multiScaleFontTokensFollowScale() {
        // 片2 行式分组的多档字号令牌(2xs/sm/md)随缩放等比生成。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, 100);
        QVERIFY(qss.contains(QStringLiteral("font-size: 10px")));   // 2xs 组头
        QVERIFY(qss.contains(QStringLiteral("font-size: 12px")));   // sm 行描述
        QVERIFY(qss.contains(QStringLiteral("font-size: 14px")));   // md 行主文
        const QString qss130 = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, 130);
        QVERIFY(qss130.contains(QStringLiteral("font-size: 13px"))); // 2xs 13.0
        QVERIFY(qss130.contains(QStringLiteral("font-size: 16px"))); // sm 15.6→16
        QVERIFY(qss130.contains(QStringLiteral("font-size: 18px"))); // md 18.2→18
    }
    void styleSheetCarriesSettingsHeadRules() {
        // 片4 头部行:标题/副标角色、图标牌 accent-soft、搜索框 sunken+聚焦强调。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("#settingsHead")));
        QVERIFY(qss.contains(QStringLiteral("#settingsHeadIcon")));
        QVERIFY(qss.contains(QStringLiteral("janusRole=\"dialogTitle\"")));
        QVERIFY(qss.contains(QStringLiteral("janusRole=\"dialogTitleSub\"")));
        QVERIFY(qss.contains(QStringLiteral("QLineEdit#settingsSearch")));
        // lg 令牌随缩放(16px @100%,20.8→21 @130%)。
        QVERIFY(qss.contains(QStringLiteral("font-size: 16px")));
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, 130)
                    .contains(QStringLiteral("font-size: 21px")));
    }
    void styleSheetCarriesStepperAndMonoRules() {
        // 片6:步进器(.pstep)壳与等宽值字体规则。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("janusStepper=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("janusRole=\"monoValue\"")));
        QVERIFY(qss.contains(QStringLiteral("JetBrains Mono")));
    }
    void brandAnchorRulesRemoved() {
        // 「品牌强调色锚点」行随单一强调族删除:色块规则不再生成。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(!qss.contains(QStringLiteral("janusSwatch")));
        QVERIFY(qss.contains(QStringLiteral("janusChip=\"true\"")));   // 格式芯片仍在
    }
    void accentTextUsesInkNotFill() {
        // 强调字(组头、导航选中项)用 accent.ink;主按钮 = 竖向渐变填充 +
        // 1px accent.edge;勾选框的勾随主题换填充上的字色。
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            const QString qss = generateStyleSheet(m, ThemeAccent::Viewer);
            const QString ink = chromeColor(ChromeToken::AccentInk, m).name();
            QVERIFY(qss.contains(QStringLiteral("QLabel[janusRole=\"groupTitle\"] { color: %1;").arg(ink)));
            // B10:设置窗导航选中项 = 强调浅底 + 正文色(左缘强调条由委托画)。
            QVERIFY(qss.contains(QStringLiteral("::item:selected { background-color: %1; color: %2;")
                                     .arg(tokenColor(ThemeToken::AccentCyanSoft, m).name(),
                                          tokenColor(ThemeToken::Text, m).name())));
            QVERIFY(qss.contains(QStringLiteral("stop:0 %1, stop:0.55 %2, stop:1 %3")
                                     .arg(chromeColor(ChromeToken::AccentFillTop, m).name(),
                                          tokenColor(ThemeToken::AccentCyan, m).name(),
                                          chromeColor(ChromeToken::AccentFillBottom, m).name())));
            QVERIFY(qss.contains(QStringLiteral("border-color: %1; font-weight: 600;")
                                     .arg(tokenColor(ThemeToken::AccentCyanLine, m).name())));
        }
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer)
                    .contains(QStringLiteral("image: url(:/janus/dock-check-ink.svg)")));
        QVERIFY(generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer)
                    .contains(QStringLiteral("image: url(:/janus/dock-check.svg)")));
    }
    void quickBarMenuChevronsFollowMode() {
        // 下拉键 chevron:QSS image: 不能着色,按主题取预着色资源;悬停用半透明洗色
        // (chrome 底上 surface.hover 几乎看不出)。
        const QString light = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        const QString dark  = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        QVERIFY(light.contains(QStringLiteral("::menu-indicator { image: url(:/janus/chevron-faint.svg); }")));
        QVERIFY(light.contains(QStringLiteral("::menu-indicator { image: url(:/janus/chevron-ink.svg); }")));
        QVERIFY(dark.contains(QStringLiteral("::menu-indicator { image: url(:/janus/chevron-faint-dark.svg); }")));
        QVERIFY(dark.contains(QStringLiteral("::menu-indicator { image: url(:/janus/chevron-ink-dark.svg); }")));
        QVERIFY(light.contains(QStringLiteral("#quickBar QToolButton[janusQuickBtn=\"true\"]:hover   { background: %1; }")
                                   .arg(cssOf(chromeColor(ChromeToken::HoverWash, ThemeMode::Light)))));
    }
    void styleSheetCarriesMainChromeRules() {
        // B3-10 状态栏:底色由金属栏自绘(QSS 透明),前景取状态栏墨色,
        // 等宽 11px,读数段左缘 1px 分隔;坞控制条在 chrome 底。
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            const QString qss = generateStyleSheet(m, ThemeAccent::Viewer);
            const auto status = metalBarPalette(MetalBar::Status, m);
            QVERIFY(qss.contains(QStringLiteral(
                "QStatusBar { background: transparent; color: %1;").arg(status.ink.name())));
            QVERIFY(qss.contains(QStringLiteral("border-left: 1px solid %1;")
                                     .arg(cssOf(status.separator))));
            QVERIFY(qss.contains(QStringLiteral("QStatusBar QLabel#sbZoom { font-weight: 600; }")));
        }
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("janusDockControls=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("janusMiniSel=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("janusDockCheck=\"true\"")));
    }

    void styleSheetCarriesAssocAndLockRules() {
        // 片5:联动锁钮(janusLockBtn)、警示条(janusNoteWarn,Warning 弱化底
        // 保 alpha)。关联磁贴段随 S-SETTINGS 片1 富卡自绘化移除,不应残留。
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        QVERIFY(!qss.contains(QStringLiteral("janusAssocTile")));
        QVERIFY(qss.contains(QStringLiteral("janusLockBtn=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("janusNoteWarn=\"true\"")));
        // F34 片3:引导横幅(强调弱化底 accent-soft)。
        QVERIFY(qss.contains(QStringLiteral("janusNoteAccent=\"true\"")));
        QColor warnSoft = tokenColor(ThemeToken::Warning, ThemeMode::Dark);
        warnSoft.setAlphaF(0.10);
        const QString expected = QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(warnSoft.red()).arg(warnSoft.green()).arg(warnSoft.blue())
            .arg(QString::number(warnSoft.alphaF(), 'f', 3));
        QVERIFY2(qss.contains(expected), qPrintable(expected));
    }
    void styleSheetCarriesSettingsFormRules() {
        // 片2 行式分组:组头/行主文/行描述按 janusRole 取样式;hairline 分隔;
        // 设置页滚动区免边框透底。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("janusRole=\"groupTitle\"")));
        QVERIFY(qss.contains(QStringLiteral("janusRole=\"rowTitle\"")));
        QVERIFY(qss.contains(QStringLiteral("janusRole=\"rowDesc\"")));
        QVERIFY(qss.contains(QStringLiteral("janusRole=\"groupDesc\"")));
        QVERIFY(qss.contains(QStringLiteral("janusHairline=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("janusSettingsPage=\"true\"")));
    }
    void fontScaleGuardsInvalidInput() {
        // 非法/越界入参防呆:≤0 回落基准;远超策略域的值宽夹取(50–300),
        // 策略窄域(85–130)由设置层负责。
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, 0)
                    .contains(QStringLiteral("font-size: 13px")));
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, -7)
                    .contains(QStringLiteral("font-size: 13px")));
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer, 10000)
                    .contains(QStringLiteral("font-size: 39px")));   // 300% 上限
    }
    void styleSheetCarriesNavRailAndGhostRules() {
        // 设计对齐片1(设置窗):导航纵栏(janusNavRail)选中态 accent-soft
        // 底+强调色字;幽灵按钮(janusGhostBtn)透明底;底栏上缘 hairline。
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("janusNavRail=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("janusGhostBtn=\"true\"")));
        QVERIFY(qss.contains(QStringLiteral("#settingsFoot")));
        // accent-soft 令牌重新被消费且保 alpha(css() 的 rgba 分支)。
        const QColor soft = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Dark);
        if (soft.alpha() < 255) {
            const QString expected = QStringLiteral("rgba(%1, %2, %3, %4)")
                .arg(soft.red()).arg(soft.green()).arg(soft.blue())
                .arg(QString::number(soft.alphaF(), 'f', 3));
            QVERIFY2(qss.contains(expected), qPrintable(expected));
        } else {
            QVERIFY(qss.contains(soft.name()));
        }
    }
    void translucentTokensRenderAsRgba() {
        // 半透明令牌必须走 css() 的 rgba 分支(而非 #rrggbb 丢 alpha):
        // 幽灵按钮悬停洗色、金属栏悬停洗色。
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        const QColor wash = chromeColor(ChromeToken::HoverWash, ThemeMode::Dark);
        QVERIFY(wash.alpha() < 255);
        QVERIFY2(qss.contains(cssOf(wash)), qPrintable(cssOf(wash)));
        const QColor barHover = metalBarPalette(MetalBar::Title, ThemeMode::Dark).hover;
        QVERIFY(barHover.alpha() < 255);
        QVERIFY2(qss.contains(cssOf(barHover)), qPrintable(cssOf(barHover)));
    }

    void allTokensResolvedAcrossModesAndScales() {
        const QRegularExpression unresolved(QStringLiteral("%[a-z0-9-]+%"));
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            for (ThemeAccent a : {ThemeAccent::Viewer, ThemeAccent::Editor}) {
                for (int scale : {0, 50, 85, 100, 125, 130, 150, 300, 999}) {
                    const QString qss = generateStyleSheet(m, a, scale);
                    QVERIFY(!qss.isEmpty());
                    const QRegularExpressionMatch match = unresolved.match(qss);
                    QVERIFY2(!match.hasMatch(),
                             qPrintable(QStringLiteral("Unresolved token %1 at mode=%2 scale=%3")
                                            .arg(match.captured(), QString::number(int(m)),
                                                 QString::number(scale))));
                }
            }
        }
    }

    void allSubsystemSelectorsPresentAndBalanced() {
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer, 100);
        for (const char* selector : {
                 "QWidget {",
                 "QPushButton[janusSegment=\"true\"]",
                 "QFrame#findBar",
                 "QFrame#canvasToast",
                 "QToolBar#quickBar",
                 "QListWidget[janusNavRail=\"true\"]",
                 "QToolButton[janusLockBtn=\"true\"]",
                 "QFrame#editHistoryPanel",
                 "QPushButton[janusPrimary=\"true\"]",
                 "QFrame#taskCard",
                 "QFrame#editStage",
                 "QFrame[janusModelCard=\"true\"]",
                 "QFrame#bookInfoCard",
                 "QFrame[janusBatchCol=\"true\"]",
                 "QFrame[janusSettingsCard=\"true\"]",
                 "QFrame[janusHubBar=\"top\"]",
                 "#trayFlyoutPanel",
                 "QFrame#proFormatBar",
                 "QToolBar#viewerTabToolbar"}) {
            QVERIFY2(qss.contains(QLatin1String(selector)), selector);
        }
        const qsizetype opens = qss.count(QLatin1Char('{'));
        const qsizetype closes = qss.count(QLatin1Char('}'));
        QVERIFY(opens > 0);
        QCOMPARE(opens, closes);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ThemeStyleSheet, ThemeStyleSheetTest)
#include "ThemeStyleSheetTest.moc"
