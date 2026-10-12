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

// HUD 深底域恒定配色(同 PlaybackBar/AerialOverlay:玻璃浮层不随浅深主题翻转)。
QColor hudGlass()    { QColor c = core::oklchToSrgb(0.18, 0.012, 250.0); c.setAlpha(184); return c; }   // --hud-bg 0.72
QColor hudHairline() { return QColor(255, 255, 255, 36); }    // --hud-hairline 14%
QColor hudText()     { return QColor(0xf2, 0xf4, 0xf7); }
QColor hudMuted()    { return QColor(0xc0, 0xc5, 0xce); }
QColor brandCyan()   { return core::oklchToSrgb(0.66, 0.115, 220.0); }   // 跨主题语义锚点

// 头部栏图标钮:自绘设计稿 stroke 路径(24 单位坐标系,round cap/join)。
// 不走 IconRepository——免给 11 个直接编译本源的测试目标扩链 Qt6::Svg。
class PanelIconButton final : public QAbstractButton {
public:
    enum class Glyph { Pin, Dock, Close, Grid };
    PanelIconButton(Glyph g, QWidget* parent)
        : QAbstractButton(parent), m_g(g) {
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool active = isChecked();
        const bool hover = underMouse();
        if (active || hover) {
            QColor bg = active ? brandCyan() : QColor(255, 255, 255);
            bg.setAlpha(active ? 41 : 31);   // 激活=青 16%,hover=白 12%
            QPainterPath r;
            r.addRoundedRect(rect(), std::max(3, height() / 6),
                             std::max(3, height() / 6));
            p.fillPath(r, bg);
        }
        const QColor fg = active ? brandCyan()
                                 : (hover ? QColor(255, 255, 255) : hudMuted());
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
                path.addRoundedRect(QRectF(3.5, 3.5, 17, 17), 2, 2);
                QPainterPath solid;
                solid.addRoundedRect(QRectF(12.5, 12.5, 6, 6), 1, 1);
                p.fillPath(solid, fg);
                break;
            }
            case Glyph::Close:
                path.moveTo(6, 6);
                path.lineTo(18, 18);
                path.moveTo(18, 6);
                path.lineTo(6, 18);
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
};

}  // namespace

MagnifierPanel::MagnifierPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("magnifierPanel"));   // 宿主经 objectName 观察显隐
    // F04 片1:撤销整幅穿透——头部栏可点;loupe 区经事件转发保悬停追踪不断。
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::NoFocus);
    setMouseTracking(true);                  // 无按键悬停也须收到并转发

    m_pinBtn = new PanelIconButton(PanelIconButton::Glyph::Pin, this);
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

    // F04 片2:像素网格开关(读数行右侧,比头部钮大一号,设计 #gridBtn)。
    m_gridBtn = new PanelIconButton(PanelIconButton::Glyph::Grid, this);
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
    m_zoomSeg->setStyleSheet(QStringLiteral(
        "QPushButton[janusSegment]{background:transparent;border:0;"
        "border-radius:4px;padding:3px 9px;color:#c7ccd4;"
        "font-family:'JetBrains Mono','Consolas',monospace;}"
        "QPushButton[janusSegment]:hover{background:rgba(255,255,255,26);}"
        "QPushButton[janusSegment]:checked{background:rgba(255,255,255,41);"
        "color:#ffffff;}"));
    connect(m_zoomSeg, &SegmentedControl::currentIndexChanged, this,
            [this](int idx) {
                if (idx >= 0 && idx <= 2) setZoom(2 << idx);
            });

    relayout();
}

void MagnifierPanel::relayout() {
    // 全部几何按字体度量派生(1080p/4K 自适应,不写死像素)。
    const int fh = fontMetrics().height();
    const int margin = std::max(8, qRound(fh * 0.75));
    const int loupeEdge = std::max(160, fh * 11);
    const int rowH = qRound(fh * 2.2);    // 读数行:色板/双行 mono 取大者
    const int zoomH = qRound(fh * 2.1);   // 倍率行
    const int gap = std::max(4, qRound(fh * 0.4));
    m_headerH = std::max(26, fh * 2);
    resize(QSize(loupeEdge + 2 * margin,
                 m_headerH + loupeEdge + rowH + zoomH + 2 * margin + 2 * gap));
    // 隐藏状态 resize 不派发 resizeEvent(Qt 推迟到 show)——几何就地重算,
    // 未 show 前 loupeRect/转发分界即有效(宿主/测试都依赖)。
    computeGeometry();
}

void MagnifierPanel::resizeEvent(QResizeEvent*) { computeGeometry(); }

void MagnifierPanel::computeGeometry() {
    const int fh = fontMetrics().height();
    const int margin = std::max(8, qRound(fh * 0.75));
    const int rowH = qRound(fh * 2.2);
    const int zoomH = qRound(fh * 2.1);
    const int gap = std::max(4, qRound(fh * 0.4));
    m_headerH = std::max(26, fh * 2);
    // loupe 视口:头部栏与读数/倍率行之间的最大内接正方形(外部显式
    // resize 也保持方形采样)。
    const int side = std::max(
        32, std::min(width() - 2 * margin, height() - m_headerH - 2 * margin
                                               - rowH - zoomH - 2 * gap));
    m_loupe = QRect(margin, m_headerH + margin, side, side);
    m_readoutRow =
        QRect(margin, m_loupe.bottom() + 1 + gap, width() - 2 * margin, rowH);
    m_zoomRow = QRect(margin, m_readoutRow.bottom() + 1 + gap,
                      width() - 2 * margin, zoomH);
    if (m_zoomSeg) {
        QFont lf = font();   // 与绘制侧同口径的小字标签宽
        lf.setPixelSize(std::max(8, qRound(fh * 0.58)));
        const int labelW =
            QFontMetrics(lf).horizontalAdvance(qtTrId("倍率"))
            + std::max(6, qRound(fh * 0.55));
        const QSize sh = m_zoomSeg->sizeHint();
        const int sy = m_zoomRow.y() + (m_zoomRow.height() - sh.height()) / 2;
        m_zoomSeg->setGeometry(m_zoomRow.x() + labelW, sy,
                               m_zoomRow.width() - labelW, sh.height());
    }
    const int btn = std::max(22, qRound(fh * 1.6));
    const int pad = std::max(6, qRound(fh * 0.5));
    const int by = (m_headerH - btn) / 2;
    int bx = width() - pad - btn;
    m_closeBtn->setGeometry(bx, by, btn, btn);
    bx -= btn + 2;
    m_dockBtn->setGeometry(bx, by, btn, btn);
    bx -= btn + 2;
    m_pinBtn->setGeometry(bx, by, btn, btn);
    // 网格钮:读数行右侧,比头部钮大一号(设计 28px)。
    const int gbtn = std::max(24, qRound(fh * 1.75));
    m_gridBtn->setGeometry(m_readoutRow.right() - gbtn + 1,
                           m_readoutRow.y() + (m_readoutRow.height() - gbtn) / 2,
                           gbtn, gbtn);
    update();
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

    // ---- 玻璃外壳(设计 #pip:深玻璃底 + 发丝边 + 圆角 radius-md)----
    const qreal radius = std::max(8.0, fh * 0.7);
    QPainterPath shell;
    shell.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
                         radius, radius);
    p.fillPath(shell, hudGlass());
    p.setPen(QPen(hudHairline(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(shell);
    // 头部栏分隔发丝线。
    p.drawLine(QPointF(1, m_headerH - 0.5),
               QPointF(width() - 1, m_headerH - 0.5));

    // ---- 头部栏:i-target 青标 + 标题 + 倍率徽章(pin/dock/close 是子钮)----
    const int padL = std::max(8, qRound(fh * 0.75));
    const qreal iconPx = std::max(12.0, fh * 0.95);
    {
        // i-target:圆 + 心点 + 四刻(设计稿内嵌 sprite,24 单位空间)。
        const qreal s = iconPx / 24.0;
        p.save();
        p.translate(padL, (m_headerH - iconPx) / 2.0);
        p.scale(s, s);
        p.setPen(QPen(brandCyan(), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QPointF(12, 12), 8, 8);
        p.setBrush(brandCyan());
        p.drawEllipse(QPointF(12, 12), 1.4, 1.4);
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(12, 3), QPointF(12, 6));
        p.drawLine(QPointF(12, 18), QPointF(12, 21));
        p.drawLine(QPointF(3, 12), QPointF(6, 12));
        p.drawLine(QPointF(18, 12), QPointF(21, 12));
        p.restore();
    }
    // 倍率徽章(mono 小字,青字青底丸;片3 分段控件落地前即随 setZoom 更新)。
    QFont mono = font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"),
                      QStringLiteral("Consolas")});
    mono.setPixelSize(std::max(9, qRound(fh * 0.62)));
    const QFontMetrics mfm(mono);
    const QString badgeText = QStringLiteral("%1×").arg(m_zoom);
    const int bw = mfm.horizontalAdvance(badgeText) + qRound(fh * 0.75);
    const int bh = mfm.height() + 2;
    const int badgeRight = m_pinBtn ? m_pinBtn->x() - std::max(4, fh / 4)
                                    : width() - padL;
    const QRectF badge(badgeRight - bw, (m_headerH - bh) / 2.0, bw, bh);
    {
        QColor bg = brandCyan();
        bg.setAlpha(41);
        QPainterPath pill;
        pill.addRoundedRect(badge, bh / 2.0, bh / 2.0);
        p.fillPath(pill, bg);
        p.setFont(mono);
        p.setPen(brandCyan());
        p.drawText(badge, Qt::AlignCenter, badgeText);
    }
    // 标题(medium 权重,超长按可用宽度省略)。
    {
        QFont tf = font();
        tf.setWeight(QFont::Medium);
        p.setFont(tf);
        p.setPen(hudText());
        const int tx = padL + qRound(iconPx) + std::max(4, qRound(fh * 0.4));
        const QRect titleRect(tx, 0, int(badge.left()) - tx - 4, m_headerH);
        const QString title = QFontMetrics(tf).elidedText(
            qtTrId("画中画放大"), Qt::ElideRight, titleRect.width());
        p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, title);
        p.setFont(font());
    }

    // ---- loupe 视口:反向采样 + 晕影 + 像素框准星(设计 #loupe)----
    const QRect r = m_loupe;
    const qreal rSm = std::max(5.0, fh * 0.45);
    QPainterPath loupeClip;
    loupeClip.addRoundedRect(QRectF(r), rSm, rSm);
    p.save();
    p.setClipPath(loupeClip);
    p.fillRect(r, core::oklchToSrgb(0.20, 0.01, 250.0));   // 深底(越界/空图兜底)

    if (!m_shown.isNull()) {
        const QRect imgRect = m_sourceRegion.intersected(QRect(QPoint(), m_fullSize));
        // loupe 中心对应 m_center;每侧需 halfSrc 个源像素铺满半个视口。+1 容整数余量。
        const int halfSrc = r.width() / (2 * m_zoom) + 1;
        const QRect want(m_center.x() - halfSrc, m_center.y() - halfSrc,
                         2 * halfSrc, 2 * halfSrc);
        const QRect src = want.intersected(imgRect);
        if (!src.isEmpty()) {
            // 目标矩形:把 src 按 zoom 放大,并平移使 m_center 像素**中心**
            // 落在视口中心(-zoom/2 半格修正,片1复核高2:否则像素框框住
            // 的是相邻像素交界;near-edge 时 src 被裁,dst 随之偏移)。
            const QPoint c = r.center();
            const QRect dst(
                c.x() + (src.x() - m_center.x()) * m_zoom - m_zoom / 2,
                c.y() + (src.y() - m_center.y()) * m_zoom - m_zoom / 2,
                src.width() * m_zoom, src.height() * m_zoom);
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);   // 像素级清晰
            p.drawImage(dst, m_shown, src.translated(-m_sourceRegion.topLeft()));
            p.setRenderHint(QPainter::Antialiasing);
        }
    }

    // 像素网格:1px 白 16%,间距=倍率(1 格=1 源像素),相位锚定源像素
    // 边界(与 dst 的 -zoom/2 半格修正同锚);仅 zoom>=4(设计:2× 无意义)。
    if (m_gridOn && m_zoom >= 4) {
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(QPen(QColor(255, 255, 255, 41), 1));
        const QPoint c = r.center();
        const int ax = c.x() - m_zoom / 2;
        const int ay = c.y() - m_zoom / 2;
        for (int x = ax - ((ax - r.left()) / m_zoom) * m_zoom; x <= r.right();
             x += m_zoom)
            p.drawLine(x, r.top(), x, r.bottom());
        for (int y = ay - ((ay - r.top()) / m_zoom) * m_zoom; y <= r.bottom();
             y += m_zoom)
            p.drawLine(r.left(), y, r.right(), y);
        p.setRenderHint(QPainter::Antialiasing);
    }

    // 内晕影:四缘线性渐变模拟 inset shadow(聚焦感)。
    {
        const int deep = std::max(10, qRound(fh * 1.2));
        const QColor dark(5, 6, 8, 96);
        const QColor none(5, 6, 8, 0);
        auto edgeGrad = [&](QPointF from, QPointF to, const QRect& band) {
            QLinearGradient g(from, to);
            g.setColorAt(0, dark);
            g.setColorAt(1, none);
            p.fillRect(band, g);
        };
        edgeGrad(r.topLeft(), r.topLeft() + QPointF(0, deep),
                 QRect(r.x(), r.y(), r.width(), deep));
        edgeGrad(r.bottomLeft(), r.bottomLeft() - QPointF(0, deep),
                 QRect(r.x(), r.bottom() - deep + 1, r.width(), deep));
        edgeGrad(r.topLeft(), r.topLeft() + QPointF(deep, 0),
                 QRect(r.x(), r.y(), deep, r.height()));
        edgeGrad(r.topRight(), r.topRight() - QPointF(deep, 0),
                 QRect(r.right() - deep + 1, r.y(), deep, r.height()));
    }
    p.restore();
    // loupe 内描边。
    p.setPen(QPen(hudHairline(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(loupeClip);

    // 像素框准星:中心 Z×Z 青框(=1 源像素)带深描边 + 四根白刻度线。
    {
        const QPoint c = r.center();
        const QRect pix(c.x() - m_zoom / 2, c.y() - m_zoom / 2,
                        std::max(2, m_zoom), std::max(2, m_zoom));
        p.setPen(QPen(QColor(5, 6, 8, 153), 1));
        p.drawRect(pix.adjusted(-1, -1, 1, 1));
        p.setPen(QPen(brandCyan(), 1));
        p.drawRect(pix);
        QColor tick(255, 255, 255, 230);
        p.setPen(QPen(tick, 1));
        const int gap = std::max(6, qRound(fh * 0.5));
        const int len = std::max(6, qRound(fh * 0.55));
        p.drawLine(c.x(), c.y() - gap - len, c.x(), c.y() - gap);
        p.drawLine(c.x(), c.y() + gap, c.x(), c.y() + gap + len);
        p.drawLine(c.x() - gap - len, c.y(), c.x() - gap, c.y());
        p.drawLine(c.x() + gap, c.y(), c.x() + gap + len, c.y());
    }

    // ---- 读数行(设计 §6):色板 + XY/HEX 双行 mono(gridBtn 是子钮)----
    {
        const QRect row = m_readoutRow;
        const int sw = std::max(16, qRound(fh * 1.4));   // 色板边长(设计 22px)
        const QRect swatch(row.x(), row.y() + (row.height() - sw) / 2, sw, sw);
        QPainterPath sp;
        sp.addRoundedRect(QRectF(swatch), 4, 4);
        p.fillPath(sp, m_readoutValid ? m_readoutColor
                                      : core::oklchToSrgb(0.20, 0.01, 250.0));
        p.setPen(QPen(QColor(255, 255, 255, 46), 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(sp);

        p.setFont(mono);
        const int lh = mfm.height();
        const int tx = swatch.right() + 1 + std::max(6, qRound(fh * 0.55));
        const int ty = row.y() + (row.height() - 2 * lh) / 2;
        const int labelW = mfm.horizontalAdvance(QStringLiteral("HEX "));
        const QString xyVal = m_readoutValid
            ? QStringLiteral("%1, %2").arg(m_readoutSrc.x()).arg(m_readoutSrc.y())
            : QStringLiteral("—");
        const QString hexVal =
            m_readoutValid ? readoutHexForTest() : QStringLiteral("—");
        p.setPen(hudMuted());
        p.drawText(QRect(tx, ty, labelW, lh), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("XY"));
        p.drawText(QRect(tx, ty + lh, labelW, lh),
                   Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("HEX"));
        p.setPen(hudText());
        const int vw = m_gridBtn ? m_gridBtn->x() - 4 - (tx + labelW)
                                 : row.width() - labelW;
        p.drawText(QRect(tx + labelW, ty, vw, lh),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   mfm.elidedText(xyVal, Qt::ElideRight, vw));
        p.drawText(QRect(tx + labelW, ty + lh, vw, lh),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   mfm.elidedText(hexVal, Qt::ElideRight, vw));
        p.setFont(font());
    }

    // ---- 倍率行标签(分段控件是子件,设计 §7「倍率」弱色小字)----
    {
        QFont lf = font();
        lf.setPixelSize(std::max(8, qRound(fh * 0.58)));
        p.setFont(lf);
        p.setPen(hudMuted());
        p.drawText(m_zoomRow, Qt::AlignLeft | Qt::AlignVCenter,
                   qtTrId("倍率"));
        p.setFont(font());
    }
}

}  // namespace janus::ui
