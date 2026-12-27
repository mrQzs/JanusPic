#include <QCoreApplication>
#include "FloatToolbar.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include <QCursor>
#include <QEvent>
#include <QFrame>
#include <QMouseEvent>
#include <QGraphicsDropShadowEffect>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace janus::ui {
using namespace janus::uikit;

namespace {
// HUD 配色(tokens.css --hud-*,跨主题恒定深底,同 fs-bar 基因;非 surface 浮层)。
const QColor kHudBg(35, 39, 47, 199);      // oklch(0.22 0.02 250 / 0.78)
const QColor kHudText(249, 250, 251);      // oklch(0.98) 近白
const QColor kTipKey(168, 203, 221);       // 键位段 oklch(0.8 0.06 220) 淡青
// 拖拽升影系数(设计「轻微升影」):投影与边缘钳制留白同源放大,
// 保证 shadow-overlay 贴边不被视口裁掉(复核修正 Codex 低)。
constexpr qreal kDragShadowK = 1.25;
}  // namespace

// 快捷键气泡(设计 .ft-btn .tip):hover 按钮时在条旁弹出,HUD 恒定深底,
// 左操作名(hud-text)+ 右键位(mono 淡青)。父=画布(条外定位),纯展示不拦鼠标。
class FloatToolbarTip final : public QWidget {
public:
    explicit FloatToolbarTip(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("floatToolbarTip"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        // 全局 QSS 会给 QWidget 涂底,盖住自绘圆角:本体背景清零(同浮条)。
        setStyleSheet(QStringLiteral("#floatToolbarTip{background:transparent;}"));
        hide();
    }

    void setContent(const QString& label, const QString& key, const QFont& base) {
        m_label = label;
        m_key = key;
        m_labelFont = base;
        m_keyFont = janus::plugin::monoFont(base);
        // 测试/外部回读口径:内容以动态属性暴露(气泡自绘无子控件可查)。
        setProperty("tipLabel", label);
        setProperty("tipKey", key);
        resize(preferredSize());
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal radius = height() * 0.24;   // ≈ radius-sm(8 @ 高~33)
        QPainterPath path;
        path.addRoundedRect(QRectF(rect()), radius, radius);
        p.fillPath(path, kHudBg);
        const QFontMetrics lfm(m_labelFont);
        const int padW = std::max(6, int(std::lround(lfm.height() * 0.7)));
        const int gap  = std::max(4, int(std::lround(lfm.height() * 0.5)));
        p.setFont(m_labelFont);
        p.setPen(kHudText);
        const int labelW = lfm.horizontalAdvance(m_label);
        p.drawText(QRect(padW, 0, labelW, height()), Qt::AlignVCenter | Qt::AlignLeft, m_label);
        if (!m_key.isEmpty()) {
            p.setFont(m_keyFont);
            p.setPen(kTipKey);
            p.drawText(QRect(padW + labelW + gap, 0, width() - padW - labelW - gap, height()),
                       Qt::AlignVCenter | Qt::AlignLeft, m_key);
        }
    }

private:
    QSize preferredSize() const {
        const QFontMetrics lfm(m_labelFont), kfm(m_keyFont);
        const int padW = std::max(6, int(std::lround(lfm.height() * 0.7)));   // 设计 10px@13
        const int padH = std::max(3, int(std::lround(lfm.height() * 0.35)));  // 设计 5px@13
        const int gap  = m_key.isEmpty() ? 0 : std::max(4, int(std::lround(lfm.height() * 0.5)));
        return QSize(padW * 2 + lfm.horizontalAdvance(m_label) + gap +
                         (m_key.isEmpty() ? 0 : kfm.horizontalAdvance(m_key)),
                     std::max(lfm.height(), kfm.height()) + padH * 2);
    }

    QString m_label;
    QString m_key;
    QFont m_labelFont;
    QFont m_keyFont;
};

FloatToolbar::FloatToolbar(QWidget* parent, bool deferInitialTint) : QWidget(parent) {
    setObjectName(QStringLiteral("floatToolbar"));
    setMouseTracking(true);   // 片1:把手 hover 反馈需无按键 move
    // 设计 shadow-3:悬浮工具条投影(blur/offset 按字高派生,适配 DPI);
    // 拖拽中升为 shadow-overlay,参数统一走 applyShadow()。
    m_shadow = new QGraphicsDropShadowEffect(this);
    m_shadow->setColor(QColor(0, 0, 0, 90));
    setGraphicsEffect(m_shadow);
    applyShadow();
    // 全局 QSS 会给 QWidget 涂 surface 底,盖住自绘圆角;本子树背景清零
    // (fs-bar 同法;按钮局部样式随 retint 单独设置,优先级更高)。
    setStyleSheet(QStringLiteral(
        "#floatToolbar, #floatToolbar QWidget { background: transparent; }"));
    setToolTip(qtTrId("拖拽移动 · 双击把手复位"));

    // 默认主题:从调色板近似,宿主 retint 后校正(测试环境无主题服务也可用)。
    m_theme.surface    = palette().color(QPalette::Base);
    m_theme.hairline   = palette().color(QPalette::Mid);
    m_theme.icon       = palette().color(QPalette::WindowText);
    m_theme.iconHover  = palette().color(QPalette::Text);
    m_theme.hoverBg    = palette().color(QPalette::Midlight);
    m_theme.accent     = palette().color(QPalette::Link);   // accent.ink
    m_theme.accentSoft = palette().color(QPalette::Highlight).lighter(175);

    auto* col = new QVBoxLayout(this);
    col->setSpacing(3);   // 设计稿 gap:3px;外边距/把手高在 relayoutMetrics 派生

    addButton(QStringLiteral("fit"), qtTrId("适应窗口"),
              QStringLiteral("Ctrl+0"), QStringLiteral("ftFit"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::fitRequested);
    addButton(QStringLiteral("actual"), qtTrId("实际大小"),
              QStringLiteral("Ctrl+1"), QStringLiteral("ftActual"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::actualRequested);
    addButton(QStringLiteral("zoom-in"), qtTrId("放大"),
              QStringLiteral("Ctrl+="), QStringLiteral("ftZoomIn"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::zoomInRequested);
    addButton(QStringLiteral("zoom-out"), qtTrId("缩小"),
              QStringLiteral("Ctrl+-"), QStringLiteral("ftZoomOut"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::zoomOutRequested);
    addSeparator(col);
    addButton(QStringLiteral("rotate-ccw"), qtTrId("向左旋转 90°"),
              QStringLiteral("Ctrl+L"), QStringLiteral("ftRotateL"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::rotateLeftRequested);
    addButton(QStringLiteral("rotate-cw"), qtTrId("向右旋转 90°"),
              QStringLiteral("Ctrl+R"), QStringLiteral("ftRotateR"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::rotateRightRequested);
    addSeparator(col);
    addButton(QStringLiteral("info"), qtTrId("图像信息"),
              QStringLiteral("Alt+Enter"), QStringLiteral("ftInfo"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::infoRequested);
    addButton(QStringLiteral("fullscreen"), qtTrId("全屏"),
              QStringLiteral("F11"), QStringLiteral("ftFullscreen"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::fullscreenRequested);

    // 片1(S-FLOAT 强调族):按下换 accent 图标(QIcon 无 pressed 专属 mode——
    // MouseOver 在按下期间仍成立,Active 只能表达 hover,故走信号切换)。
    for (int i = 0; i < m_buttons.size(); ++i) {
        connect(m_buttons.at(i), &QToolButton::pressed, this, [this, i] {
            if (i < m_pressIcons.size()) m_buttons.at(i)->setIcon(m_pressIcons.at(i));
        });
        connect(m_buttons.at(i), &QToolButton::released, this, [this, i] {
            if (i < m_idleIcons.size()) m_buttons.at(i)->setIcon(m_idleIcons.at(i));
        });
    }

    m_deferWhileHidden = deferInitialTint;
    m_tintDirty = deferInitialTint;
    relayoutMetrics(deferInitialTint);
}

FloatToolbar::~FloatToolbar() {
    delete m_tip;   // 画布若先析构,QPointer 已置空,delete null 无害
}

QToolButton* FloatToolbar::addButton(const QString& iconId, const QString& label,
                                     const QString& shortcut, const QString& name,
                                     QVBoxLayout* col) {
    auto* b = new QToolButton(this);
    b->setObjectName(name);
    // 文本口径保留「label (shortcut)」(可访问性/既有测试);显示走自绘气泡,
    // 原生 tooltip 由 eventFilter 拦截防双显。
    b->setToolTip(shortcut.isEmpty() ? label
                                     : QStringLiteral("%1 (%2)").arg(label, shortcut));
    b->setAutoRaise(true);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);   // 键盘焦点留在画布
    b->installEventFilter(this);      // 片2:hover 显隐 HUD 气泡
    col->addWidget(b, 0, Qt::AlignHCenter);
    m_buttons.append(b);
    m_iconIds.append(iconId);
    m_labels.append(label);
    m_shortcuts.append(shortcut);
    return b;
}

void FloatToolbar::addSeparator(QVBoxLayout* col) {
    auto* s = new QFrame(this);
    s->setObjectName(QStringLiteral("ftSep"));
    s->setFixedHeight(1);
    m_seps.append(s);
    col->addWidget(s);
}

void FloatToolbar::relayoutMetrics(bool skipRetint) {
    // 设计稿 38px 钮 @13px 基准字 ≈ 2.3×字高;图标 19 ≈ 钮一半。
    const int btn  = std::max(30, int(std::lround(fontMetrics().height() * 2.3)));
    const int icon = int(std::lround(btn * 0.5));
    const int pad  = std::max(4, btn / 7);                     // 设计稿 5~6px
    m_gripH        = std::max(10, int(std::lround(btn * 0.37)));   // 把手区高
    auto* col = static_cast<QVBoxLayout*>(layout());
    col->setContentsMargins(pad, pad + m_gripH, pad, pad);     // 顶部留把手区
    for (int i = 0; i < m_buttons.size(); ++i) {
        QToolButton* b = m_buttons.at(i);
        b->setFixedSize(btn, btn);
        b->setIconSize(QSize(icon, icon));
    }
    for (QWidget* s : m_seps) s->setFixedWidth(std::max(16, int(std::lround(btn * 0.63))));
    applyShadow();     // 投影参数字高派生(FontChange 亦经此重算)
    if (!skipRetint) retint(m_theme);   // 重渲图标 + 按钮样式(圆角随钮径)
    adjustSize();
}

void FloatToolbar::applyShadow() {
    if (!m_shadow) return;
    // 静止 shadow-3;拖拽中升为 shadow-overlay(blur/offset 同步放大)。
    const qreal h = fontMetrics().height();
    const qreal k = m_dragging ? kDragShadowK : 1.0;
    m_shadow->setBlurRadius(h * 1.5 * k);
    m_shadow->setOffset(0, h * 0.25 * k);
}

void FloatToolbar::ensureTinted() {
    m_deferWhileHidden = false;
    if (!m_tintDirty) return;
    m_tintDirty = false;
    applyThemeNow();
}

void FloatToolbar::retint(const Theme& t) {
    m_theme = t;
    if (m_deferWhileHidden && isHidden()) {
        m_tintDirty = true;
        return;
    }
    m_tintDirty = false;
    applyThemeNow();
}

void FloatToolbar::applyThemeNow() {
    const int btn = m_buttons.isEmpty() ? 30 : m_buttons.first()->width();
    const int icon = int(std::lround(btn * 0.5));
    // 设计 .ft-btn 三态:hover=surface-hover 底,active=accent-soft 底(图标转 accent)。
    const QString btnQss = QStringLiteral(
        "QToolButton{border:none;background:transparent;border-radius:%1px;}"
        "QToolButton:hover{background:%2;}"
        "QToolButton:pressed{background:%3;}")
        .arg(std::max(4, btn / 6))
        .arg(m_theme.hoverBg.name(QColor::HexArgb))
        .arg(m_theme.accentSoft.name(QColor::HexArgb));
    m_idleIcons.clear();
    m_pressIcons.clear();
    for (int i = 0; i < m_buttons.size(); ++i) {
        // 常态复合图标:Normal=TextMuted、Active=Text(autoRaise+MouseOver 由 style
        // 自动选 Active → hover 增亮);按下另换 accent 单色(pressed 信号切换)。
        QIcon idle;
        idle.addPixmap(IconRepository::pixmap(m_iconIds.at(i), m_theme.icon, icon),
                       QIcon::Normal);
        idle.addPixmap(IconRepository::pixmap(m_iconIds.at(i), m_theme.iconHover, icon),
                       QIcon::Active);
        m_idleIcons.append(idle);
        m_pressIcons.append(IconRepository::icon(m_iconIds.at(i), m_theme.accent, icon));
        m_buttons.at(i)->setIcon(m_buttons.at(i)->isDown() ? m_pressIcons.at(i)
                                                           : m_idleIcons.at(i));
        m_buttons.at(i)->setStyleSheet(btnQss);
    }
    for (QWidget* s : m_seps)
        s->setStyleSheet(QStringLiteral("background:%1;border:none;")
                             .arg(m_theme.hairline.name(QColor::HexArgb)));
    update();
}

int FloatToolbar::edgeMargin() const {
    // 注:留白至少容纳投影外扩(blur+offset),贴边时阴影不被视口裁掉。
    // 1.75×字高 ≈ blur(1.5h)+offset(0.25h),兼作设计稿 8px 视觉留白;
    // 拖拽中随升影同源放大(复核修正 Codex 低:钳制曾只留静止口径)。
    const qreal k = m_dragging ? kDragShadowK : 1.0;
    return std::max(6, int(std::lround(fontMetrics().height() * 1.75 * k)));
}

QPoint FloatToolbar::clampedTo(const QRect& area, QPoint p) const {
    const int m = edgeMargin();
    p.setX(std::clamp(p.x(), m, std::max(m, area.width()  - width()  - m)));
    p.setY(std::clamp(p.y(), m, std::max(m, area.height() - height() - m)));
    return p;
}

void FloatToolbar::relayout() {
    ensureTinted();
    QWidget* p = parentWidget();
    if (!p) return;
    adjustSize();
    QPoint pos;
    if (m_hasCustomPos) {
        pos = QPoint(int(std::lround(m_rel.x() * std::max(0, p->width()  - width()))),
                     int(std::lround(m_rel.y() * std::max(0, p->height() - height()))));
    } else {
        // 默认位:画布左缘、垂直居中(设计稿 left:18px @13px ≈ 1.1×字高)。
        pos = QPoint(int(std::lround(fontMetrics().height() * 1.1)),
                     (p->height() - height()) / 2);
    }
    move(clampedTo(p->rect(), pos));
}

void FloatToolbar::setRelativePos(QPointF rel) {
    if (rel.x() < 0 || rel.y() < 0) {
        m_hasCustomPos = false;
        m_rel = QPointF(-1, -1);
    } else {
        m_hasCustomPos = true;
        m_rel = QPointF(std::clamp(rel.x(), 0.0, 1.0), std::clamp(rel.y(), 0.0, 1.0));
    }
    relayout();
}

QPointF FloatToolbar::relativePos() const { return m_hasCustomPos ? m_rel : QPointF(-1, -1); }

QRect FloatToolbar::gripRect() const {
    const int pad = std::max(4, height() / 40);
    return QRect(pad, pad, width() - pad * 2, m_gripH);
}

QWidget* FloatToolbar::tipBubbleForTest() const { return m_tip; }

void FloatToolbar::showTipFor(QToolButton* b) {
    QWidget* canvas = parentWidget();
    const int i = m_buttons.indexOf(b);
    if (!canvas || i < 0 || i >= m_labels.size()) return;
    if (!m_tip) m_tip = new FloatToolbarTip(canvas);
    m_tip->setContent(m_labels.at(i), m_shortcuts.at(i), font());
    // 设计:右弹(left:100%+10px);条拖到画布右半区时左弹避出画布。
    const int gap = std::max(6, int(std::lround(fontMetrics().height() * 0.6)));
    const bool flipLeft = (x() + width() / 2) > canvas->width() / 2;
    int tx = flipLeft ? (x() - gap - m_tip->width()) : (geometry().right() + 1 + gap);
    const QPoint bc = b->mapTo(canvas, QPoint(b->width() / 2, b->height() / 2));
    int ty = bc.y() - m_tip->height() / 2;
    tx = std::clamp(tx, 0, std::max(0, canvas->width() - m_tip->width()));
    ty = std::clamp(ty, 0, std::max(0, canvas->height() - m_tip->height()));
    m_tip->move(tx, ty);
    m_tip->raise();
    m_tip->show();
    // 复核修正(Codex 低):窗口失活(键盘切走,鼠标不动)不会给按钮发 Leave,
    // 气泡残留——顶层装 filter 拦 WindowDeactivate 收起(重复安装安全)。
    if (QWidget* top = window()) top->installEventFilter(this);
}

void FloatToolbar::hideTip() {
    if (m_tip) m_tip->hide();
}

bool FloatToolbar::eventFilter(QObject* o, QEvent* e) {
    if (o == window() && e->type() == QEvent::WindowDeactivate) {
        hideTip();   // 失活收气泡(复核修正 Codex 低)
        // 确认轮修正(Codex 中):Alt+Tab 丢捕获且鼠标停在条外时,无后续
        // move 送达本条——失活即收尾拖拽(条内无键 move 路径保留作兜底)。
        if (m_dragging) finishDrag(mapFromGlobal(QCursor::pos()));
        return QWidget::eventFilter(o, e);
    }
    auto* b = qobject_cast<QToolButton*>(o);
    if (b && m_buttons.contains(b)) {
        switch (e->type()) {
            case QEvent::Enter:   showTipFor(b); break;
            case QEvent::Leave:
            case QEvent::Hide:    hideTip(); break;
            case QEvent::ToolTip: return true;   // 原生 tooltip 让位自绘 HUD 气泡
            default: break;
        }
    }
    return QWidget::eventFilter(o, e);
}

void FloatToolbar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal radius = std::max(8.0, height() * 0.032);   // ≈ radius-lg(14 @ 高~430)
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    painter.fillPath(path, m_theme.surface);
    painter.setPen(QPen(m_theme.hairline, 1));
    painter.drawPath(path);
    // 把手:2×3 点阵(可供性提示),色取图标弱化;hover 时垫 surface-hover 底
    // 并增亮点色(设计 .ft-grip:hover{color:text-muted;background:surface-hover})。
    const QRect g = gripRect();
    if (m_gripHover && !m_dragging) {
        QPainterPath gp;
        gp.addRoundedRect(QRectF(g), g.height() * 0.28, g.height() * 0.28);
        painter.fillPath(gp, m_theme.hoverBg);
    }
    QColor dot = (m_gripHover || m_dragging) ? m_theme.iconHover : m_theme.icon;
    dot.setAlpha(m_dragging ? 220 : (m_gripHover ? 200 : 130));
    painter.setPen(Qt::NoPen);
    painter.setBrush(dot);
    const qreal r = std::max(1.0, g.height() * 0.09);
    const qreal cy1 = g.center().y() - g.height() * 0.16;
    const qreal cy2 = g.center().y() + g.height() * 0.16;
    for (int i = -1; i <= 1; ++i) {
        const qreal cx = g.center().x() + i * g.height() * 0.36;
        painter.drawEllipse(QPointF(cx, cy1), r, r);
        painter.drawEllipse(QPointF(cx, cy2), r, r);
    }
}

void FloatToolbar::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {   // 非按钮区(按钮自行消费):整条起拖
        m_dragging = true;
        m_dragOffset = e->pos();
        setCursor(Qt::ClosedHandCursor);
        applyShadow();   // 拖拽升影(shadow-overlay)
        // 确认轮修正(Codex 低):升影即刻生效而拖拽口径钳制曾迟到首个 move——
        // 贴边按住阶段裁影、首移补钳跳变。按下同步重钳,并等量校正抓点偏移,
        // 之后 move 的跟手数学与钳制口径自洽。
        if (QWidget* p = parentWidget()) {
            const QPoint from = pos();
            const QPoint to = clampedTo(p->rect(), from);   // edgeMargin 已按拖拽口径
            if (to != from) {
                move(to);
                m_dragOffset -= (to - from);
            }
        }
        // 确认轮修正(Codex 中):丢捕获收尾曾只靠「条内首个无键 move」,鼠标
        // 停在条外则永不触发——起拖即装顶层过滤器,失活立即收尾(重复安装安全)。
        if (QWidget* top = window()) top->installEventFilter(this);
        hideTip();       // 拖拽中不留残影气泡
        update();   // 把手点阵加深
        e->accept();
        return;
    }
    QWidget::mousePressEvent(e);
}

void FloatToolbar::mouseMoveEvent(QMouseEvent* e) {
    if (m_dragging && !(e->buttons() & Qt::LeftButton)) {
        // 复核修正(Codex 中):拖拽期失活(Alt+Tab)并在别的窗口松开,release
        // 不达本条,m_dragging 卡死——首个无按键 move 视为拖拽收尾。
        finishDrag(e->pos());
        e->accept();
        return;
    }
    if (m_dragging && parentWidget()) {
        const QPoint target = mapToParent(e->pos()) - m_dragOffset;
        move(clampedTo(parentWidget()->rect(), target));
        e->accept();
        return;
    }
    // 无按键滑过(mouse tracking):把手 hover 反馈(抓手光标 + 点阵增亮)。
    const bool over = gripRect().contains(e->pos());
    if (over != m_gripHover) {
        m_gripHover = over;
        if (over) setCursor(Qt::OpenHandCursor); else unsetCursor();
        update();
    }
    QWidget::mouseMoveEvent(e);
}

void FloatToolbar::finishDrag(QPoint pos) {
    m_dragging = false;
    applyShadow();   // 释放落回 shadow-3
    // 落点仍在把手上则保持抓手可供性,否则还原默认光标。
    m_gripHover = gripRect().contains(pos);
    if (m_gripHover) setCursor(Qt::OpenHandCursor); else unsetCursor();
    update();
    if (QWidget* p = parentWidget()) {
        const int spanX = std::max(1, p->width()  - width());
        const int spanY = std::max(1, p->height() - height());
        // 父恰好不大于条时 span 退化为 1,比值可能越出 [0,1]:钳回语义域。
        m_rel = QPointF(std::clamp(double(x()) / spanX, 0.0, 1.0),
                        std::clamp(double(y()) / spanY, 0.0, 1.0));
        m_hasCustomPos = true;
        emit placementChanged();
    }
}

void FloatToolbar::mouseReleaseEvent(QMouseEvent* e) {
    if (m_dragging && e->button() == Qt::LeftButton) {
        finishDrag(e->pos());
        e->accept();
        return;
    }
    QWidget::mouseReleaseEvent(e);
}

void FloatToolbar::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && gripRect().contains(e->pos())) {
        m_hasCustomPos = false;
        m_rel = QPointF(-1, -1);
        m_dragging = false;
        applyShadow();
        relayout();
        emit placementChanged();
        e->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}

void FloatToolbar::leaveEvent(QEvent* e) {
    if (m_gripHover) {
        m_gripHover = false;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(e);
}

void FloatToolbar::moveEvent(QMoveEvent* e) {
    // 复核修正(Codex 低):气泡位置只在按钮 Enter 时算,条重排/移动后
    // 会悬空分离——任何位移一律收起(下次 hover 重弹)。
    hideTip();
    QWidget::moveEvent(e);
}

void FloatToolbar::resizeEvent(QResizeEvent* e) {
    hideTip();
    QWidget::resizeEvent(e);
}

void FloatToolbar::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) {
        const bool defer = m_deferWhileHidden && isHidden();
        if (defer) m_tintDirty = true;
        relayoutMetrics(defer);
        if (!defer) relayout();
    }
}

bool FloatToolbar::event(QEvent* e) {
    if (e->type() == QEvent::Show) ensureTinted();
    if (e->type() == QEvent::UngrabMouse && m_dragging)
        finishDrag(mapFromGlobal(QCursor::pos()));
    const bool handled = QWidget::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) {
        if (m_deferWhileHidden && isHidden()) m_tintDirty = true;
        else retint(m_theme);
    }
    return handled;
}

}  // namespace janus::ui
