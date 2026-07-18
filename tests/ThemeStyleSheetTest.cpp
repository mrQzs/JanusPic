#include "janus/core/ThemeStyleSheet.h"
#include "janus/core/ThemeTokens.h"

#include <QtTest/QtTest>

using janus::core::buildPalette;
using janus::core::generateStyleSheet;
using janus::core::tokenColor;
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
    void viewerUsesCyanEditorUsesMagenta() {
        const QString viewer = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        const QString editor = generateStyleSheet(ThemeMode::Light, ThemeAccent::Editor);
        QVERIFY(viewer.contains(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light).name()));
        QVERIFY(editor.contains(tokenColor(ThemeToken::AccentMagenta, ThemeMode::Light).name()));
        QVERIFY(viewer != editor);
    }
    void lightAndDarkDiffer() {
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer)
                != generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer));
    }
    void paletteWindowMatchesSurface() {
        const QPalette p = buildPalette(ThemeMode::Light, ThemeAccent::Viewer);
        QCOMPARE(p.color(QPalette::Window), tokenColor(ThemeToken::Surface, ThemeMode::Light));
    }
    void paletteHighlightFollowsAccent() {
        const QPalette viewer = buildPalette(ThemeMode::Light, ThemeAccent::Viewer);
        const QPalette editor = buildPalette(ThemeMode::Light, ThemeAccent::Editor);
        QCOMPARE(viewer.color(QPalette::Highlight),
                 tokenColor(ThemeToken::AccentCyan, ThemeMode::Light));
        QCOMPARE(editor.color(QPalette::Highlight),
                 tokenColor(ThemeToken::AccentMagenta, ThemeMode::Light));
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
        QVERIFY(qss.contains(QStringLiteral("janusWinClose=\"true\"")));  // 关闭键悬停红
    }
    void menuBarCarriesTitleBarPadding() {
        // 无边框自定义标题栏带 = QMenuBar:上下 padding 各 5px(整条加高 10px,
        // 菜单项/两角控件垂直居中,拖拽热区随 geometry 自适应)。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral("QMenuBar { padding: 5px 0px;")));
    }
    void menuBarUsesMetalGradientBothModes() {
        // app.html 改版:菜单栏底色为 105° 黑→白金属渐变(左深右浅,
        // #060709→#1b1d22→#82868e→#c6c9ce→#ffffff),定义在主题块之外
        // → 跨明暗主题恒定(设计稿即字面量,非令牌)。
        for (ThemeMode m : {ThemeMode::Light, ThemeMode::Dark}) {
            const QString qss = generateStyleSheet(m, ThemeAccent::Viewer);
            QVERIFY(qss.contains(QStringLiteral("QMenuBar { padding: 5px 0px; "
                "background-color: qlineargradient(")));
            QVERIFY(qss.contains(QStringLiteral("#060709")));
            QVERIFY(qss.contains(QStringLiteral("#82868e")));
            QVERIFY(qss.contains(QStringLiteral("stop:1 #ffffff")));
            QVERIFY2(!qss.contains(QStringLiteral("#00b1d0")),
                     "旧版青品红渐变应移除");
        }
    }
    void menuBarSplitZoneForeground() {
        // 金属渐变前景分区:左深区菜单项白字、悬停半透明白(不变);
        // 右浅区 qbar 悬停/按压半透明黑(限定 #quickBar 作用域,坞里步进器
        // 同属性仍走 surface 悬停);qsep 黑 25%;窗控悬停半透明黑
        // (关闭键仍 Danger 红,另有专属规则)。
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(QStringLiteral(
            "QMenuBar::item:selected { background-color: rgba(255, 255, 255, 0.20)")));
        QVERIFY(qss.contains(QStringLiteral(
            "#quickBar QToolButton[janusQuickBtn=\"true\"]:hover { "
            "background: rgba(0, 0, 0, 0.10)")));
        QVERIFY(qss.contains(QStringLiteral(
            "#quickBar QToolButton[janusQuickBtn=\"true\"]:pressed { "
            "background: rgba(0, 0, 0, 0.16)")));
        QVERIFY(qss.contains(QStringLiteral(
            "QFrame#qbSep { background-color: rgba(0, 0, 0, 0.25)")));
        QVERIFY(qss.contains(QStringLiteral(
            "QToolButton[janusWinBtn=\"true\"]:hover { background: rgba(0, 0, 0, 0.10)")));
    }
    void menuBarCornerWidgetsTransparent() {
        // 渐变底下角部件(品牌标/右簇/qbar/窗控)须透底,防止 QWidget 基底
        // surface 色刷出矩形色块盖住渐变。
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        for (const char* id : {"#brandBadge", "#menuRightCluster",
                               "#quickBar", "#windowControls"})
            QVERIFY2(qss.contains(QLatin1String(id)), id);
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
    void styleSheetCarriesBrandAnchorRules() {
        // 片3c 品牌锚点:芯片与双色块规则;品红编辑态下 brand-cyan 仍是青
        // (锚点恒定语义,不随强调族)。
        const QString viewer = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(viewer.contains(QStringLiteral("janusChip=\"true\"")));
        QVERIFY(viewer.contains(QStringLiteral("janusSwatch=\"cyan\"")));
        QVERIFY(viewer.contains(QStringLiteral("janusSwatch=\"magenta\"")));
        const QString editor = generateStyleSheet(ThemeMode::Light, ThemeAccent::Editor);
        const QString cyan =
            tokenColor(ThemeToken::AccentCyan, ThemeMode::Light).name();
        QVERIFY(editor.contains(cyan));   // 编辑态样式表仍带青锚点
    }
    void styleSheetCarriesMainChromeRules() {
        // S-MAIN(新稿 uploads/app.css 定基准):状态栏 surface 底(曾误用
        // sunken)+ 坞控制条造型段(行分线/领字/minisel/降序勾选)。
        const QString qss =
            generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        const QString surf =
            tokenColor(ThemeToken::Surface, ThemeMode::Light).name();
        QVERIFY(qss.contains(
            QStringLiteral("QStatusBar { background-color: %1;").arg(surf)));
        QVERIFY(!qss.contains(QStringLiteral(
            "QStatusBar { background-color: %1;")
                .arg(tokenColor(ThemeToken::SurfaceSunken, ThemeMode::Light)
                         .name())));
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
    void darkSoftAccentRendersAsRgba() {
        // 半透明令牌必须走 css() 的 rgba 分支(而非 #rrggbb 丢 alpha)。
        // 原以 %accent-soft% 覆盖;渐变顶栏后 QSS 不再消费该令牌,改用同样
        // 带 alpha 且仍在消费的 %accent-line%(QPushButton 悬停边框等)。
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        const QColor line = tokenColor(ThemeToken::AccentCyanLine, ThemeMode::Dark);
        QVERIFY(line.alpha() < 255);
        const QString expected = QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(line.red()).arg(line.green()).arg(line.blue())
            .arg(QString::number(line.alphaF(), 'f', 3));
        QVERIFY2(qss.contains(expected), qPrintable(expected));
    }
};

QTEST_MAIN(ThemeStyleSheetTest)
#include "ThemeStyleSheetTest.moc"
