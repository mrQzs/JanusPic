#include <QCoreApplication>
#include "MagnifierPanel.h"
#include "SegmentedControl.h"
#include "janus/core/OklchColor.h"
#include <QAbstractButton>
#include <QEnterEvent>
#include <QGuiApplication>
#include <QHideEvent>
#include <QStyleHints>
#include <QFont>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPen>
#include <QResizeEvent>
#include <QWheelEvent>
#include <algorithm>

namespace janus::ui {

namespace {

// 画布浮层深底(B3-03:rgba(18,20,23,.92),不随浅深主题翻转)。
QColor hudGlass()    { return QColor(0x12, 0x14, 0x17, 235); }
QColor hudHairline() { return QColor(255, 255, 255, 36); }    // 发丝 14%
QColor hudText()     { return QColor(0xF2, 0xF2, 0xF4); }
QColor hudMuted()    { return QColor(0xA9, 0xAC, 0xB5); }

// 头部栏图标钮:自绘设计稿 stroke 路径(24 单位坐标系,round cap/join)。
// 不走 IconRepository——免给 11 个直接编译本源的测试目标扩链 Qt6::Svg。
class PanelIconButton final : public QAbstractButton {
public:
    enum class Glyph { Pin, Dock, Close, Grid, LetterP, LetterG };
    PanelIconButton(Glyph g, QWidget* parent)
        : QAbstractButton(parent), m_g(g) {
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
    }
    void setAccent(const QColor& accent, const QColor& ink) { m_accent = accent; m_ink = ink; update(); }
    void setCorner(int corner) { m_corner = corner; update(); }

protected:
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool active = isChecked();
        const bool hover = underMouse();
        if (active || hover) {
            // B3-03:开着的 P / G 是浮层强调色实心底 + 深色字;悬停白 12%。
            const QColor bg = active ? m_accent : QColor(255, 255, 255, 31);
            QPainterPath r;
            r.addRoundedRect(rect(), std::max(3, height() / 5),
                             std::max(3, height() / 5));
            p.fillPath(r, bg);
        }
        const QColor fg = active ? m_ink : hudText();
        if (m_g == Glyph::LetterP || m_g == Glyph::LetterG) {
            QFont mono = font();
            mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas")});
            mono.setWeight(QFont::DemiBold);
            mono.setPixelSize(std::max(9, qRound(height() * 0.5)));
            p.setFont(mono);
            p.setPen(fg);
            p.drawText(rect(), Qt::AlignCenter,
                       m_g == Glyph::LetterP ? QStringLiteral("P") : QStringLiteral("G"));
            return;
        }
        // 24 单位图标空间等比缩放到按钮内接方(留 21% 边距)。
        const qreal iconPx = height() * 0.58;
        const qreal scale = iconPx / 24.0;
        p.save();
        p.translate((width() - iconPx) / 2.0, (height() - iconPx) / 2.0);
        p.scale(scale, scale);
        p.setPen(QPen(fg, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        QPainterPath path;
        switch (m_g) {
            case Glyph::Pin:
                path.moveTo(9.5, 3.5);
                path.lineTo(14.5, 3.5);
                path.lineTo(13.7, 8.1);
                path.lineTo(16.5, 10.9);
                path.lineTo(15.9, 12.2);
                path.lineTo(8.1, 12.2);
                path.lineTo(7.5, 10.9);
                path.lineTo(10.3, 8.1);
                path.closeSubpath();
                path.moveTo(12.0, 12.9);
                path.lineTo(12.0, 20.5);
                break;
            case Glyph::Dock: {
                // 实心小方块画在当前停靠角(0 右上 / 1 右下 / 2 左下 / 3 左上)。
                path.addRoundedRect(QRectF(3.5, 3.5, 17, 17), 2, 2);
                const bool left = m_corner == 2 || m_corner == 3;
                const bool top = m_corner == 0 || m_corner == 3;
                QPainterPath solid;
                solid.addRoundedRect(QRectF(left ? 5.5 : 12.5, top ? 5.5 : 12.5, 6, 6), 1, 1);
                p.fillPath(solid, fg);
                break;
            }
            case Glyph::Close:
                path.moveTo(6, 6);
                path.lineTo(18, 18);
                path.moveTo(18, 6);
                path.lineTo(6, 18);
                break;
            case Glyph::LetterP:
            case Glyph::LetterG:
                break;
            case Glyph::Grid:
                path.addRoundedRect(QRectF(3.5, 3.5, 17, 17), 1.5, 1.5);
                path.moveTo(9.2, 3.5);
                path.lineTo(9.2, 20.5);
                path.moveTo(14.8, 3.5);
                path.lineTo(14.8, 20.5);
                path.moveTo(3.5, 9.2);
                path.lineTo(20.5, 9.2);
                path.moveTo(3.5, 14.8);
                path.lineTo(20.5, 14.8);
                break;
        }
        p.drawPath(path);
        p.restore();
    }

private:
    Glyph m_g;
    QColor m_accent{0x52, 0xE4, 0xFC};
    QColor m_ink{0x06, 0x22, 0x2B};
    int m_corner = 0;
};

}  // namespace

MagnifierPanel::MagnifierPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("magnifierPanel"));   // 宿主经 objectName 观察显隐
    // F04 片1:撤销整幅穿透——头部栏可点;loupe 区经事件转发保悬停追踪不断。
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::NoFocus);
    setMouseTracking(true);                  // 无按键悬停也须收到并转发

    m_pinBtn = new PanelIconButton(PanelIconButton::Glyph::LetterP, this);
    m_pinBtn->setObjectName(QStringLiteral("magPin"));
    m_pinBtn->setCheckable(true);
    m_pinBtn->setToolTip(qtTrId("固定取样点 (P)"));
    m_pinBtn->setAccessibleName(qtTrId("固定取样点"));
    connect(m_pinBtn, &QAbstractButton::toggled, this,
            [this](bool on) { setPinned(on); });

    m_dockBtn = new PanelIconButton(PanelIconButton::Glyph::Dock, this);
    m_dockBtn->setObjectName(QStringLiteral("magDock"));
    m_dockBtn->setToolTip(qtTrId("切换停靠角"));
    m_dockBtn->setAccessibleName(qtTrId("切换停靠角"));
    connect(m_dockBtn, &QAbstractButton::clicked, this,
            &MagnifierPanel::dockCycleRequested);   // 片3:定位归宿主

    m_closeBtn = new PanelIconButton(PanelIconButton::Glyph::Close, this);
    m_closeBtn->setObjectName(QStringLiteral("magClose"));
    m_closeBtn->setToolTip(qtTrId("关闭面板"));
    m_closeBtn->setAccessibleName(qtTrId("关闭面板"));
    connect(m_closeBtn, &QAbstractButton::clicked, this,
            &MagnifierPanel::closeRequested);
    // B3-03 头部只有 倍率 / P / G / 停靠;关面板走 视图 ▸ 画中画放大 (Ctrl+M)。
    // 钮保留(程序触发 / 读屏),界面上不显示。
    m_closeBtn->hide();

    // F04 片2:像素网格开关(读数行右侧,比头部钮大一号,设计 #gridBtn)。
    m_gridBtn = new PanelIconButton(PanelIconButton::Glyph::LetterG, this);
    m_gridBtn->setObjectName(QStringLiteral("magGrid"));
    m_gridBtn->setCheckable(true);
    m_gridBtn->setChecked(m_gridOn);
    m_gridBtn->setToolTip(qtTrId("像素网格 (G)"));
    m_gridBtn->setAccessibleName(qtTrId("像素网格"));
    connect(m_gridBtn, &QAbstractButton::toggled, this,
            [this](bool on) { setPixelGridEnabled(on); });

    // F04 片3:倍率分段 2×/4×/8×(设计 #zoomSeg,默认 4×)。HUD 深底域
    // 不吃应用浅色主题——容器级 QSS 覆写(级联胜全局,照 F18 playbar)。
    m_zoomSeg = new SegmentedControl(this);
    m_zoomSeg->setObjectName(QStringLiteral("magZoomSeg"));
    m_zoomSeg->setSegments({QStringLiteral("2×"), QStringLiteral("4×"),
                            QStringLiteral("8×")});
    m_zoomSeg->setCurrentIndex(1);
    m_zoomSeg->setAccessibleName(qtTrId("倍率"));
    setAccent(m_accent, m_accentInk);   // 倍率分段样式(选中 = 浮层强调色)
    connect(m_zoomSeg, &SegmentedControl::currentIndexChanged, this,
            [this](int idx) {
                if (idx >= 0 && idx <= 2) setZoom(2 << idx);
            });

    relayout();
}

void MagnifierPanel::relayout() {
    // B3-03:32 头 + 232×176 采样窗(4:3,两侧 8)+ 30 底行,按字高等比派生(1080p/4K 自适应)。
    const int fh = fontMetrics().height();
    const int margin = std::max(6, qRound(fh * 0.47));
    const int loupeW = std::max(180, qRound(fh * 13.6));
    const int loupeH = qRound(loupeW * 0.76);
    m_headerH = std::max(26, qRound(fh * 1.9));
    const int footerH = std::max(24, qRound(fh * 1.75));
    resize(QSize(loupeW + 2 * margin, m_headerH + loupeH + footerH));
    // 隐藏状态 resize 不派发 resizeEvent(Qt 推迟到 show)——几何就地重算,
    // 未 show 前 loupeRect/转发分界即有效(宿主/测试都依赖)。
    computeGeometry();
}

void MagnifierPanel::resizeEvent(QResizeEvent*) { computeGeometry(); }

void MagnifierPanel::computeGeometry() {
    const int fh = fontMetrics().height();
    const int margin = std::max(6, qRound(fh * 0.47));
    m_headerH = std::max(26, qRound(fh * 1.9));
    const int footerH = std::max(24, qRound(fh * 1.75));
    // 采样窗:头与底行之间,两侧留边;外部显式 resize 时按可用区域铺满。
    m_loupe = QRect(margin, m_headerH, std::max(32, width() - 2 * margin),
                    std::max(32, height() - m_headerH - footerH));
    m_readoutRow = QRect(margin, m_loupe.bottom() + 1, width() - 2 * margin, footerH);
    m_zoomRow = QRect();
    // 头部从右往左:停靠 / G / P / 倍率分段;标题在左。
    const int btn = std::max(18, qRound(fh * 1.3));
    const int pad = std::max(5, qRound(fh * 0.35));
    const int by = (m_headerH - btn) / 2;
    int bx = width() - pad - btn;
    m_dockBtn->setGeometry(bx, by, btn, btn);
    bx -= btn + 4;
    m_gridBtn->setGeometry(bx, by, btn, btn);
    bx -= btn + 4;
    m_pinBtn->setGeometry(bx, by, btn, btn);
    m_closeBtn->setGeometry(width() - pad - btn, by, btn, btn);   // 隐藏,留几何供程序点击
    if (m_zoomSeg) {
        const QSize sh = m_zoomSeg->sizeHint();
        const int segH = std::min(sh.height(), m_headerH - 6);
        m_zoomSeg->setGeometry(bx - 4 - sh.width(), (m_headerH - segH) / 2, sh.width(), segH);
    }
    update();
}

void MagnifierPanel::setAccent(const QColor& accent, const QColor& ink) {
    m_accent = accent;
    m_accentInk = ink;
    for (QAbstractButton* b : {m_pinBtn, m_gridBtn, m_dockBtn, m_closeBtn})
        if (b) static_cast<PanelIconButton*>(b)->setAccent(accent, ink);
    if (m_zoomSeg)
        m_zoomSeg->setStyleSheet(QStringLiteral(
            "SegmentedControl, QWidget#magZoomSeg{background:rgba(242,242,244,26);border-radius:6px;}"
            "QPushButton[janusSegment]{background:transparent;border:0;"
            "border-radius:4px;padding:1px 6px;color:#F2F2F4;"
            "font-family:'JetBrains Mono','Consolas',monospace;}"
            "QPushButton[janusSegment]:hover{background:rgba(255,255,255,26);}"
            "QPushButton[janusSegment]:checked{background:%1;color:%2;font-weight:600;}")
            .arg(accent.name(), ink.name()));
    update();
}

void MagnifierPanel::setDockCorner(int corner) {
    if (m_dockBtn) static_cast<PanelIconButton*>(m_dockBtn)->setCorner(corner);
}

QSize MagnifierPanel::sampleSize() const {
    return {std::max(1, m_loupe.width() / std::max(1, m_zoom)),
            std::max(1, m_loupe.height() / std::max(1, m_zoom))};
}

void MagnifierPanel::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) relayout();
}

void MagnifierPanel::setSource(const QImage& shown) {
    setSourceRegion(shown, shown.rect(), shown.size());
}

void MagnifierPanel::setSourceRegion(const QImage& shown, const QRect& region, QSize fullSize) {
    // 尺寸变化(换图/旋转/清源)→ 固定点坐标失义,自动解除;同尺寸(动画换帧)保持。
    const bool invalidated = fullSize.isEmpty() || fullSize != m_fullSize;
    m_shown = shown;
    m_sourceRegion = region;
    m_fullSize = fullSize;
    if (invalidated) setPinned(false);
    update();
}

void MagnifierPanel::setFocusPoint(QPoint centerInImage) {
    if (m_center == centerInImage) return;
    m_center = centerInImage;
    update();
}

void MagnifierPanel::setZoom(int factor) {
    const int z = std::clamp(factor, 2, 16);
    if (z == m_zoom) return;
    m_zoom = z;
    // 分段同步:档位值高亮对应段;非档位值(API 收 [2,16] 任意值)清除
    // 高亮(确认轮:陈旧高亮误导,且点已高亮段不发信号回不到该档)。
    const int idx = z == 2 ? 0 : z == 4 ? 1 : z == 8 ? 2 : -1;
    if (m_zoomSeg && m_zoomSeg->currentIndex() != idx)
        m_zoomSeg->setCurrentIndex(idx);   // 回环经 setZoom 相等判短路
    emit zoomChanged(m_zoom);
    update();
}

// 确认轮:相邻档单调步进——从任意(含非档位)倍率,升=右侧最近档,
// 降=左侧最近档;无更高/更低档保持不变(16 升仍 16,不误降)。
void MagnifierPanel::stepZoomLadder(int dir) {
    static constexpr int kLadder[] = {2, 4, 8};
    int next = m_zoom;
    if (dir > 0) {
        for (int v : kLadder)
            if (v > m_zoom) { next = v; break; }
    } else {
        for (int i = 2; i >= 0; --i)
            if (kLadder[i] < m_zoom) { next = kLadder[i]; break; }
    }
    setZoom(next);
}

void MagnifierPanel::setPinned(bool on) {
    if (m_pinned == on) return;
    m_pinned = on;
    if (m_pinBtn && m_pinBtn->isChecked() != on)
        m_pinBtn->setChecked(on);   // 按钮态同步(经 toggled 回环由相等判短路)
    emit pinnedChanged(on);
}

void MagnifierPanel::setReadout(QPoint sourcePixel, const QColor& c) {
    if (m_readoutValid && m_readoutSrc == sourcePixel && m_readoutColor == c)
        return;
    m_readoutValid = true;
    m_readoutSrc = sourcePixel;
    m_readoutColor = c;
    update();
}

void MagnifierPanel::clearReadout() {
    if (!m_readoutValid) return;
    m_readoutValid = false;
    update();
}

QString MagnifierPanel::readoutHexForTest() const {
    if (!m_readoutValid) return {};
    // 大写零填充(同状态栏/取色浮层口径)。
    return QStringLiteral("#%1")
        .arg(m_readoutColor.rgba() & 0xFFFFFF, 6, 16, QLatin1Char('0'))
        .toUpper();
}

void MagnifierPanel::setPixelGridEnabled(bool on) {
    if (m_gridOn == on) return;
    m_gridOn = on;
    if (m_gridBtn && m_gridBtn->isChecked() != on) m_gridBtn->setChecked(on);
    update();
}

// ---- loupe 区鼠标转发:面板对采样视口「视而不见」,事件回父件(viewport),
// 悬停追踪/取色/平移都不被面板挡断;chrome(头部/留白/读数行)自留不下穿
// (片1复核中1:转发域=loupe,非「头部以下整个面板」)。----

void MagnifierPanel::forwardCopyToParent(QMouseEvent* e) {
    QWidget* host = parentWidget();
    if (!host) {
        e->accept();
        return;
    }
    // 片1复核中3:保留完整事件契约——scenePosition 为窗口系坐标,重定向
    // 不改物理点,原值透传;source/device/timestamp 一并保留(触控笔/
    // 触控板合成鼠标语义不失真)。
    const QPointF local = e->position() + QPointF(pos());
    QMouseEvent copy(e->type(), local, e->scenePosition(), e->globalPosition(),
                     e->button(), e->buttons(), e->modifiers(), e->source(),
                     e->pointingDevice());
    copy.setTimestamp(e->timestamp());
    QCoreApplication::sendEvent(host, &copy);
    e->accept();
}

void MagnifierPanel::routeMouse(QMouseEvent* e) {
    // 拖拽中沿用会话路由;空闲时按区域即时判定。
    const DragRoute route =
        m_dragRoute != DragRoute::None
            ? m_dragRoute
            : (m_loupe.contains(e->position().toPoint()) ? DragRoute::Forward
                                                         : DragRoute::Self);
    if (route == DragRoute::Forward)
        forwardCopyToParent(e);
    else
        e->accept();   // chrome 自留(空白区按下/移动不下穿画布)
}

void MagnifierPanel::mousePressEvent(QMouseEvent* e) {
    // 确认轮中1(自愈):首键按下(无其他键按住)一律重新定界——弹出
    // 菜单/失活/面板隐藏可能吞掉配对 release,残留路由不得跨新会话生效。
    if (e->buttons() == e->button()) m_dragRoute = DragRoute::None;
    if (m_dragRoute == DragRoute::None)   // 首键定界,整段拖拽沿用
        m_dragRoute = m_loupe.contains(e->position().toPoint())
                          ? DragRoute::Forward
                          : DragRoute::Self;
    m_lastPressRoute = m_dragRoute;       // 双击配对(确认轮中3)
    m_lastPressTs = e->timestamp();
    m_lastPressBtn = e->button();         // 终轮:配对须同键同近点
    m_lastPressPos = e->position().toPoint();
    if (e->button() == Qt::RightButton) {
        m_lastRightPressRoute = m_dragRoute;   // 终轮:菜单事件晚于 release
        m_rightRouteTimer.start();             // 确认轮:存底限时,防菜单被
    } else {                                   // 系统抑制后残留误配
        m_lastRightPressRoute = DragRoute::None;   // 异键新按下作废存底
    }
    routeMouse(e);
}

void MagnifierPanel::mouseReleaseEvent(QMouseEvent* e) {
    routeMouse(e);
    if (e->buttons() == Qt::NoButton)     // 全键松开,会话结束
        m_dragRoute = DragRoute::None;
}

void MagnifierPanel::mouseMoveEvent(QMouseEvent* e) {
    // 光标随区域:loupe=十字(采样),chrome=箭头(片1复核低3 折中;
    // 转发的画布拖拽期间光标态不镜像,记录在案)。
    if (m_dragRoute == DragRoute::None)
        setCursor(m_loupe.contains(e->position().toPoint()) ? Qt::CrossCursor
                                                            : Qt::ArrowCursor);
    routeMouse(e);
}

void MagnifierPanel::mouseDoubleClickEvent(QMouseEvent* e) {
    if (m_dragRoute == DragRoute::None) {
        // 确认轮中3:双击第二击可在双击距离内跨界——与末次按下**同键、
        // 同间隔、同近点**(终轮:三条件配对,防跨控件/多设备/远点误配)
        // 才沿用其路由,避免向画布发无首击的孤儿双击序列。
        const auto* hints = QGuiApplication::styleHints();
        const QPoint pos = e->position().toPoint();
        int dd = hints->mouseDoubleClickDistance();
        if (dd <= 0) dd = 5;   // 平台未提供时取常见缺省
        // 逐轴判距(与 Qt/系统双击判定同口径,勿宽于系统范围)。
        const QPoint d = pos - m_lastPressPos;
        const bool paired =
            m_lastPressRoute != DragRoute::None
            && e->button() == m_lastPressBtn
            && e->timestamp() - m_lastPressTs
                   <= quint64(hints->mouseDoubleClickInterval())
            && qAbs(d.x()) <= dd && qAbs(d.y()) <= dd;
        m_dragRoute = paired ? m_lastPressRoute
                             : (m_loupe.contains(pos) ? DragRoute::Forward
                                                      : DragRoute::Self);
    }
    m_lastPressRoute = m_dragRoute;
    m_lastPressTs = e->timestamp();
    m_lastPressBtn = e->button();
    m_lastPressPos = e->position().toPoint();
    routeMouse(e);
}

void MagnifierPanel::wheelEvent(QWheelEvent* e) {
    // F04 片3:面板上滚轮=倍率档位步进(设计「滚轮调倍率」;舞台滚轮
    // 保持画布缩放/翻页不动)。记录在案偏差:设计「循环步进」改有界
    // 钳住,到顶/到底不回卷防误跳。
    // 确认轮:高精度滚轮按 120 角度单位累计余量(±1 不再整跳一档,
    // ±240 跳两档);仅有 pixelDelta 的触控板按 ~48px 一档累计。
    // 确认轮:方向反转丢弃旧余量(+100 后 -40 应记 -40),免迟滞误跳;
    // 收官轮低1:方向记忆跨两个累加器(鼠标/触控板混用反向也一并清)。
    int steps = 0;
    const int dy = e->angleDelta().y();
    const int py = dy != 0 ? 0 : e->pixelDelta().y();
    if (dy != 0 || py != 0) {
        const int dir = (dy != 0 ? dy : py) > 0 ? 1 : -1;
        if (m_lastWheelDir != 0 && dir != m_lastWheelDir) {
            m_wheelAccum = 0;
            m_wheelPixelAccum = 0;
        }
        m_lastWheelDir = dir;
        if (dy != 0) {
            m_wheelAccum += dy;
            steps = m_wheelAccum / 120;
            m_wheelAccum -= steps * 120;
        } else {
            m_wheelPixelAccum += py;
            steps = m_wheelPixelAccum / 48;
            m_wheelPixelAccum -= steps * 48;
        }
    }
    for (; steps != 0; steps += steps > 0 ? -1 : 1)
        stepZoomLadder(steps > 0 ? +1 : -1);
    e->accept();
}

void MagnifierPanel::contextMenuEvent(QContextMenuEvent* e) {
    // 片1复核低1:chrome 区右键吞掉(默认实现会向父级传播出画布菜单);
    // loupe 区如实转发(画布菜单仍可用)。确认轮中2:拖拽会话进行中
    // (多键交错)沿用会话路由。终轮:Windows 真实序是 release 先清会话、
    // 菜单事件随后——右键按下时的路由单独存底,菜单单次消费,跨区右键
    // 拖动的菜单与按键序列同去向。
    DragRoute r = m_dragRoute;
    if (r == DragRoute::None && e->reason() == QContextMenuEvent::Mouse) {
        // 存底限时消费:仅 Mouse 原因、且右键按下后 2s 内的菜单才认
        // (收官轮:键盘菜单绝不吃鼠标存底;菜单被系统抑制时过期作废)。
        if (m_rightRouteTimer.isValid() && m_rightRouteTimer.elapsed() <= 2000)
            r = m_lastRightPressRoute;
        m_lastRightPressRoute = DragRoute::None;   // 单次消费
        m_rightRouteTimer.invalidate();
    }
    const bool fwd = r != DragRoute::None ? r == DragRoute::Forward
                                          : m_loupe.contains(e->pos());
    if (fwd && parentWidget()) {
        QContextMenuEvent copy(e->reason(), e->pos() + pos(), e->globalPos(),
                               e->modifiers());
        QCoreApplication::sendEvent(parentWidget(), &copy);
    }
    e->accept();
}

void MagnifierPanel::hideEvent(QHideEvent* e) {
    QWidget::hideEvent(e);
    // 确认轮中1/终轮:隐藏中断拖拽,路由与配对缓存一并复位。
    m_dragRoute = DragRoute::None;
    m_lastPressRoute = DragRoute::None;
    m_lastRightPressRoute = DragRoute::None;
}

bool MagnifierPanel::event(QEvent* e) {
    // 终轮低1:弹窗抢走鼠标抓取(UngrabMouse)时配对 release 不再到达,
    // 就地复位会话,防残留路由跨会话生效。
    if (e->type() == QEvent::UngrabMouse) m_dragRoute = DragRoute::None;
    return QWidget::event(e);
}

void MagnifierPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int fh = fontMetrics().height();

    // ---- 外壳:深底圆角卡片 + 发丝边(B3-03)----
    const qreal radius = std::max(8.0, fh * 0.6);
    QPainterPath shell;
    shell.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    p.fillPath(shell, hudGlass());
    p.setPen(QPen(hudHairline(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(shell);

    // ---- 头部:标题「画中画」(倍率 / P / G / 停靠是子件)----
    {
        QFont tf = font();
        tf.setWeight(QFont::DemiBold);
        p.setFont(tf);
        p.setPen(hudText());
        const int left = std::max(8, qRound(fh * 0.6));
        const int right = m_zoomSeg ? m_zoomSeg->x() - 4 : width();
        const QRect titleRect(left, 0, std::max(0, right - left), m_headerH);
        p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(tf).elidedText(qtTrId("画中画"), Qt::ElideRight, titleRect.width()));
        p.setFont(font());
    }

    // ---- 采样窗:反向采样(像素级)+ 像素网格 + 十字线 + 中心像素框 ----
    const QRect r = m_loupe;
    p.save();
    p.setClipRect(r);
    p.fillRect(r, QColor(0x12, 0x14, 0x17));   // 越界 / 空图兜底
    const QPoint c = r.center();
    if (!m_shown.isNull()) {
        const QRect imgRect = m_sourceRegion.intersected(QRect(QPoint(), m_fullSize));
        // 采样窗中心对应 m_center;横纵各需 half 个源像素铺满半边。+1 容整数余量。
        const int halfX = r.width() / (2 * m_zoom) + 1;
        const int halfY = r.height() / (2 * m_zoom) + 1;
        const QRect want(m_center.x() - halfX, m_center.y() - halfY, 2 * halfX, 2 * halfY);
        const QRect src = want.intersected(imgRect);
        if (!src.isEmpty()) {
            // 目标矩形:src 按倍率放大,m_center 像素**中心**落在窗中心(-zoom/2 半格修正)。
            const QRect dst(c.x() + (src.x() - m_center.x()) * m_zoom - m_zoom / 2,
                            c.y() + (src.y() - m_center.y()) * m_zoom - m_zoom / 2,
                            src.width() * m_zoom, src.height() * m_zoom);
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);   // 像素级清晰
            p.drawImage(dst, m_shown, src.translated(-m_sourceRegion.topLeft()));
            p.setRenderHint(QPainter::Antialiasing);
        }
    }
    p.setRenderHint(QPainter::Antialiasing, false);
    if (m_gridOn) {
        // 像素网格:黑 35%,间距 = 倍率(1 格 = 1 源像素),相位锚定源像素边界。
        p.setPen(QPen(QColor(0, 0, 0, 89), 1));
        const int ax = c.x() - m_zoom / 2;
        const int ay = c.y() - m_zoom / 2;
        for (int x = ax - ((ax - r.left()) / m_zoom) * m_zoom; x <= r.right(); x += m_zoom)
            p.drawLine(x, r.top(), x, r.bottom());
        for (int y = ay - ((ay - r.top()) / m_zoom) * m_zoom; y <= r.bottom(); y += m_zoom)
            p.drawLine(r.left(), y, r.right(), y);
    }
    // 十字线:贯穿全窗的白 35% 细线。
    p.setPen(QPen(QColor(255, 255, 255, 89), 1));
    p.drawLine(c.x(), r.top(), c.x(), r.bottom());
    p.drawLine(r.left(), c.y(), r.right(), c.y());
    // 中心像素框:浮层强调色 + 外圈深色(浅色图上也看得见)。
    const QRect pix(c.x() - m_zoom / 2, c.y() - m_zoom / 2, std::max(2, m_zoom), std::max(2, m_zoom));
    p.setPen(QPen(QColor(0, 0, 0, 153), 1));
    p.drawRect(pix.adjusted(-2, -2, 1, 1));
    p.setPen(QPen(m_accent, 1));
    p.drawRect(pix.adjusted(-1, -1, 0, 0));
    p.restore();

    // ---- 底行:12px 色块 + HEX,坐标靠右(等宽 11)----
    {
        const QRect row = m_readoutRow;
        QFont mono = font();
        mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas")});
        mono.setPixelSize(std::max(9, qRound(fh * 0.65)));
        p.setFont(mono);
        const int sw = std::max(10, qRound(fh * 0.7));
        const QRect swatch(row.x() + 2, row.y() + (row.height() - sw) / 2, sw, sw);
        p.fillRect(swatch, m_readoutValid ? m_readoutColor : QColor(0x12, 0x14, 0x17));
        p.setPen(QPen(QColor(255, 255, 255, 89), 1));
        p.drawRect(swatch.adjusted(0, 0, -1, -1));
        const QString hex = m_readoutValid ? readoutHexForTest() : QStringLiteral("—");
        const QString xy = m_readoutValid
            ? QStringLiteral("%1, %2").arg(m_readoutSrc.x()).arg(m_readoutSrc.y())
            : QString();
        p.setPen(hudText());
        const QRect text(swatch.right() + 8, row.y(), row.right() - swatch.right() - 8, row.height());
        p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, hex);
        p.setPen(hudMuted());
        p.drawText(text, Qt::AlignVCenter | Qt::AlignRight, xy);
        p.setFont(font());
    }
}

}  // namespace janus::ui
