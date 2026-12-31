#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"

#include <QHash>

namespace janus::uikit {

namespace {
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

QString css(const QColor& c) {
    if (c.alpha() == 255)
        return c.name(QColor::HexRgb);   // "#rrggbb"
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(c.red()).arg(c.green()).arg(c.blue())
        .arg(QString::number(c.alphaF(), 'f', 3));
}

// Active-accent token families: Viewer -> cyan, Editor -> magenta.
struct AccentSet {
    ThemeToken base, hover, press, soft, line;
};
AccentSet accentTokens(ThemeAccent a) {
    if (a == ThemeAccent::Editor)
        return {ThemeToken::AccentMagenta, ThemeToken::AccentMagentaHover,
                ThemeToken::AccentMagentaPress, ThemeToken::AccentMagentaSoft,
                ThemeToken::AccentMagentaLine};
    return {ThemeToken::AccentCyan, ThemeToken::AccentCyanHover,
            ThemeToken::AccentCyanPress, ThemeToken::AccentCyanSoft,
            ThemeToken::AccentCyanLine};
}


QHash<QString, QString> buildStyleTokens(ThemeMode mode, ThemeAccent accent,
                                         int fontScalePercent) {
    const AccentSet acc = accentTokens(accent);
    const QColor accentBase = tokenColor(acc.base, mode);
    const auto chrome = [mode](ChromeToken t) { return css(chromeColor(t, mode)); };
    const MetalBarPalette title  = metalBarPalette(MetalBar::Title, mode);
    const MetalBarPalette status = metalBarPalette(MetalBar::Status, mode);

    QHash<QString, QString> v;
    v["surface"]        = css(tokenColor(ThemeToken::Surface, mode));
    v["surface-raised"] = css(tokenColor(ThemeToken::SurfaceRaised, mode));
    v["surface-sunken"] = css(tokenColor(ThemeToken::SurfaceSunken, mode));
    v["surface-hover"]  = css(tokenColor(ThemeToken::SurfaceHover, mode));
    v["surface-active"] = css(tokenColor(ThemeToken::SurfaceActive, mode));
    v["hairline"]       = css(tokenColor(ThemeToken::Hairline, mode));
    v["hairline-strong"]= css(tokenColor(ThemeToken::HairlineStrong, mode));
    v["text"]           = css(tokenColor(ThemeToken::Text, mode));
    v["text-muted"]     = css(tokenColor(ThemeToken::TextMuted, mode));
    v["text-faint"]     = css(tokenColor(ThemeToken::TextFaint, mode));
    v["text-on-accent"] = css(tokenColor(ThemeToken::TextOnAccent, mode));
    v["accent"]         = css(accentBase);
    v["accent-hover"]   = css(tokenColor(acc.hover, mode));
    v["accent-press"]   = css(tokenColor(acc.press, mode));
    v["accent-soft"]    = css(tokenColor(acc.soft, mode));
    v["accent-line"]    = css(tokenColor(acc.line, mode));   // = accent.edge
    // 新品牌令牌(简报 §2.7):强调填充不能当字——字/图标走 accent-ink,
    // 焦点与选中描边走 accent-ring;主按钮填充为三停竖向渐变。
    v["accent-ink"]          = chrome(ChromeToken::AccentInk);
    v["accent-ring"]         = chrome(ChromeToken::AccentRing);
    v["accent-fill-top"]     = chrome(ChromeToken::AccentFillTop);
    v["accent-fill-bottom"]  = chrome(ChromeToken::AccentFillBottom);
    v["accent-hover-top"]    = chrome(ChromeToken::AccentHoverTop);
    v["accent-hover-bottom"] = chrome(ChromeToken::AccentHoverBottom);
    v["hover-wash"]          = chrome(ChromeToken::HoverWash);
    v["press-wash"]          = chrome(ChromeToken::PressWash);
    v["danger-hover"]        = chrome(ChromeToken::DangerHover);
    v["danger-press"]        = chrome(ChromeToken::DangerPress);
    v["chrome"]              = chrome(ChromeToken::Chrome);
    v["stage"]               = css(tokenColor(ThemeToken::Stage, mode));
    v["overlay-canvas"]      = chrome(ChromeToken::OverlayCanvas);
    v["overlay-text"]        = chrome(ChromeToken::OverlayText);
    v["overlay-accent"]      = chrome(ChromeToken::OverlayAccent);
    v["overlay-accent-ink"]  = chrome(ChromeToken::OverlayAccentInk);
    // 金属栏上的前景(底色由 MetalBar 自绘,QSS 无法叠拉丝与高光)。
    v["bar-ink"]         = css(title.ink);
    v["bar-ink2"]        = css(title.ink2);
    v["bar-hover"]       = css(title.hover);
    v["bar-press"]       = css(title.press);
    v["status-ink"]      = css(status.ink);
    v["status-ink2"]     = css(status.ink2);
    v["status-sep"]      = css(status.separator);
    // 勾选框的 ✓ 必须用填充上的字色:绿白青底白勾只有 1.5:1。
    v["check-glyph"]     = mode == ThemeMode::Dark
        ? QStringLiteral(":/janus/dock-check.svg")
        : QStringLiteral(":/janus/dock-check-ink.svg");
    // QSS image: 不能着色,下拉 chevron 按主题取预着色资源。
    v["chevron-faint"]   = mode == ThemeMode::Dark
        ? QStringLiteral(":/janus/chevron-faint-dark.svg")
        : QStringLiteral(":/janus/chevron-faint.svg");
    v["chevron-ink"]     = mode == ThemeMode::Dark
        ? QStringLiteral(":/janus/chevron-ink-dark.svg")
        : QStringLiteral(":/janus/chevron-ink.svg");
    v["menu-check"]      = mode == ThemeMode::Dark
        ? QStringLiteral(":/janus/menu-check-dark.svg")
        : QStringLiteral(":/janus/menu-check.svg");
    v["group-mark"]      = mode == ThemeMode::Dark
        ? QStringLiteral(":/janus/group-mark-dark.svg")
        : QStringLiteral(":/janus/group-mark.svg");
    v["group-mark-faint"] = mode == ThemeMode::Dark
        ? QStringLiteral(":/janus/group-mark-faint-dark.svg")
        : QStringLiteral(":/janus/group-mark-faint.svg");
    v["danger"]         = css(tokenColor(ThemeToken::Danger, mode));
    v["warning"]        = css(tokenColor(ThemeToken::Warning, mode));
    // 片5 警示条(设计 .assoc-note):Warning 令牌弱化底/描边(保 alpha)。
    {
        QColor warnSoft = tokenColor(ThemeToken::Warning, mode);
        warnSoft.setAlphaF(0.10);
        QColor warnLine = tokenColor(ThemeToken::Warning, mode);
        warnLine.setAlphaF(0.28);
        v["warning-soft"] = css(warnSoft);
        v["warning-line"] = css(warnLine);
        // M2 状态条(OCR / 二维码等):成功、危险同法弱化底。
        QColor okSoft = tokenColor(ThemeToken::Success, mode);
        okSoft.setAlphaF(0.12);
        QColor dangerSoft = tokenColor(ThemeToken::Danger, mode);
        dangerSoft.setAlphaF(0.10);
        v["success"] = css(tokenColor(ThemeToken::Success, mode));
        v["success-soft"] = css(okSoft);
        v["danger-soft"] = css(dangerSoft);
    }
    // P25 字号缩放:13px 基准 × 百分比(qRound)。应用级 QSS 的 QWidget{font-size}
    // 压过 QApplication::setFont(样式表下字体不传播),缩放必须写进样式表。
    // ≤0 回落 100;宽夹取 50–300 防呆,策略窄域(85–130)由设置层夹取。
    const int pct = fontScalePercent > 0 ? qBound(50, fontScalePercent, 300) : 100;
    const auto scaledPx = [pct](qreal base) {
        return QStringLiteral("%1px").arg(qRound(base * pct / 100.0));
    };
    v["font-size"]      = scaledPx(13.0);
    // 片2/片4 多档字号(tokens.css text-2xs/sm/md/lg),随缩放等比。
    v["font-size-2xs"]  = scaledPx(10.0);
    v["font-size-xs"]   = scaledPx(11.0);
    v["font-size-sm"]   = scaledPx(12.0);
    v["font-size-md"]   = scaledPx(14.0);
    v["font-size-lg"]   = scaledPx(16.0);
    v["font-size-xl"]   = scaledPx(20.0);
    v["ui-font"] = QStringLiteral(
        "\"Space Grotesk\", \".AppleSystemUIFont\", \"PingFang SC\", \"Noto Sans CJK SC\", "
        "\"Ubuntu\", \"Noto Sans\", \"DejaVu Sans\", \"Helvetica Neue\", "
        "\"Microsoft YaHei UI\", \"Microsoft YaHei\", \"Segoe UI\", system-ui, sans-serif");
    v["mono-font"] = QStringLiteral(
        "\"JetBrains Mono\", \"SF Mono\", \"Menlo\", \"Cascadia Mono\", \"Consolas\", "
        "\"Noto Sans Mono\", \"Liberation Mono\", \"DejaVu Sans Mono\", "
        "\"PingFang SC\", \"Noto Sans CJK SC\", \"Microsoft YaHei UI\", monospace");
    return v;
}

void applyStyleTokens(QString& qss, const QHash<QString, QString>& tokens) {
    for (auto it = tokens.cbegin(); it != tokens.cend(); ++it)
        qss.replace(QStringLiteral("%") + it.key() + QStringLiteral("%"), it.value());
}

void appendBaseAndChromeQss(QString& qss) {
    // Baseline app-chrome stylesheet. %marker% tokens are replaced in applyStyleTokens.
    qss += QStringLiteral(R"(
QWidget {
    background-color: %surface%;
    color: %text%;
    font-family: %ui-font%;
    font-size: %font-size%;
}
QMainWindow, QDialog { background-color: %surface%; }
QToolTip {
    background-color: %surface-raised%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
    padding: 4px 8px;
}
/* 品牌色金属标题栏(B2-12):底色(三停渐变 + 顶部高光 + 拉丝 + 底边发丝线
   + 失焦叠层)由 MetalBar 在 QMenuBar 绘制前自绘,QSS 只给前景:栏上文字
   bar.ink,菜单项 28 高、6 圆角,悬停/按下为 bar.hover / bar.press。 */
QMenuBar { padding: 0px; background: transparent; border: none; color: %bar-ink%; }
QMenuBar::item { background: transparent; margin: 6px 0px; padding: 5px 10px; border-radius: 6px; color: %bar-ink%; }
QMenuBar::item:selected { background-color: %bar-hover%; color: %bar-ink%; }
QMenuBar::item:pressed { background-color: %bar-press%; color: %bar-ink%; }
/* 金属栏上的角部件(品牌标/右簇/窗控)透底,否则刷出 surface 色块盖住栏。 */
#brandBadge, #brandBadge QLabel, #menuRightCluster, #windowControls { background: transparent; }
#brandBadge QLabel#brandJanus { color: %bar-ink%; font-weight: 600; }
/* 菜单(Main「编辑」下拉):raised 底、10 圆角、发丝描边代阴影;
   行高 30、6 圆角,悬停 accent.soft 底 + 正文色(填充色不当底,字不变色)。 */
QMenu { background-color: %surface-raised%; border: 1px solid %hairline%; border-radius: 10px; padding: 6px; }
QMenu::item { padding: 6px 24px 6px 10px; border-radius: 6px; color: %text%; }
QMenu::item:selected { background-color: %accent-soft%; color: %text%; }
QMenu::item:disabled { color: %text-faint%; }
QMenu::separator { height: 1px; background: %hairline%; margin: 4px 8px; }
/* 勾选项(B2-04):accent-ink ✓,不勾的可勾选项不画框。 */
QMenu::indicator { width: 14px; height: 14px; }
QMenu::indicator:checked, QMenu::indicator:exclusive:checked { image: url(%menu-check%); }
/* 品牌色金属状态栏(B3-10):用另一种品牌色,底色由 JanusStatusBar 自绘;
   24 高,文字一律等宽 11px(含临时消息),读数段之间 1px 分隔。
   xs 字号与等宽族须落到常驻 QLabel 段(全局 QWidget 基准会压住)。 */
QStatusBar { background: transparent; color: %status-ink%; border: none; min-height: 24px; font-size: %font-size-xs%; font-family: %mono-font%; }
QStatusBar QLabel { background: transparent; color: %status-ink%; font-size: %font-size-xs%; font-family: %mono-font%; }
QStatusBar QLabel#sbZoom { font-weight: 600; }
QStatusBar QFrame[janusSbSeg="true"] { background: transparent; border: none; border-left: 1px solid %status-sep%; padding: 0px 12px; }
QStatusBar::item { border: none; }
/* 按钮(B1-01 按钮状态表):次要 = surface 底 + strong 边;主按钮(:default)
   = 强调填充竖向渐变 + 1px accent.edge(填充与底色只有 1.5:1 / 2.8:1,
   两套主题都必须加边);禁用 = sunken 底 + tertiary 字 + hair 边。 */
QPushButton {
    background-color: %surface%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
    padding: 5px 14px;
}
QPushButton:hover { background-color: %surface-hover%; }
QPushButton:pressed { background-color: %surface-active%; }
QPushButton:focus { border-color: %accent-ring%; }
QPushButton:default {
    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-fill-top%, stop:0.55 %accent%, stop:1 %accent-fill-bottom%);
    color: %text-on-accent%; border-color: %accent-line%; font-weight: 600;
}
QPushButton:default:hover {
    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-hover-top%, stop:0.55 %accent-hover%, stop:1 %accent-hover-bottom%);
}
QPushButton:default:pressed { background-color: %accent-press%; }
QPushButton:disabled, QPushButton:default:disabled {
    background-color: %surface-sunken%; color: %text-faint%; border-color: %hairline%;
}
)");
}

void appendInputsAndSegmentsQss(QString& qss) {
    qss += QStringLiteral(R"(QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QTextEdit {
    background-color: %surface-raised%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
    padding: 4px 8px;
    selection-background-color: %accent%;
    selection-color: %text-on-accent%;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QPlainTextEdit:focus, QTextEdit:focus { border: 1px solid %accent-ring%; }
QComboBox::drop-down { border: none; width: 18px; }
QComboBox QAbstractItemView {
    background-color: %surface-raised%;
    border: 1px solid %hairline%;
    selection-background-color: %accent-soft%;
    selection-color: %text%;
}
QListView, QTreeView, QTableView {
    background-color: %surface%;
    border: 1px solid %hairline%;
    outline: none;
}
/* 选中行 = accent.soft 底 + 正文色(B1-01:选中、悬停底;强调字另用 ink)。 */
QListView::item:hover, QTreeView::item:hover { background-color: %surface-hover%; }
QListView::item:selected, QTreeView::item:selected {
    background-color: %accent-soft%;
    color: %text%;
}
QDockWidget { titlebar-close-icon: none; }
QDockWidget::title {
    background-color: %surface-sunken%;
    padding: 5px 8px;
    border-bottom: 1px solid %hairline%;
}
QScrollBar:vertical { background: transparent; width: 12px; margin: 0; }
QScrollBar::handle:vertical { background: %hairline-strong%; border-radius: 5px; min-height: 28px; }
QScrollBar::handle:vertical:hover { background: %text-faint%; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 0; }
QScrollBar::handle:horizontal { background: %hairline-strong%; border-radius: 5px; min-width: 28px; }
QScrollBar::handle:horizontal:hover { background: %text-faint%; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QCheckBox, QRadioButton { spacing: 6px; }
QTabBar::tab {
    background: %surface-sunken%;
    color: %text-muted%;
    padding: 6px 14px;
    border: 1px solid %hairline%;
    border-bottom: none;
    border-top-left-radius: 6px;
    border-top-right-radius: 6px;
}
QTabBar::tab:selected { background: %surface-raised%; color: %text%; }
QTabWidget::pane { border: 1px solid %hairline%; top: -1px; }
/* 语义色：打 janusRole="danger" 动态属性的标签随主题取 Danger 令牌。 */
QLabel[janusRole="danger"] { color: %danger%; background: transparent; }
/* 分段控件：janusSegment 段按钮无缝拼接，选中段取强调色；首/尾段外侧圆角。 */
QPushButton[janusSegment="true"] {
    background: %surface-sunken%;
    color: %text-muted%;
    border: 1px solid %hairline%;
    border-radius: 0;
    padding: 3px 10px;
}
QPushButton[janusSegment="true"]:hover { background: %surface-hover%; color: %text%; }
QPushButton[janusSegment="true"]:checked {
    background: %accent%; color: %text-on-accent%; border-color: %accent-line%; font-weight: 600;
}
QPushButton[janusSegment="true"]:disabled { color: %text-faint%; background: transparent; }
QPushButton[janusSegmentPos="first"] { border-top-left-radius: 6px; border-bottom-left-radius: 6px; }
QPushButton[janusSegmentPos="last"]  { border-top-right-radius: 6px; border-bottom-right-radius: 6px; }
QPushButton[janusSegmentPos="mid"]   { border-left: none; border-right: none; }
QPushButton[janusSegmentPos="only"]  { border-radius: 6px; }   /* 单段:两侧皆圆角 */
)");
}

void appendFindBarQss(QString& qss) {
    qss += QStringLiteral(R"(
/* 紧凑图标按钮(对齐设计稿 .iconbtn):qbar 动作键 + 步进器 −/+。 */
QToolButton[janusQuickBtn="true"], QPushButton[janusQuickBtn="true"] {
    background: transparent; color: %text-muted%;
    border: none; border-radius: 6px; padding: 4px 7px;
}
QToolButton[janusQuickBtn="true"]:hover,   QPushButton[janusQuickBtn="true"]:hover   { background: %surface-hover%;  color: %text%; }
QToolButton[janusQuickBtn="true"]:pressed, QPushButton[janusQuickBtn="true"]:pressed { background: %surface-active%; color: %text%; }
QToolButton[janusQuickBtn="true"]:disabled, QPushButton[janusQuickBtn="true"]:disabled { color: %text-faint%; }
/* 查找文件名栏(B2-05):画布顶上的浮条,surface 底 + 下缘发丝线;输入框凹底、
   聚焦描强调环,文件名等宽;计数等宽加粗,无匹配警示色、无效正则危险色。 */
QFrame#findBar { background-color: %surface%; border: none; border-bottom: 1px solid %hairline%; }
QFrame#findField { background-color: %surface-sunken%; border: 2px solid transparent; border-radius: 6px; }
QFrame#findField[janusFocused="true"] { border-color: %accent-ring%; }
QFrame#findField QLabel { background: transparent; }
QFrame#findField QLineEdit {
    background: transparent; border: none; padding: 0px;
    font-family: %mono-font%;
    font-size: %font-size-sm%;
}
QLabel#findCountLabel {
    background: transparent; font-weight: 600; font-size: %font-size-sm%;
    font-family: %mono-font%;
}
QLabel#findCountLabel[janusRole="warning"] { color: %warning%; }
QLabel#findCountLabel[janusRole="danger"] { color: %danger%; }
)");
}

void appendCanvasAndQuickBarQss(QString& qss) {
    qss += QStringLiteral(R"(
/* 画布底部短提示(B2-10「已切换到…  撤销」):raised 底、发丝描边代阴影(不挂阴影效果,
   画布在下面持续刷新);操作是强调色文字按钮。 */
QFrame#canvasToast { background-color: %surface-raised%; border: 1px solid %hairline%; border-radius: 10px; }
QFrame#canvasToast QLabel { background: transparent; color: %text%; }
QFrame#canvasToast QLabel#canvasToastDetail { color: %text-muted%; }
QFrame#canvasToast QToolButton { background: transparent; border: none; padding: 0px 2px; color: %accent-ink%; font-weight: 600; }
QFrame#canvasToast QToolButton:hover { text-decoration: underline; }
/* 画布顶部常驻提示条(B3-12「源文件已被移除」):raised 底 + 警示色描边。 */
QFrame#canvasBanner { background-color: %surface-raised%; border: 1px solid %warning%; border-radius: 10px; }
QFrame#canvasBanner QLabel { background: transparent; color: %text%; }
QLabel#canvasBannerText { font-weight: 600; }
QLabel#canvasBannerPath {
    color: %text-muted%; font-size: %font-size-sm%;
    font-family: %mono-font%;
}
/* 主工具栏(Main 主工具栏):chrome 底(白/黑区的工具栏色)、下缘 hairline、
   44 高;按钮中性,悬停/焦点才出现强调色。「编辑」为主操作:强调填充 +
   1px accent.edge,展开为 accent.press。 */
/* Qt 把工具栏 padding-left 当四边统一边距(PM_ToolBarFrameWidth):7px + 30 高按钮 = 设计 44 高。 */
QToolBar#quickBar { background: %chrome%; border: none; border-bottom: 1px solid %hairline%; padding: 7px; spacing: 2px; }
#quickBar QToolButton { color: %text%; }
#quickBar QToolButton:disabled { color: %text-faint%; }   /* 需压过上一条的 ID 选择器 */
#quickBar QToolButton:focus { border: 1px solid %accent-ring%; }
/* chrome 底(#F3F3F4)上 surface.hover 几乎看不出,悬停 / 按下改半透明洗色(设计 .tb:hover)。 */
#quickBar QToolButton[janusQuickBtn="true"]:hover   { background: %hover-wash%; }
#quickBar QToolButton[janusQuickBtn="true"]:pressed { background: %press-wash%; }
#quickBar QToolButton[janusQuickBtn="true"]:checked { background: %accent-soft%; color: %accent-ink%; }   /* 可勾选工具(封面单页) */
/* 下拉键「日常看图」「更多」:原生绘制会在 chrome 底上露出一块白框,箭头压在末字上。
   改由 QSS 接管——无填充;模式选择器只留 1px strong 描边作选择器提示,展开时描边
   换 accent.ring;「更多」平铺,展开为 accent.soft。右侧预留 12px chevron + 间距。 */
#quickBar QToolButton#qbMode, #quickBar QToolButton#qbMore {
    background: transparent; color: %text%; border-radius: 6px; min-height: 23px;   /* +3 (Qt 工具键补偿) + 内边距 2 + 描边 2 = 30 */
}
#quickBar QToolButton#qbMode { border: 1px solid %hairline-strong%; padding: 1px 26px 1px 9px; font-weight: 500; }
#quickBar QToolButton#qbMore { border: 1px solid transparent; padding: 1px 26px 1px 10px; }
#quickBar QToolButton#qbMode:hover, #quickBar QToolButton#qbMore:hover { background: %hover-wash%; }
#quickBar QToolButton#qbMode:pressed, #quickBar QToolButton#qbMore:pressed { background: %press-wash%; }
#quickBar QToolButton#qbMode:focus, #quickBar QToolButton#qbMode:open,
#quickBar QToolButton#qbMore:focus { border-color: %accent-ring%; }
#quickBar QToolButton#qbMore:open { background: %accent-soft%; }
)");
    qss += QStringLiteral(R"(#quickBar QToolButton#qbEdit {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-fill-top%, stop:0.55 %accent%, stop:1 %accent-fill-bottom%);
    color: %text-on-accent%; border: 1px solid %accent-line%;
    font-weight: 600; padding: 3px 26px 3px 9px; border-radius: 6px;
}
#quickBar QToolButton#qbEdit:hover {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-hover-top%, stop:0.55 %accent-hover%, stop:1 %accent-hover-bottom%);
}
#quickBar QToolButton#qbEdit:pressed, #quickBar QToolButton#qbEdit:open { background: %accent-press%; }
#quickBar QToolButton#qbEdit:focus { border: 2px solid %accent-ring%; padding: 2px 25px 2px 8px; }
#quickBar QToolButton#qbEdit:disabled { background: %surface-sunken%; color: %text-faint%; border-color: %hairline%; }
/* 三个下拉键的 chevron 垂直居中贴右(默认画在右下角)。 */
#quickBar QToolButton#qbMode::menu-indicator, #quickBar QToolButton#qbMore::menu-indicator,
#quickBar QToolButton#qbEdit::menu-indicator {
    subcontrol-origin: padding; subcontrol-position: center right;
    width: 12px; height: 12px; right: 8px;
}
#quickBar QToolButton#qbMode::menu-indicator { image: url(%chevron-faint%); }
#quickBar QToolButton#qbMore::menu-indicator, #quickBar QToolButton#qbEdit::menu-indicator { image: url(%chevron-ink%); }
#quickBar QToolButton#qbEdit::menu-indicator:disabled { image: url(%chevron-faint%); }
/* 使用模式的下拉工具(输出 ▾ / AI 修图 ▾):右侧留出 chevron,居中贴右。 */
#quickBar QToolButton[janusQuickBtn="true"][janusModeMenu="true"] { padding-right: 22px; }
#quickBar QToolButton[janusModeMenu="true"]::menu-indicator {
    image: url(%chevron-ink%); subcontrol-origin: padding; subcontrol-position: center right;
    width: 12px; height: 12px; right: 6px;
}
#quickBar QToolButton[janusModeMenu="true"]::menu-indicator:disabled { image: url(%chevron-faint%); }
)");
    qss += QStringLiteral(R"(/* 使用模式的分体按钮(截图 | ▾):左侧单击直接启动主操作,右侧箭头展开附属下拉菜单。 */
#quickBar QToolButton[janusQuickBtn="true"][janusSplitMenu="true"] { padding-right: 23px; }
#quickBar QToolButton[janusSplitMenu="true"]::menu-button {
    background: transparent;
    border: none;
    border-left: 1px solid %hairline%;
    border-top-right-radius: 6px;
    border-bottom-right-radius: 6px;
    margin: 5px 0;
    width: 18px;
}
#quickBar QToolButton[janusSplitMenu="true"]::menu-button:disabled {
    border-left-color: transparent;
}
#quickBar QToolButton[janusSplitMenu="true"]::menu-button:hover {
    background: %hover-wash%;
    border-left-color: %hairline-strong%;
    margin: 0;
}
#quickBar QToolButton[janusSplitMenu="true"]::menu-button:pressed {
    background: %press-wash%;
    border-left-color: %hairline-strong%;
    margin: 0;
}
#quickBar QToolButton[janusSplitMenu="true"]::menu-arrow {
    image: url(%chevron-ink%);
    width: 12px;
    height: 12px;
}
#quickBar QToolButton[janusSplitMenu="true"]::menu-arrow:disabled {
    image: url(%chevron-faint%);
}
/* 工具组(B2-07):右下角 7px 小三角标出「这是一组」,不另占宽度;按住 / 右键 / Alt+↓ 展开。 */
#quickBar QToolButton[janusToolGroup="true"]::menu-indicator {
    image: url(%group-mark%); subcontrol-origin: border; subcontrol-position: bottom right;
    width: 7px; height: 7px; right: 2px; bottom: 3px;
}
#quickBar QToolButton[janusToolGroup="true"]::menu-indicator:disabled { image: url(%group-mark-faint%); }
/* 模式菜单:当前模式行强调字 + 600(行首有模式图标时 Qt 不画勾,靠字色标明)。 */
QMenu#dailyModeMenu::item:checked { color: %accent-ink%; font-weight: 600; }
/* 细分隔线:工具栏 strong 发丝;状态栏段间分隔取状态栏墨色的弱化值。 */
QFrame#qbSep { background-color: %hairline-strong%; border: none; margin: 9px 0; }
QFrame#sbSep { background-color: %status-sep%; border: none; margin: 0px; }
/* 自绘窗口控制(B2-12 窗控):三颗品牌圆钮,按钮本身始终透明——悬停 / 按下只靠圆钮
   提亮(QIcon::Active),不铺方形洗色。 */
QToolButton[janusWinBtn="true"] { background: transparent; border: none; border-radius: 0; }
QToolButton[janusWinBtn="true"]:hover, QToolButton[janusWinBtn="true"]:pressed { background: transparent; }
)");
}

void appendNavAndSettingsFormQss(QString& qss) {
    qss += QStringLiteral(R"(/* 导航纵栏(设置窗等浮层对话框,设计 .pf-nav):sunken 底、右缘 hairline;
   条目圆角胶囊;:hover 在前 :selected 在后——同特异度下后者胜出,选中行
   悬停仍保 accent-soft。 */
QListWidget[janusNavRail="true"] {
    background-color: %surface-sunken%;
    border: none;
    border-right: 1px solid %hairline%;
    padding: 8px 6px;
    outline: none;
}
QListWidget[janusNavRail="true"]::item {
    color: %text-muted%;
    background: transparent;
    border-radius: 6px;
    padding: 8px 10px;
    margin: 1px 2px;
}
QListWidget[janusNavRail="true"]::item:hover { background-color: %surface-hover%; color: %text%; }
QListWidget[janusNavRail="true"]::item:selected { background-color: %accent-soft%; color: %text%; font-weight: 600; }
QListWidget[janusNavRail="true"]::item:disabled { color: %text-faint%; }
/* 幽灵按钮(B1-01 幽灵):透明无边、secondary 字,悬停/按下为中性洗色。 */
QPushButton[janusGhostBtn="true"] { background: transparent; border: 1px solid transparent; color: %text-muted%; }
QPushButton[janusGhostBtn="true"]:hover { background-color: %hover-wash%; color: %text%; }
QPushButton[janusGhostBtn="true"]:pressed { background-color: %press-wash%; }
QPushButton[janusGhostBtn="true"]:focus { border-color: %accent-ring%; }
/* 危险按钮(B1-01:危险永不实心):danger 描边 + 文字,悬停仅弱洗色。 */
QPushButton[janusDangerBtn="true"] { background: transparent; color: %danger%; border: 1px solid %danger%; }
QPushButton[janusDangerBtn="true"]:hover { background-color: %danger-hover%; }
QPushButton[janusDangerBtn="true"]:pressed { background-color: %danger-press%; }
/* 文字链接按钮(B1-01 文字链接):accent.ink 字,悬停中性洗色。 */
QPushButton[janusLinkBtn="true"] { background: transparent; color: %accent-ink%; border: 1px solid transparent; }
QPushButton[janusLinkBtn="true"]:hover { background-color: %hover-wash%; }
QPushButton[janusLinkBtn="true"]:pressed { background-color: %press-wash%; }
/* 设置窗底栏(设计 .pf-foot):上缘 hairline 分界(QFrame 才吃 QSS 盒模型)。 */
#settingsFoot { border-top: 1px solid %hairline%; }
/* 行式设置分组(设计 .sgroup/.srow):组头强调色小字、行主文/描述分级字号,
   hairline 通用分隔条,设置页滚动区免边框。 */
QLabel[janusRole="groupTitle"] { color: %accent-ink%; font-size: %font-size-2xs%; font-weight: 600; background: transparent; }
QLabel[janusRole="groupDesc"] { color: %text-faint%; font-size: %font-size-sm%; background: transparent; }
QLabel[janusRole="rowTitle"] { font-size: %font-size-md%; font-weight: 500; background: transparent; }
QLabel[janusRole="rowDesc"] { color: %text-faint%; font-size: %font-size-sm%; background: transparent; }
QFrame[janusHairline="true"] { background-color: %hairline%; border: none; }
QScrollArea[janusSettingsPage="true"] { background: %surface%; border: none; }
/* 设置窗头部(设计 .pf-head):下缘 hairline;图标牌 accent-soft 圆角;
   标题/副标分级;设置搜索框 sunken 底、聚焦强调描边。 */
#settingsHead { border-bottom: 1px solid %hairline%; }
#settingsHeadIcon { background-color: %accent-soft%; border-radius: 6px; }
QLabel[janusRole="dialogTitle"] { font-size: %font-size-lg%; font-weight: 600; background: transparent; }
QLabel[janusRole="dialogTitleSub"] { color: %text-faint%; font-size: %font-size-sm%; background: transparent; }
/* S-BROWSE 片1(修 role= 属性令 QSS 命中):浏览工作台三段——树组标题
   (设计 .tree-cap:faint 小字)、信息面板键列(.irow .k:muted)、信息
   预览框(.info-prev:hairline 描边圆角、sunken 兜底)。分区标题复用
   groupTitle(设计 .info-sec-t 同为 accent 小字)。 */
QLabel[janusRole="treeCap"] { color: %text-faint%; font-size: %font-size-2xs%; font-weight: 600; background: transparent; }
QLabel[janusRole="infoKey"] { color: %text-muted%; font-size: %font-size-sm%; background: transparent; }
QLabel[janusRole="infoPreview"] { border: 1px solid %hairline%; border-radius: 6px; background: %surface-sunken%; }
QLabel[janusRole="infoSub"] { color: %text-faint%; font-size: %font-size-xs%; background: transparent; }
QLineEdit#settingsSearch {
    background-color: %surface-sunken%;
    border: 1px solid %hairline%;
    border-radius: 6px;
    padding: 4px 10px;
    color: %text%;
}
QLineEdit#settingsSearch:focus { border: 1px solid %accent-ring%; }
)");
}

void appendFormControlsAndDockQss(QString& qss) {
    qss += QStringLiteral(R"(/* 联动锁钮(设计 .mlock):sunken 小方钮,锁定态 accent-soft。
   (关联磁贴 QSS 段已随 S-SETTINGS 片1 富卡自绘化移除。) */
QToolButton[janusLockBtn="true"] {
    background-color: %surface-sunken%;
    border: 1px solid %hairline%;
    border-radius: 6px;
    padding: 4px;
}
QToolButton[janusLockBtn="true"]:hover { background-color: %surface-hover%; }
QToolButton[janusLockBtn="true"]:checked {
    background-color: %accent-soft%;
    border-color: %accent-line%;
}
/* 警示条(设计 .assoc-note):Warning 弱化底、圆角,内部标签透明。 */
QFrame[janusNoteWarn="true"] {
    background-color: %warning-soft%;
    border: 1px solid %warning-line%;
    border-radius: 6px;
}
QFrame[janusNoteWarn="true"] QLabel { background: transparent; color: %text-muted%; }
/* 引导横幅(F34 片3,设计 assoc 引导条):强调弱化底 + 强调描边,圆角,
   内部标签透明(标题/描述色走 janusRole 段)。 */
QFrame[janusNoteAccent="true"] {
    background-color: %accent-soft%;
    border: 1px solid %accent-line%;
    border-radius: 8px;
}
QFrame[janusNoteAccent="true"] QLabel { background: transparent; }
/* 格式芯片(默认应用交接对话框):raised 圆角卡。 */
QFrame[janusChip="true"] {
    background-color: %surface-raised%;
    border: 1px solid %hairline%;
    border-radius: 6px;
}
QFrame[janusChip="true"] QLabel { background: transparent; }
/* 步进器(设计 .pstep):raised 圆角壳,值域等宽字体、两侧 hairline 分界。 */
QFrame[janusStepper="true"] {
    background-color: %surface-raised%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
}
QFrame[janusStepper="true"] QSpinBox {
    border: none;
    border-left: 1px solid %hairline%;
    border-right: 1px solid %hairline%;
    border-radius: 0;
    background: transparent;
    font-family: %mono-font%;
}
/* 滑杆/步进数值标签(设计 .sslider .val):等宽字体防跳动。 */
QLabel[janusRole="monoValue"] {
    font-family: %mono-font%;
    background: transparent;
}
/* 坞控制条(S-MAIN,新稿 app.css .dock-controls):行底 hairline 分线,
   领字 text-xs faint;迷你选择器 .minisel(raised 圆角壳)与降序勾选
   .check(方框,选中 accent 实底白✓)。 */
QWidget[janusDockControls="true"] {
    background-color: %chrome%;
    border-bottom: 1px solid %hairline%;
}
)");
}

void appendDockAndHistoryQss(QString& qss) {
    // MSVC 单个字符串字面量上限 16 KB:按子系统拆分为 <= 6 KB 的原始字面量。
    qss += QStringLiteral(R"(
/* B7-T4 编辑记录抽屉:画布右侧,左边一道发丝线;每步一张卡,像素步骤 / 停用淡显,缺插件警示描边。 */
QFrame#editHistoryPanel { background-color: %surface%; border-left: 1px solid %hairline%; }
QFrame#editHistoryHead { border-bottom: 1px solid %hairline%; }
QFrame[janusEditStep="on"], QFrame[janusEditStep="dim"], QFrame[janusEditStep="missing"] {
    background-color: %surface%; border: 1px solid %hairline%; border-radius: 8px;
}
QFrame[janusEditStep="on"]:focus { border-color: %accent-ring%; }
QFrame[janusEditStep="dim"] QLabel { color: %text-faint%; }
QFrame[janusEditStep="missing"] { border-color: %warning%; }
QLabel#editStepNumber { background-color: %surface-sunken%; border-radius: 9px; font-size: 11px; }
/* 收起的缩略图栏悬停浮出(盖在画布上):与坞同底色,贴画布一侧一道发丝线。 */
QFrame#thumbnailPeek {
    background-color: %chrome%;
    border-top: 1px solid %hairline%;
}
QLabel[janusRole="dockLabel"] {
    background: transparent;
    color: %text%;
    font-weight: 600;
}
QComboBox[janusMiniSel="true"], QToolButton[janusMiniSel="true"],
QLineEdit[janusMiniSel="true"] {
    background-color: %surface-raised%;
    border: 1px solid %hairline%;
    border-radius: 6px;
    padding: 3px 8px 3px 10px;
    color: %text%;
    font-size: %font-size-sm%;
}
QComboBox[janusMiniSel="true"]:hover, QToolButton[janusMiniSel="true"]:hover {
    background-color: %surface-hover%;
}
QComboBox[janusMiniSel="true"]::drop-down { border: none; width: 18px; }
QToolButton[janusDockToggle="true"] {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 0;
}
QToolButton[janusDockToggle="true"]:hover { background-color: %surface-hover%; }
QToolButton[janusDockToggle="true"]:checked {
    background-color: %accent-soft%;
    border-color: %accent-line%;
}
QCheckBox[janusDockCheck="true"] {
    background: transparent;
    color: %text-muted%;
    font-size: %font-size-sm%;
    spacing: 6px;
}
QCheckBox[janusDockCheck="true"]:checked { color: %text%; }
QCheckBox[janusDockCheck="true"]::indicator {
    width: 15px; height: 15px;
    border: 1.5px solid %hairline-strong%;
    border-radius: 4px;
    background-color: %surface%;
}
QCheckBox[janusDockCheck="true"]::indicator:checked {
    background-color: %accent%;
    border-color: %accent-line%;
    /* 复核修正(中1):QSS image: 不解码 data URI(按文件名走 QIcon,全 DPR
       出空图)——改 Qt 资源 SVG,icon engine 按逻辑尺寸与 DPR 栅格化。
       勾色随主题取填充上的字色(绿白深青、红黑白)。 */
    image: url(%check-glyph%);
}
/* 复核修正(中5):minisel 属性段与 :focus 同特异度、书写在后会盖掉全局
   focus 描边——补属性+伪类(更高特异度)的键盘焦点反馈。 */
QComboBox[janusMiniSel="true"]:focus, QLineEdit[janusMiniSel="true"]:focus,
QToolButton[janusMiniSel="true"]:focus {
    border-color: %accent-ring%;
}
)");
}

void appendPrimaryAndTaskCardQss(QString& qss) {
    // M2 页(截图与办公):同一窗口里多个强调按钮(janusPrimary,与 :default 同画法),
    // 以及按语气上色的状态条 janusMsg = info / success / warning / danger。
    qss += QStringLiteral(R"(
QPushButton[janusPrimary="true"] {
    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-fill-top%, stop:0.55 %accent%, stop:1 %accent-fill-bottom%);
    color: %text-on-accent%; border-color: %accent-line%; font-weight: 600;
}
QPushButton[janusPrimary="true"]:hover {
    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-hover-top%, stop:0.55 %accent-hover%, stop:1 %accent-hover-bottom%);
}
QPushButton[janusPrimary="true"]:pressed { background-color: %accent-press%; }
QPushButton[janusPrimary="true"]:disabled {
    background-color: %surface-sunken%; color: %text-faint%; border-color: %hairline%;
}
QFrame[janusMsg] { border: none; border-radius: 8px; background-color: %surface-sunken%; }
QFrame[janusMsg="success"] { background-color: %success-soft%; }
QFrame[janusMsg="warning"] { background-color: %warning-soft%; }
QFrame[janusMsg="danger"]  { background-color: %danger-soft%; }
QFrame[janusMsg] QLabel { background: transparent; }
)");

    // B2-10 后台任务卡(运行中切换模式时浮在画布顶部):与画布轻提示同一张浮起的卡。
    qss += QStringLiteral(R"(
QFrame#taskCard { background-color: %surface-raised%; border: 1px solid %hairline%; border-radius: 10px; }
QFrame#taskCard QLabel { background: transparent; color: %text%; }
QFrame#taskCard QLabel#taskCardTitle { font-weight: 600; }
QFrame#taskCard QLabel#taskCardReadout { color: %text-muted%; }
QFrame#taskCard QToolButton { background: transparent; border: none; padding: 0px 2px; color: %accent-ink%; font-weight: 600; }
QFrame#taskCard QToolButton:hover { text-decoration: underline; }
)");
}

void appendEditAndAiStageQss(QString& qss) {
    // M4 页(编辑):B6-01 模板套件——舞台、参数栏、分节、凹槽分段、标签芯片、
    // 统一底栏、预览上的对比胶囊与读数胶囊(浮层底不随主题)。
    qss += QStringLiteral(R"(
QFrame#editStage { background-color: %stage%; border: none; }
QFrame[janusEditPanel="true"] { background-color: %surface%; border: none; border-left: 1px solid %hairline%; }
QFrame#editPanelHeader { background: transparent; border: none; border-bottom: 1px solid %hairline%; }
QLabel#editPanelTitle { background: transparent; font-weight: 600; }
QLabel#editPanelSub {
    background: transparent; color: %text-faint%; font-size: %font-size-xs%;
    font-family: %mono-font%;
}
QScrollArea#editPanelScroll, QWidget#editPanelContent { background: transparent; border: none; }
QFrame[janusEditSection="true"] { background: transparent; border: none; border-bottom: 1px solid %hairline%; }
QFrame[janusEditSection="true"] QLabel { background: transparent; }
QLabel[janusRole="editSectionTitle"] { color: %text-muted%; font-size: %font-size-sm%; font-weight: 600; }
QToolButton[janusRole="editSectionToggle"] {
    background: transparent; border: none; padding: 0px; text-align: left;
    color: %text%; font-size: %font-size-sm%; font-weight: 600;
}
QLabel[janusRole="editSectionNote"] { color: %text-faint%; font-size: %font-size-xs%; }
QLabel[janusRole="editSectionNote"][janusTone="warning"] { color: %warning%; }
QLabel[janusRole="editRowLabel"] { color: %text-muted%; font-size: %font-size-sm%; }
QFrame[janusEditSeg="true"] { background-color: %surface-sunken%; border: 1px solid %hairline%; border-radius: 7px; }
QFrame[janusEditSeg="true"] QPushButton {
    background: transparent; border: 1px solid transparent; border-radius: 5px;
    min-height: 24px; padding: 0px 8px; color: %text-muted%; font-size: %font-size-sm%;
}
QFrame[janusEditSeg="true"] QPushButton:hover { color: %text%; }
QFrame[janusEditSeg="true"] QPushButton:checked {
    background-color: %surface-raised%; color: %text%; font-weight: 600; border-color: %hairline-strong%;
}
QPushButton[janusChip="true"] {
    min-height: 24px; max-height: 24px; padding: 0px 10px; border-radius: 13px;
    border: 1px solid %hairline-strong%; background-color: %surface%; color: %text%; font-size: %font-size-sm%;
}
QPushButton[janusChip="true"]:hover { border-color: %accent-ring%; }
QPushButton[janusChip="true"]:checked { background-color: %accent-soft%; border-color: %accent-ring%; font-weight: 600; }
QFrame[janusEditFooter="true"] { background-color: %surface%; border: none; border-top: 1px solid %hairline%; }
QFrame[janusEditFooter="true"] QPushButton { padding: 0px 10px; font-size: %font-size-sm%; }
QFrame[janusEditFooter="true"] QPushButton[janusFooterMain="true"] { padding: 0px 14px; font-size: %font-size%; }
QFrame#editCompare { background-color: %overlay-canvas%; border: none; border-radius: 15px; }
QFrame#editCompare QPushButton {
    background: transparent; border: none; border-radius: 13px; min-height: 26px; max-height: 26px;
    padding: 0px 12px; color: %overlay-text%; font-size: %font-size-sm%;
}
QFrame#editCompare QPushButton:checked { background-color: %overlay-accent%; color: %overlay-accent-ink%; font-weight: 600; }
QLabel#editCompareNote {
    background-color: %overlay-canvas%; color: %overlay-text%; border-radius: 13px;
    min-height: 26px; max-height: 26px; padding: 0px 10px; font-size: %font-size-sm%;
}
QLabel#editStageTag {
    background-color: %overlay-canvas%; color: %overlay-text%; border-radius: 6px; padding: 4px 8px;
    font-size: %font-size-xs%;
    font-family: %mono-font%;
}
QFrame[janusMsg="plain"] { background: transparent; }
/* B7 AI:模型准备块(按状态换描边与芯片色)与画布底部的处理状态条。 */
QFrame[janusModelCard="true"] { background-color: %surface%; border: 1px solid %hairline%; border-radius: 10px; }
QFrame[janusModelCard="true"][janusModelState="downloading"], QFrame[janusModelCard="true"][janusModelState="verifying"] { border-color: %accent-ring%; }
QFrame[janusModelCard="true"][janusModelState="failed"], QFrame[janusModelCard="true"][janusModelState="nospace"] { border-color: %warning%; }
QFrame[janusModelCard="true"] QLabel { background: transparent; }
QLabel#modelPrepName { font-weight: 600; }
QLabel#modelPrepChip { border-radius: 10px; padding: 0px 8px; font-size: %font-size-xs%; font-weight: 600; background-color: %surface-sunken%; color: %text-muted%; }
QLabel#modelPrepChip[janusModelState="ready"] { background-color: %success-soft%; color: %success%; }
QLabel#modelPrepChip[janusModelState="downloading"], QLabel#modelPrepChip[janusModelState="verifying"] { background-color: %accent-soft%; color: %accent-ink%; }
QLabel#modelPrepChip[janusModelState="failed"] { background-color: %danger-soft%; color: %danger%; }
QLabel#modelPrepChip[janusModelState="nospace"] { background-color: %warning-soft%; color: %warning%; }
QFrame[janusStageBanner="true"] { background-color: %surface-raised%; border: 1px solid %hairline%; border-radius: 10px; }
QFrame[janusStageBanner="true"][janusTone="busy"] { border-color: %accent-ring%; }
QFrame[janusStageBanner="true"][janusTone="warning"] { border-color: %warning%; }
QFrame[janusStageBanner="true"] QLabel { background: transparent; }
QLabel#stageBannerTitle { font-weight: 600; }
QFrame[janusEditNote="true"] QLabel#editNoteText { color: %text-muted%; font-size: %font-size-sm%; }
QFrame[janusEditNote="true"][janusMsg="plain"] QLabel#editNoteText { color: %text-faint%; }
)");
}

void appendReaderAndOutputQss(QString& qss) {
    // B8 阅读:主窗口打开压缩包、停在封面时画布右上角的书册信息卡。
    qss += QStringLiteral(R"(
QFrame#bookInfoCard { background-color: %surface-raised%; border: 1px solid %hairline%; border-radius: 12px; }
QFrame#bookInfoCard QLabel { background: transparent; }
QLabel#bookInfoThumb { border: 1px solid %hairline%; border-radius: 4px; }
QLabel#bookInfoTitle { font-size: %font-size-md%; font-weight: 600; }
QLabel#bookInfoFile {
    color: %text-muted%; font-size: %font-size-xs%;
    font-family: %mono-font%;
}
QLabel[bookInfoRole="meta"] { color: %text-muted%; font-size: %font-size-sm%; }
QLabel[bookInfoRole="key"] { color: %text-faint%; font-size: %font-size-sm%; }
QLabel[bookInfoRole="value"] { font-size: %font-size-sm%; }
QFrame#bookInfoActions { background: transparent; border: none; border-top: 1px solid %hairline%; }
/* B8-05 单张长图:画布顶部的缩放胶囊与底部临时键位提示(浮层底,不随主题)。 */
QFrame#longImageModes { background-color: %overlay-canvas%; border: none; border-radius: 15px; }
QFrame#longImageModes QPushButton {
    background: transparent; border: none; border-radius: 13px; min-height: 26px; max-height: 26px;
    padding: 0px 12px; color: %overlay-text%; font-size: %font-size-sm%;
}
QFrame#longImageModes QPushButton:checked { background-color: %overlay-accent%; color: %overlay-accent-ink%; font-weight: 600; }
/* B9 输出工具:左栏清单与预览底部读数胶囊。 */
QFrame[janusToolList="true"] { background-color: %surface%; border: none; border-right: 1px solid %hairline%; }
QFrame[janusToolListHead="true"] { background: transparent; border: none; border-bottom: 1px solid %hairline%; }
QFrame[janusToolListFoot="true"] { background: transparent; border: none; border-top: 1px solid %hairline%; }
QFrame[janusToolList="true"] QLabel { background: transparent; }
QLabel[janusRole="toolListTitle"] { font-weight: 600; }
QLabel[janusRole="toolListCount"] {
    border-radius: 10px; padding: 0px 7px; background-color: %accent-soft%; color: %accent-ink%;
    font-size: %font-size-xs%; font-family: %mono-font%;
}
QLabel[janusRole="toolListCount"][janusTone="warning"] { background-color: %warning-soft%; color: %warning%; }
QListWidget[janusToolListView="true"] { background: transparent; border: none; outline: none; }
QPushButton[janusToolFlat="muted"], QPushButton[janusToolFlat="accent"] { background: transparent; border: none; padding: 4px 8px; font-size: %font-size-sm%; }
QPushButton[janusToolFlat="muted"] { color: %text-muted%; }
QPushButton[janusToolFlat="accent"] { color: %accent-ink%; }
QPushButton[janusToolFlat="muted"]:hover, QPushButton[janusToolFlat="accent"]:hover { color: %text%; }
QPushButton[janusToolFlat="muted"]:disabled, QPushButton[janusToolFlat="accent"]:disabled { color: %text-faint%; }
QFrame[janusStagePill="true"] { background-color: %overlay-canvas%; border: none; border-radius: 14px; }
QFrame[janusStagePill="true"] QLabel {
    background: transparent; color: %overlay-text%; font-size: %font-size-sm%;
    font-family: %mono-font%;
}
QFrame[janusStagePill="true"] QToolButton { background: transparent; border: none; color: %overlay-text%; padding: 0px 4px; font-size: %font-size-md%; }
QFrame[janusStagePill="true"] QToolButton:disabled { color: rgba(242,242,244,0.35); }
QLabel#longImageHint {
    background-color: %overlay-canvas%; color: %overlay-text%; border-radius: 15px;
    padding: 6px 14px; font-size: %font-size-sm%;
}
)");
}

void appendBatchDialogQss(QString& qss) {
    // B9 批量处理:三栏卡片、流水线步骤卡、虚线「添加操作」、结果读数块、来源条。
    qss += QStringLiteral(R"(
QWidget[janusBatchBody="true"] { background-color: %chrome%; }
QFrame[janusBatchCol="true"] { background-color: %surface%; border: 1px solid %hairline%; border-radius: 10px; }
QFrame[janusBatchCol="true"] QLabel { background: transparent; }
QFrame[janusBatchCol="true"] QTreeWidget, QFrame[janusBatchCol="true"] QListWidget { background: transparent; border: none; }
QFrame[janusBatchStep="on"], QFrame[janusBatchStep="off"] { background-color: %surface%; border: 1px solid %hairline%; border-radius: 8px; }
QFrame[janusBatchStep="off"] QLabel { color: %text-faint%; }
QFrame[janusBatchStep="missing"] { background-color: %surface%; border: 1px solid %warning%; border-radius: 8px; }
QFrame[janusBatchStep="missing"] QLabel { color: %text-faint%; }
QFrame[janusBatchStep="missing"] QLabel[janusTone="warning"] { color: %warning%; }
QLabel[janusRole="batchStepIcon"] { background-color: %accent-soft%; border-radius: 7px; }
QPushButton[janusDashed="true"] {
    background: transparent; border: 1px dashed %hairline-strong%; border-radius: 6px;
    min-height: 30px; padding: 0px 12px; color: %accent-ink%; font-size: %font-size-sm%;
}
QPushButton[janusDashed="true"]:hover { border-color: %accent-ring%; background-color: %accent-soft%; }
QFrame[janusKpi="ok"] { background-color: %success-soft%; border: none; border-radius: 8px; }
QFrame[janusKpi="skip"] { background-color: %warning-soft%; border: none; border-radius: 8px; }
QFrame[janusKpi="fail"] { background-color: %danger-soft%; border: none; border-radius: 8px; }
QFrame[janusKpi="ok"] QLabel[janusRole="kpiValue"] { color: %success%; font-weight: 700; }
QFrame[janusKpi="skip"] QLabel[janusRole="kpiValue"] { color: %warning%; font-weight: 700; }
QFrame[janusKpi="fail"] QLabel[janusRole="kpiValue"] { color: %danger%; font-weight: 700; }
QFrame[janusSourceBar="true"] { background-color: %accent-soft%; border: none; border-bottom: 1px solid %accent-ring%; }
QFrame[janusSourceBar="true"] QLabel { background: transparent; }
QLineEdit[janusInvalid="true"] { border: 1px solid %danger%; }
)");
}

void appendSettingsAndHubQss(QString& qss) {
    // B10 设置:组是细边圆角卡(组名小字 muted),组间留白;页标题;搜索框读数;
    // 搜索命中行铺底;「也在其他页」虚线跳转卡;无结果态标题。
    qss += QStringLiteral(R"(
QFrame[janusSettingsCard="true"] { background: transparent; border: 1px solid %hairline%; border-radius: 10px; }
QLabel[janusRole="groupTitle"][janusSettingsGroupTitle="true"] { color: %text-muted%; font-size: %font-size-sm%; font-weight: 600; }
QLabel[janusRole="groupDesc"] { font-size: %font-size-xs%; }
QFrame[janusHairline="true"][janusGroupGap="true"] { background: transparent; }
QWidget[janusSettingsRow="true"] { background: transparent; }
QWidget[janusSettingsRow="true"][janusRowHit="true"] { background-color: %accent-soft%; border-radius: 9px; }
QWidget[janusSettingsRow="true"][janusRowChanged="true"] { background-color: %accent-soft%; border-radius: 9px; }
QLabel[janusRole="rowBadge"] { color: %success%; border: 1px solid %success%; border-radius: 4px; padding: 0px 5px; font-size: %font-size-xs%; background: transparent; }
QLabel[janusRole="pageTitle"] { font-size: %font-size-xl%; font-weight: 600; background: transparent; }
QLabel[janusRole="searchHint"] {
    color: %text-faint%; background: transparent; font-size: %font-size-xs%;
    font-family: %mono-font%;
}
QPushButton[janusJumpRow="true"] {
    background: transparent; border: 1px dashed %hairline-strong%; border-radius: 10px; text-align: left; padding: 0px;
}
QPushButton[janusJumpRow="true"]:hover { background-color: %hover-wash%; }
QPushButton[janusJumpRow="true"] QLabel { background: transparent; }
QLabel[janusRole="jumpGo"] { color: %accent-ink%; font-weight: 600; font-size: %font-size-sm%; }
QLabel[janusRole="emptyTitle"] { font-size: %font-size-md%; font-weight: 600; background: transparent; }
QLabel[janusRole="updateStatus"] { background: transparent; font-weight: 600; }
QLabel[janusRole="updateStatus"][janusTone="accent"] { color: %accent-ink%; }
QLabel[janusRole="updateStatus"][janusTone="success"] { color: %success%; }
QLabel[janusRole="updateStatus"][janusTone="danger"] { color: %danger%; }
QFrame[janusUpdateCard="true"] { background-color: %accent-soft%; border: 1px solid %accent-ring%; border-radius: 10px; }
QFrame[janusUpdateCard="true"] QLabel { background: transparent; }
QLabel[janusRole="updateCardTitle"] { font-size: %font-size-md%; font-weight: 600; }
QPushButton[janusPrimary="true"] {
    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-fill-top%, stop:0.55 %accent%, stop:1 %accent-fill-bottom%);
    color: %text-on-accent%; border-color: %accent-line%; font-weight: 600;
}
QPushButton[janusPrimary="true"]:hover {
    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-hover-top%, stop:0.55 %accent-hover%, stop:1 %accent-hover-bottom%);
}
QPushButton[janusPrimary="true"]:pressed { background-color: %accent-press%; }
QLabel[janusRole="kbd"] {
    color: %text-muted%; background: transparent; border: 1px solid %hairline-strong%; border-bottom-width: 2px;
    border-radius: 5px; padding: 1px 7px; font-size: %font-size-xs%;
    font-family: %mono-font%;
}
QLabel[janusRole="gestureArrow"] {
    color: %accent-ink%; background-color: %surface-sunken%; border: 1px solid %hairline%;
    border-radius: 6px; font-weight: 700;
}
QWidget[janusGestureCell="l"] { border-top: 1px solid %hairline%; border-right: 1px solid %hairline%; }
QWidget[janusGestureCell="r"] { border-top: 1px solid %hairline%; }
QWidget[janusGestureCell="lt"] { border-right: 1px solid %hairline%; }
QLabel[janusRole="noteAccent"] { background: transparent; }
QLabel[janusRole="noteAccent"][janusTone="warning"] { color: %warning%; }
QLabel[janusRole="noteAccent"][janusTone="danger"] { color: %danger%; }
QToolButton[janusNoteAction="true"] { background: transparent; border: none; color: %accent-ink%; font-weight: 600; padding: 2px 4px; }
QToolButton[janusNoteAction="true"]:hover { color: %text%; }
QToolButton[janusFilterChip="true"] {
    background: transparent; border: 1px solid transparent; border-radius: 5px; padding: 3px 10px; color: %text-muted%;
}
QToolButton[janusFilterChip="true"]:hover { background-color: %hover-wash%; }
QToolButton[janusFilterChip="true"]:checked { background-color: %surface%; border-color: %hairline-strong%; color: %text%; font-weight: 600; }
QFrame[janusWarnBanner="true"] { background-color: %warning-soft%; border: 1px solid %warning%; border-radius: 8px; }
QFrame[janusWarnBanner="true"] QLabel { background: transparent; }
QLabel[janusRole="faint"] { color: %text-faint%; background: transparent; }
)");

    // B11 插件中心:顶栏 / 底栏细线、左栏 sunken、详情抽屉、状态说明框与状态胶囊。
    qss += QStringLiteral(R"(
QFrame[janusHubBar="top"] { background-color: %surface%; border: none; border-bottom: 1px solid %hairline%; }
QFrame[janusHubBar="foot"] { background-color: %surface%; border: none; border-top: 1px solid %hairline%; }
QFrame[janusHubBar="top"] QLabel, QFrame[janusHubBar="foot"] QLabel { background: transparent; }
QListWidget[janusHubNav="true"] { background-color: %surface-sunken%; border: none; border-right: 1px solid %hairline%; padding: 10px 8px; outline: none; }
QTreeWidget[janusHubList="true"] { background: transparent; border: none; outline: none; }
QTreeWidget[janusHubList="true"] QHeaderView::section {
    background: transparent; border: none; color: %text-faint%; font-size: %font-size-xs%; font-weight: 600; padding: 6px 4px;
}
QWidget[janusHubDrawer="true"] { background-color: %surface%; border-left: 1px solid %hairline%; }
QWidget[janusHubDrawer="true"] QLabel { background: transparent; }
QLabel[janusRole="hubDrawerName"] { font-size: %font-size-md%; font-weight: 600; }
QLabel[janusRole="hubDrawerVersion"], QLabel[janusRole="hubKvMono"] {
    color: %text-faint%; font-size: %font-size-xs%; font-family: %mono-font%;
}
QLabel[janusRole="hubIconTile"] { background-color: %surface-sunken%; border: 1px solid %hairline%; border-radius: 10px; }
QLabel[janusRole="hubPill"] { border-radius: 10px; padding: 1px 9px; font-size: %font-size-xs%; font-weight: 600; }
QLabel[janusRole="hubPill"][janusTone="on"] { color: %success%; background-color: %success-soft%; }
QLabel[janusRole="hubPill"][janusTone="off"] { color: %text-muted%; background-color: %surface-sunken%; border: 1px solid %hairline%; }
QLabel[janusRole="hubPill"][janusTone="fail"] { color: %danger%; background-color: %danger-soft%; }
QLabel[janusRole="hubPill"][janusTone="restart"] { color: %warning%; background-color: %warning-soft%; }
QLabel[janusRole="hubPill"][janusTone="missing"] { color: %warning%; background: transparent; border: 1px solid %warning%; }
QFrame[janusHubMsg] { border-radius: 8px; background-color: %surface-sunken%; border: 1px solid %hairline%; }
QFrame[janusHubMsg="fail"] { background-color: %danger-soft%; border: 1px solid %danger%; }
QFrame[janusHubMsg="restart"], QFrame[janusHubMsg="missing"] { background-color: %warning-soft%; border: 1px solid %warning%; }
QFrame[janusHubMsg] QLabel { background: transparent; }
QFrame[janusMarketBanner] { border-radius: 10px; background-color: %surface-sunken%; border: 1px solid %hairline%; }
QFrame[janusMarketBanner="ok"] { background-color: %success-soft%; border: 1px solid transparent; }
QFrame[janusMarketBanner="warn"] { background-color: %warning-soft%; border: 1px solid %warning%; }
QFrame[janusMarketBanner] QLabel { background: transparent; }
QLabel[janusRole="marketBannerTitle"] { font-weight: 600; }
QLabel[janusRole="marketWarn"] {
    background-color: %warning-soft%; border: 1px solid %warning%; border-radius: 8px; padding: 8px 12px; color: %text%;
}
QLabel[janusRole="marketEmpty"] { color: %text-muted%; font-size: %font-size-md%; padding: 24px 12px; background: transparent; }
QFrame[janusLaunchHint="true"] { background-color: %surface-raised%; border: 1px solid %hairline%; border-radius: 10px; }
QFrame[janusLaunchHint="true"] QLabel { background: transparent; }
QLabel#launchModeHintTile { background-color: %accent-soft%; border-radius: 8px; }
QLabel[janusRole="launchHintTitle"] { font-weight: 600; font-size: %font-size-md%; }
QLabel[janusRole="hubTrust"] {
    background-color: %surface-sunken%; border-radius: 8px; padding: 9px 11px; color: %text-muted%; font-size: %font-size-sm%;
}
)");
}

void appendTrayProAndTabsQss(QString& qss) {
    // B11-03 托盘快捷面板:圆角表面与金属头由 TrayFlyoutPanel 自绘,这里只给子件。
    // 面板与子件先整体透底(否则全局 QWidget 铺底盖住自绘圆角),再按角色上色。
    qss += QStringLiteral(R"(
#trayFlyoutPanel, #trayFlyoutPanel QWidget { background: transparent; }
#trayFlyoutPanel QLabel { color: %text%; }
#trayFlyoutPanel QLabel#flyTitle { color: %bar-ink%; font-weight: 600; }
#trayFlyoutPanel QLabel#flyStatusLine { color: %bar-ink2%; font-size: %font-size-xs%; }
#trayFlyoutPanel QToolButton[flyTile="true"] {
    border: 1px solid %hairline%; border-radius: 10px; padding: 8px 4px;
    color: %text%; font-size: %font-size-sm%;
}
#trayFlyoutPanel QToolButton[flyTile="true"]:hover { background: %surface-hover%; }
#trayFlyoutPanel QToolButton[flyTile="true"][flyPrimary="true"] {
    background: %accent-soft%; border-color: %accent-ring%; color: %accent-ink%; font-weight: 600;
}
#trayFlyoutPanel QFrame#flyClipboardCard {
    background: %surface-sunken%; border: 1px solid %hairline%; border-radius: 10px;
}
#trayFlyoutPanel QLabel#flyClipTitle { font-weight: 600; }
#trayFlyoutPanel QToolButton[flyChip="true"] {
    border: 1px solid %hairline-strong%; border-radius: 6px; padding: 3px 10px;
    color: %text%; font-size: %font-size-sm%;
}
#trayFlyoutPanel QToolButton[flyChip="true"]:hover { background: %surface-hover%; }
#trayFlyoutPanel QToolButton[flyChip="true"][flyPrimary="true"] {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %accent-fill-top%, stop:0.55 %accent%, stop:1 %accent-fill-bottom%);
    border-color: %accent-line%; color: %text-on-accent%; font-weight: 600;
}
#trayFlyoutPanel QLabel#flyRecentHeader { color: %text-faint%; font-size: %font-size-xs%; font-weight: 600; }
#trayFlyoutPanel QToolButton[flyRecent="true"] {
    border: none; border-radius: 6px; padding: 0 6px; text-align: left; color: %text%;
    font-size: %font-size-sm%;
    font-family: %mono-font%;
}
#trayFlyoutPanel QToolButton[flyRecent="true"]:hover { background: %hover-wash%; }
#trayFlyoutPanel QLabel[flyRecentWhen="true"] { color: %text-faint%; font-size: %font-size-xs%; }
#trayFlyoutPanel QToolButton[flyFoot="true"] { border: none; padding: 4px 2px; color: %text%; font-size: %font-size-sm%; }
#trayFlyoutPanel QToolButton[flyFoot="true"]:hover { color: %accent-ink%; }
#trayFlyoutPanel QFrame[flyRule="true"] { background: %hairline%; border: none; }
)");

    // B3-T2 专业格式预览条(PSD/PSB 合成预览标识 + EXR 通道与曝光调节)。
    qss += QStringLiteral(R"(
QFrame#proFormatBar { background-color: %overlay-canvas%; border: 1px solid rgba(255,255,255,0.14); border-radius: 15px; }
QFrame#proFormatBar QLabel { background: transparent; color: %overlay-text%; font-size: %font-size-sm%; }
QFrame#proFormatBar QComboBox {
    background-color: rgba(255,255,255,0.10); color: %overlay-text%;
    border: 1px solid rgba(255,255,255,0.18); border-radius: 6px; padding: 2px 8px;
    font-size: %font-size-sm%;
}
QFrame#proFormatBar QPushButton {
    background: transparent; border: 1px solid rgba(255,255,255,0.18); border-radius: 10px;
    padding: 2px 10px; color: %overlay-text%; font-size: %font-size-sm%;
}
QFrame#proFormatBar QPushButton:hover { background-color: rgba(255,255,255,0.14); }
/* Multiline input wrapper: Qt 6.10 windows11 style omits QSS borders on QPlainTextEdit. */
QFrame[janusInputFrame="true"] {
    background-color: %surface-raised%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
    padding: 2px 4px;
}
QFrame[janusInputFrame="true"][janusFocused="true"] { border: 1px solid %accent-ring%; }
QFrame[janusInputFrame="true"]:disabled { background-color: %surface-sunken%; border-color: %hairline%; }
QFrame[janusInputFrame="true"] QPlainTextEdit {
    background: transparent;
    border: none;
    border-radius: 0px;
    padding: 0px;
}
QFrame[janusInputFrame="true"] QPlainTextEdit > QWidget { background: transparent; }
)");

    // F45 multi-tab bar hosted below the daily toolbar (hidden when <= 1 tab).
    qss += QStringLiteral(R"(
QToolBar#viewerTabToolbar {
    background-color: %chrome%;
    border: none;
    border-bottom: 1px solid %hairline%;
    spacing: 0px;
    padding: 0px;
}
QWidget#viewerTabStrip { background: transparent; }
QTabBar#viewerTabBar {
    background: transparent;
    border: none;
}
QTabBar#viewerTabBar::tab {
    background-color: transparent;
    color: %text-muted%;
    border: 1px solid transparent;
    border-bottom: none;
    border-top-left-radius: 7px;
    border-top-right-radius: 7px;
    padding: 5px 10px 5px 12px;
    margin-right: 2px;
    min-width: 84px;
    max-width: 210px;
    font-size: %font-size-sm%;
}
QTabBar#viewerTabBar::tab:hover:!selected {
    background-color: %hover-wash%;
    color: %text%;
}
QTabBar#viewerTabBar::tab:selected {
    background-color: %surface-raised%;
    color: %accent-ink%;
    border-color: %hairline%;
    font-weight: 600;
}
QTabBar#viewerTabBar::scroller { width: 22px; }
QTabBar#viewerTabBar QToolButton {
    background-color: %chrome%;
    border: 1px solid %hairline%;
    border-radius: 4px;
    color: %text%;
}
QTabBar#viewerTabBar QToolButton:hover { background-color: %surface-hover%; }
QToolButton#tabBarAddButton {
    background: transparent;
    border: none;
    border-radius: 6px;
    padding: 4px;
}
QToolButton#tabBarAddButton:hover { background-color: %hover-wash%; }
QToolButton#tabBarAddButton:pressed { background-color: %press-wash%; }
)");
}

}  // namespace

QString generateStyleSheet(ThemeMode mode, ThemeAccent accent) {
    // 兼容转发:保住旧双参导出符号(外部插件 ABI),字号取 100% 基准。
    return generateStyleSheet(mode, accent, 100);
}

QString generateStyleSheet(ThemeMode mode, ThemeAccent accent,
                           int fontScalePercent) {
    const QHash<QString, QString> tokens =
        buildStyleTokens(mode, accent, fontScalePercent);
    QString qss;
    qss.reserve(52 * 1024);
    appendBaseAndChromeQss(qss);
    appendInputsAndSegmentsQss(qss);
    appendFindBarQss(qss);
    appendCanvasAndQuickBarQss(qss);
    appendNavAndSettingsFormQss(qss);
    appendFormControlsAndDockQss(qss);
    appendDockAndHistoryQss(qss);
    appendPrimaryAndTaskCardQss(qss);
    appendEditAndAiStageQss(qss);
    appendReaderAndOutputQss(qss);
    appendBatchDialogQss(qss);
    appendSettingsAndHubQss(qss);
    appendTrayProAndTabsQss(qss);
    applyStyleTokens(qss, tokens);
    return qss;
}

QPalette buildPalette(ThemeMode mode, ThemeAccent accent) {
    const AccentSet acc = accentTokens(accent);
    const QColor accentBase = tokenColor(acc.base, mode);
    QPalette p;
    p.setColor(QPalette::Window,          tokenColor(ThemeToken::Surface, mode));
    p.setColor(QPalette::WindowText,      tokenColor(ThemeToken::Text, mode));
    p.setColor(QPalette::Base,            tokenColor(ThemeToken::SurfaceRaised, mode));
    p.setColor(QPalette::AlternateBase,   tokenColor(ThemeToken::SurfaceSunken, mode));
    p.setColor(QPalette::Text,            tokenColor(ThemeToken::Text, mode));
    p.setColor(QPalette::Button,          tokenColor(ThemeToken::SurfaceRaised, mode));
    p.setColor(QPalette::ButtonText,      tokenColor(ThemeToken::Text, mode));
    p.setColor(QPalette::ToolTipBase,     tokenColor(ThemeToken::SurfaceRaised, mode));
    p.setColor(QPalette::ToolTipText,     tokenColor(ThemeToken::Text, mode));
    p.setColor(QPalette::PlaceholderText, tokenColor(ThemeToken::TextFaint, mode));
    // Highlight = 强调填充(选区/开关轨道等实底),其上字 HighlightedText;
    // 强调色的字、图标、链接走 Link(accent.ink),焦点环/选中描边走 Accent
    // (accent.ring)——绿白的青填充当字只有 1.5:1(简报 §2.7「禁用」)。
    p.setColor(QPalette::Highlight,       accentBase);
    p.setColor(QPalette::HighlightedText, tokenColor(ThemeToken::TextOnAccent, mode));
    p.setColor(QPalette::Link,            chromeColor(ChromeToken::AccentInk, mode));
    p.setColor(QPalette::LinkVisited,     chromeColor(ChromeToken::AccentInk, mode));
    p.setColor(QPalette::Accent,          chromeColor(ChromeToken::AccentRing, mode));

    const QColor faint = tokenColor(ThemeToken::TextFaint, mode);
    p.setColor(QPalette::Disabled, QPalette::WindowText, faint);
    p.setColor(QPalette::Disabled, QPalette::Text, faint);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, faint);
    return p;
}

}  // namespace janus::uikit
