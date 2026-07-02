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
    void darkSoftAccentRendersAsRgba() {
        // Dark AccentCyanSoft has alpha 0.16 -> %accent-soft% must render via the
        // css() semi-transparent branch as rgba(...), not #rrggbb.
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        const QColor soft = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Dark);
        QVERIFY(soft.alpha() < 255);
        const QString expected = QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(soft.red()).arg(soft.green()).arg(soft.blue())
            .arg(QString::number(soft.alphaF(), 'f', 3));
        QVERIFY2(qss.contains(expected), qPrintable(expected));
    }
};

QTEST_MAIN(ThemeStyleSheetTest)
#include "ThemeStyleSheetTest.moc"
