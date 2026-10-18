#include "janus/core/ThemeStyleSheet.h"
#include "janus/core/ThemeTokens.h"

#include <QHash>

namespace janus::core {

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

}  // namespace

QString generateStyleSheet(ThemeMode mode, ThemeAccent accent) {
    // 兼容转发:保住旧双参导出符号(外部插件 ABI),字号取 100% 基准。
    return generateStyleSheet(mode, accent, 100);
}

QString generateStyleSheet(ThemeMode mode, ThemeAccent accent,
                           int fontScalePercent) {
    const AccentSet acc = accentTokens(accent);
    const QColor accentBase = tokenColor(acc.base, mode);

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
    v["accent-line"]    = css(tokenColor(acc.line, mode));
    // 片3c 品牌锚点:双色恒定语义(不随当前强调族),随明暗取对应亮度。
    v["brand-cyan"]     = css(tokenColor(ThemeToken::AccentCyan, mode));
    v["brand-magenta"]  = css(tokenColor(ThemeToken::AccentMagenta, mode));
    v["danger"]         = css(tokenColor(ThemeToken::Danger, mode));
    // 片5 警示条(设计 .assoc-note):Warning 令牌弱化底/描边(保 alpha)。
    {
        QColor warnSoft = tokenColor(ThemeToken::Warning, mode);
        warnSoft.setAlphaF(0.10);
        QColor warnLine = tokenColor(ThemeToken::Warning, mode);
        warnLine.setAlphaF(0.28);
        v["warning-soft"] = css(warnSoft);
        v["warning-line"] = css(warnLine);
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
    // Baseline app-chrome stylesheet. %marker% tokens are replaced below.
    QString qss = QStringLiteral(R"(
QWidget {
    background-color: %surface%;
    color: %text%;
    font-family: "Space Grotesk", "Microsoft YaHei", "Segoe UI", system-ui, sans-serif;
    font-size: %font-size%;
}
QMainWindow, QDialog { background-color: %surface%; }
QToolTip {
    background-color: %surface-raised%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    padding: 4px 8px;
}
/* 金属渐变顶栏(app.html 改版):105° 黑→白渐变,左深右浅。设计稿即字面量
   (非令牌)且定义在主题块外 → 跨明暗模式恒定。46px 高的横条上 105° 的纵向
   分量可忽略,取横向近似;顶部白高光叠层与 inset 上白/下黑描边 QSS 无法表达,
   略去。前景分区:左深区(品牌/菜单项)白;右浅区(qbar/窗控)深,见下。 */
QMenuBar { padding: 5px 0px; background-color: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #060709, stop:0.32 #1b1d22, stop:0.42 #82868e, stop:0.5 #c6c9ce, stop:1 #ffffff); border-bottom: 1px solid %hairline%; color: #ffffff; }
QMenuBar::item { background: transparent; padding: 4px 10px; color: #ffffff; }
QMenuBar::item:selected { background-color: rgba(255, 255, 255, 0.20); color: #ffffff; }
QMenuBar::item:pressed { background-color: rgba(255, 255, 255, 0.30); color: #ffffff; }
/* 渐变底下角部件(品牌标/右簇/qbar/窗控)透底:QWidget 基底 surface 色
   否则会刷出矩形色块盖住渐变。 */
#brandBadge, #brandBadge QLabel, #menuRightCluster, #quickBar, #windowControls { background: transparent; }
QMenu { background-color: %surface-raised%; border: 1px solid %hairline-strong%; padding: 4px; }
QMenu::item { padding: 5px 24px 5px 12px; border-radius: 6px; }
QMenu::item:selected { background-color: %accent%; color: %text-on-accent%; }
QMenu::separator { height: 1px; background: %hairline%; margin: 4px 8px; }
/* 状态栏(S-MAIN,新稿 app.css .statusbar):surface 底(曾误用 sunken)+
   hairline 顶线,muted 小字。复核修正(中4):xs 字号须落到常驻 QLabel 段
   (否则被全局 QWidget 基准字号压住,临时消息与常驻段字号分裂、栏高被大
   标签撑起);#sbMono 等宽族同因被全局族名覆盖,以 id 选择器保住(等宽
   数字即表格数字,tabular-nums 随之达成)。 */
QStatusBar { background-color: %surface%; color: %text-muted%; border-top: 1px solid %hairline%; font-size: %font-size-xs%; }
QStatusBar QLabel { background: transparent; color: %text-muted%; font-size: %font-size-xs%; }
QStatusBar QLabel#sbMono { font-family: "JetBrains Mono", "Cascadia Mono", "Consolas", monospace; }
QStatusBar::item { border: none; }
QPushButton {
    background-color: %surface-raised%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
    padding: 5px 14px;
}
QPushButton:hover { background-color: %surface-hover%; border-color: %accent-line%; }
QPushButton:pressed { background-color: %surface-active%; }
QPushButton:default { background-color: %accent%; color: %text-on-accent%; border-color: %accent%; }
QPushButton:default:hover { background-color: %accent-hover%; }
QPushButton:default:pressed { background-color: %accent-press%; }
QPushButton:disabled { color: %text-faint%; border-color: %hairline%; }
QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QTextEdit {
    background-color: %surface-raised%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
    padding: 4px 8px;
    selection-background-color: %accent%;
    selection-color: %text-on-accent%;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border: 1px solid %accent%; }
QComboBox::drop-down { border: none; width: 18px; }
QComboBox QAbstractItemView {
    background-color: %surface-raised%;
    border: 1px solid %hairline-strong%;
    selection-background-color: %accent%;
    selection-color: %text-on-accent%;
}
QListView, QTreeView, QTableView {
    background-color: %surface%;
    border: 1px solid %hairline%;
    outline: none;
}
QListView::item:hover, QTreeView::item:hover { background-color: %surface-hover%; }
QListView::item:selected, QTreeView::item:selected {
    background-color: %accent%;
    color: %text-on-accent%;
}
QDockWidget { titlebar-close-icon: none; }
QDockWidget::title {
    background-color: %surface-sunken%;
    padding: 5px 8px;
    border-bottom: 1px solid %hairline%;
}
QScrollBar:vertical { background: transparent; width: 12px; margin: 0; }
QScrollBar::handle:vertical { background: %hairline-strong%; border-radius: 5px; min-height: 28px; }
QScrollBar::handle:vertical:hover { background: %accent-line%; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 0; }
QScrollBar::handle:horizontal { background: %hairline-strong%; border-radius: 5px; min-width: 28px; }
QScrollBar::handle:horizontal:hover { background: %accent-line%; }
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
    background: %accent%; color: %text-on-accent%; border-color: %accent%;
}
QPushButton[janusSegment="true"]:disabled { color: %text-faint%; background: transparent; }
QPushButton[janusSegmentPos="first"] { border-top-left-radius: 6px; border-bottom-left-radius: 6px; }
QPushButton[janusSegmentPos="last"]  { border-top-right-radius: 6px; border-bottom-right-radius: 6px; }
QPushButton[janusSegmentPos="mid"]   { border-left: none; border-right: none; }
QPushButton[janusSegmentPos="only"]  { border-radius: 6px; }   /* 单段:两侧皆圆角 */
)");
    // Keep each literal below MSVC's string-literal size limit.
    qss += QStringLiteral(R"(
/* 紧凑图标按钮(对齐设计稿 .iconbtn):qbar 动作键 + 步进器 −/+。 */
QToolButton[janusQuickBtn="true"], QPushButton[janusQuickBtn="true"] {
    background: transparent; color: %text-muted%;
    border: none; border-radius: 6px; padding: 4px 7px;
}
QToolButton[janusQuickBtn="true"]:hover,   QPushButton[janusQuickBtn="true"]:hover   { background: %surface-hover%;  color: %text%; }
QToolButton[janusQuickBtn="true"]:pressed, QPushButton[janusQuickBtn="true"]:pressed { background: %surface-active%; color: %text%; }
QToolButton[janusQuickBtn="true"]:disabled, QPushButton[janusQuickBtn="true"]:disabled { color: %text-faint%; }
/* Daily viewing has its own toolbar row; use the current light/dark surface. */
QToolBar#quickBar { background: %surface%; border: none; border-bottom: 1px solid %hairline%; padding: 4px; spacing: 3px; }
#quickBar QToolButton { color: %text%; }
#quickBar QToolButton:focus { border: 1px solid %accent%; }
#quickBar QToolButton#qbEdit {
    background: %accent%; color: %text-on-accent%;
    font-weight: 600; padding: 4px 18px 4px 10px; border-radius: 6px;
}
#quickBar QToolButton#qbEdit:hover { background: %accent-hover%; }
#quickBar QToolButton#qbEdit:pressed, #quickBar QToolButton#qbEdit:open { background: %accent-press%; }
#quickBar QToolButton#qbEdit:disabled { background: %surface-active%; color: %text-faint%; }
/* 细分隔线:qbar 在右浅区用黑 25%(.menubar .qsep);状态栏仍 hairline。 */
QFrame#qbSep { background-color: rgba(0, 0, 0, 0.25); border: none; margin: 7px 0; }
QFrame#sbSep { background-color: %hairline%; border: none; margin: 5px 0; }
/* 自绘窗口控制(.menubar .winbtn):右浅区悬停半透明黑;关闭键悬停 Danger 红。 */
QToolButton[janusWinBtn="true"] { background: transparent; border: none; border-radius: 0; }
QToolButton[janusWinBtn="true"]:hover { background: rgba(0, 0, 0, 0.10); }
QToolButton[janusWinClose="true"]:hover { background: %danger%; }
/* 导航纵栏(设置窗等浮层对话框,设计 .pf-nav):sunken 底、右缘 hairline;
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
QListWidget[janusNavRail="true"]::item:selected { background-color: %accent-soft%; color: %accent%; }
/* 幽灵按钮(设计 .btn.ghost):透明无边,悬停浮起。 */
QPushButton[janusGhostBtn="true"] { background: transparent; border: none; color: %text-muted%; }
QPushButton[janusGhostBtn="true"]:hover { background-color: %surface-hover%; color: %text%; }
QPushButton[janusGhostBtn="true"]:pressed { background-color: %surface-active%; }
/* 设置窗底栏(设计 .pf-foot):上缘 hairline 分界(QFrame 才吃 QSS 盒模型)。 */
#settingsFoot { border-top: 1px solid %hairline%; }
/* 行式设置分组(设计 .sgroup/.srow):组头强调色小字、行主文/描述分级字号,
   hairline 通用分隔条,设置页滚动区免边框。 */
QLabel[janusRole="groupTitle"] { color: %accent%; font-size: %font-size-2xs%; font-weight: 600; background: transparent; }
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
QLineEdit#settingsSearch:focus { border: 1px solid %accent%; }
/* 联动锁钮(设计 .mlock):sunken 小方钮,锁定态 accent-soft。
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
/* 品牌强调色锚点芯片(设计 .accent-anchor .aa):raised 圆角卡 + 双色块。 */
QFrame[janusChip="true"] {
    background-color: %surface-raised%;
    border: 1px solid %hairline%;
    border-radius: 6px;
}
QFrame[janusChip="true"] QLabel { background: transparent; }
/* 色块选择器带芯片祖先提特异度(Codex 复核):上面的透明标签规则是
   (0,1,2),裸 QLabel[janusSwatch] 只有 (0,1,1) 会被压成透明。 */
QFrame[janusChip="true"] QLabel[janusSwatch="cyan"] { background-color: %brand-cyan%; border-radius: 4px; }
QFrame[janusChip="true"] QLabel[janusSwatch="magenta"] { background-color: %brand-magenta%; border-radius: 4px; }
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
    font-family: "JetBrains Mono", "Cascadia Mono", "Consolas", monospace;
}
/* 滑杆/步进数值标签(设计 .sslider .val):等宽字体防跳动。 */
QLabel[janusRole="monoValue"] {
    font-family: "JetBrains Mono", "Cascadia Mono", "Consolas", monospace;
    background: transparent;
}
/* 坞控制条(S-MAIN,新稿 app.css .dock-controls):行底 hairline 分线,
   领字 text-xs faint;迷你选择器 .minisel(raised 圆角壳)与降序勾选
   .check(方框,选中 accent 实底白✓)。 */
QWidget[janusDockControls="true"] {
    background-color: %surface%;
    border-bottom: 1px solid %hairline%;
}
QLabel[janusRole="dockLabel"] {
    background: transparent;
    color: %text-faint%;
    font-size: %font-size-xs%;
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
    border-color: %accent%;
    /* 复核修正(中1):QSS image: 不解码 data URI(按文件名走 QIcon,全 DPR
       出空图)——改 Qt 资源 SVG,icon engine 按逻辑尺寸与 DPR 栅格化。 */
    image: url(:/janus/dock-check.svg);
}
/* 复核修正(中5):minisel 属性段与 :focus 同特异度、书写在后会盖掉全局
   focus 描边——补属性+伪类(更高特异度)的键盘焦点反馈。 */
QComboBox[janusMiniSel="true"]:focus, QLineEdit[janusMiniSel="true"]:focus,
QToolButton[janusMiniSel="true"]:focus {
    border-color: %accent%;
}
)");

    for (auto it = v.cbegin(); it != v.cend(); ++it)
        qss.replace(QStringLiteral("%") + it.key() + QStringLiteral("%"), it.value());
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
    p.setColor(QPalette::Highlight,       accentBase);
    p.setColor(QPalette::HighlightedText, tokenColor(ThemeToken::TextOnAccent, mode));
    p.setColor(QPalette::Link,            accentBase);
    p.setColor(QPalette::LinkVisited,     tokenColor(acc.press, mode));

    const QColor faint = tokenColor(ThemeToken::TextFaint, mode);
    p.setColor(QPalette::Disabled, QPalette::WindowText, faint);
    p.setColor(QPalette::Disabled, QPalette::Text, faint);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, faint);
    return p;
}

}  // namespace janus::core
