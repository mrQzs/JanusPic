#include "MagnifierPanel.h"

#include "janus/core/OklchColor.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QEnterEvent>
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
    enum class Glyph { Pin, Dock, Close };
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
    setCursor(Qt::CrossCursor);              // 采样主导区;按钮自带手型

    m_pinBtn = new PanelIconButton(PanelIconButton::Glyph::Pin, this);
    m_pinBtn->setObjectName(QStringLiteral("magPin"));
    m_pinBtn->setCheckable(true);
    m_pinBtn->setToolTip(QStringLiteral("固定取样点 (P)"));
    connect(m_pinBtn, &QAbstractButton::toggled, this,
            [this](bool on) { setPinned(on); });

    m_dockBtn = new PanelIconButton(PanelIconButton::Glyph::Dock, this);
    m_dockBtn->setObjectName(QStringLiteral("magDock"));
    m_dockBtn->setToolTip(QStringLiteral("切换停靠角"));
    m_dockBtn->setEnabled(false);            // 片3 接停靠循环后启用

    m_closeBtn = new PanelIconButton(PanelIconButton::Glyph::Close, this);
    m_closeBtn->setObjectName(QStringLiteral("magClose"));
    m_closeBtn->setToolTip(QStringLiteral("关闭面板"));
    connect(m_closeBtn, &QAbstractButton::clicked, this,
            &MagnifierPanel::closeRequested);

    relayout();
}

void MagnifierPanel::relayout() {
    // 全部几何按字体度量派生(1080p/4K 自适应,不写死像素)。
    const int fh = fontMetrics().height();
    const int margin = std::max(8, qRound(fh * 0.75));
    const int loupeEdge = std::max(160, fh * 11);
    m_headerH = std::max(26, fh * 2);
    resize(QSize(loupeEdge + 2 * margin, m_headerH + loupeEdge + 2 * margin));
    // 隐藏状态 resize 不派发 resizeEvent(Qt 推迟到 show)——几何就地重算,
    // 未 show 前 loupeRect/转发分界即有效(宿主/测试都依赖)。
    computeGeometry();
}

void MagnifierPanel::resizeEvent(QResizeEvent*) { computeGeometry(); }

void MagnifierPanel::computeGeometry() {
    const int fh = fontMetrics().height();
    const int margin = std::max(8, qRound(fh * 0.75));
    m_headerH = std::max(26, fh * 2);
    // loupe 视口:头部栏之下的最大内接正方形(外部显式 resize 也保持方形采样)。
    const int side = std::max(32, std::min(width() - 2 * margin,
                                           height() - m_headerH - 2 * margin));
    m_loupe = QRect(margin, m_headerH + margin, side, side);
    const int btn = std::max(22, qRound(fh * 1.6));
    const int pad = std::max(6, qRound(fh * 0.5));
    const int by = (m_headerH - btn) / 2;
    int bx = width() - pad - btn;
    m_closeBtn->setGeometry(bx, by, btn, btn);
    bx -= btn + 2;
    m_dockBtn->setGeometry(bx, by, btn, btn);
    bx -= btn + 2;
    m_pinBtn->setGeometry(bx, by, btn, btn);
    update();
}

void MagnifierPanel::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) relayout();
}

void MagnifierPanel::setSource(const QImage& shown) {
    // 尺寸变化(换图/旋转/清源)→ 固定点坐标失义,自动解除;同尺寸(动画换帧)保持。
    const bool invalidated = shown.isNull() || shown.size() != m_shown.size();
    m_shown = shown;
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
    update();
}

void MagnifierPanel::setPinned(bool on) {
    if (m_pinned == on) return;
    m_pinned = on;
    if (m_pinBtn && m_pinBtn->isChecked() != on)
        m_pinBtn->setChecked(on);   // 按钮态同步(经 toggled 回环由相等判短路)
    emit pinnedChanged(on);
}

// ---- loupe 区鼠标转发:面板对采样区「视而不见」,事件回父件(viewport),
// 悬停追踪/取色/平移都不被面板挡断;头部栏自留(按钮可点,空白不下穿)。----

bool MagnifierPanel::forwardToParent(QMouseEvent* e) {
    if (e->position().y() < m_headerH) return false;   // 头部栏自留
    QWidget* host = parentWidget();
    if (!host) return false;
    const QPointF mapped = e->position() + QPointF(pos());
    QMouseEvent copy(e->type(), mapped, e->globalPosition(), e->button(),
                     e->buttons(), e->modifiers());
    QCoreApplication::sendEvent(host, &copy);
    e->accept();
    return true;
}

void MagnifierPanel::mousePressEvent(QMouseEvent* e) {
    if (!forwardToParent(e)) e->accept();
}

void MagnifierPanel::mouseReleaseEvent(QMouseEvent* e) {
    if (!forwardToParent(e)) e->accept();
}

void MagnifierPanel::mouseMoveEvent(QMouseEvent* e) {
    if (!forwardToParent(e)) e->accept();
}

void MagnifierPanel::mouseDoubleClickEvent(QMouseEvent* e) {
    if (!forwardToParent(e)) e->accept();
}

void MagnifierPanel::wheelEvent(QWheelEvent* e) {
    // 片1:滚轮同样转发(画布缩放语义不变);片3 改为面板上滚轮=倍率档位循环。
    if (e->position().y() >= m_headerH && parentWidget()) {
        QWheelEvent copy(e->position() + QPointF(pos()), e->globalPosition(),
                         e->pixelDelta(), e->angleDelta(), e->buttons(),
                         e->modifiers(), e->phase(), e->inverted(),
                         e->source());
        QCoreApplication::sendEvent(parentWidget(), &copy);
        e->accept();
        return;
    }
    e->accept();   // 头部栏滚轮不下穿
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
            QStringLiteral("画中画放大"), Qt::ElideRight, titleRect.width());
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
        const QRect imgRect(QPoint(0, 0), m_shown.size());
        // loupe 中心对应 m_center;每侧需 halfSrc 个源像素铺满半个视口。+1 容整数余量。
        const int halfSrc = r.width() / (2 * m_zoom) + 1;
        const QRect want(m_center.x() - halfSrc, m_center.y() - halfSrc,
                         2 * halfSrc, 2 * halfSrc);
        const QRect src = want.intersected(imgRect);
        if (!src.isEmpty()) {
            // 目标矩形:把 src 按 zoom 放大,并平移使 m_center 落在视口中心
            // (near-edge 时 src 被裁,dst 随之偏移,聚焦点始终对准中心)。
            const QPoint c = r.center();
            const QRect dst(c.x() + (src.x() - m_center.x()) * m_zoom,
                            c.y() + (src.y() - m_center.y()) * m_zoom,
                            src.width() * m_zoom, src.height() * m_zoom);
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);   // 像素级清晰
            p.drawImage(dst, m_shown, src);
            p.setRenderHint(QPainter::Antialiasing);
        }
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
}

}  // namespace janus::ui
