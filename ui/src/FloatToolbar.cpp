#include "FloatToolbar.h"

#include "janus/ui/IconRepository.h"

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

FloatToolbar::FloatToolbar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("floatToolbar"));
    // 设计 shadow-3:悬浮工具条投影(blur/offset 按字高派生,适配 DPI)。
    auto* shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(fontMetrics().height() * 3 / 2);
    shadow->setOffset(0, fontMetrics().height() / 4);
    shadow->setColor(QColor(0, 0, 0, 90));
    setGraphicsEffect(shadow);
    // 全局 QSS 会给 QWidget 涂 surface 底,盖住自绘圆角;本子树背景清零
    // (fs-bar 同法;按钮局部样式随 retint 单独设置,优先级更高)。
    setStyleSheet(QStringLiteral(
        "#floatToolbar, #floatToolbar QWidget { background: transparent; }"));
    setToolTip(QStringLiteral("拖拽移动 · 双击把手复位"));

    // 默认主题:从调色板近似,宿主 retint 后校正(测试环境无主题服务也可用)。
    m_theme.surface   = palette().color(QPalette::Base);
    m_theme.hairline  = palette().color(QPalette::Mid);
    m_theme.icon      = palette().color(QPalette::WindowText);
    m_theme.iconHover = palette().color(QPalette::Text);
    m_theme.hoverBg   = palette().color(QPalette::Midlight);

    auto* col = new QVBoxLayout(this);
    col->setSpacing(3);   // 设计稿 gap:3px;外边距/把手高在 relayoutMetrics 派生

    addButton(QStringLiteral("fit"), QStringLiteral("适应窗口 (Ctrl+0)"),
              QStringLiteral("ftFit"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::fitRequested);
    addButton(QStringLiteral("actual"), QStringLiteral("实际大小 (Ctrl+1)"),
              QStringLiteral("ftActual"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::actualRequested);
    addButton(QStringLiteral("zoom-in"), QStringLiteral("放大 (Ctrl+=)"),
              QStringLiteral("ftZoomIn"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::zoomInRequested);
    addButton(QStringLiteral("zoom-out"), QStringLiteral("缩小 (Ctrl+-)"),
              QStringLiteral("ftZoomOut"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::zoomOutRequested);
    addSeparator(col);
    addButton(QStringLiteral("rotate-ccw"), QStringLiteral("向左旋转 90° (Ctrl+L)"),
              QStringLiteral("ftRotateL"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::rotateLeftRequested);
    addButton(QStringLiteral("rotate-cw"), QStringLiteral("向右旋转 90° (Ctrl+R)"),
              QStringLiteral("ftRotateR"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::rotateRightRequested);
    addSeparator(col);
    addButton(QStringLiteral("info"), QStringLiteral("图像信息 (Alt+Enter)"),
              QStringLiteral("ftInfo"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::infoRequested);
    addButton(QStringLiteral("fullscreen"), QStringLiteral("全屏 (F11)"),
              QStringLiteral("ftFullscreen"), col);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FloatToolbar::fullscreenRequested);

    relayoutMetrics();
}

QToolButton* FloatToolbar::addButton(const QString& iconId, const QString& tip,
                                     const QString& name, QVBoxLayout* col) {
    auto* b = new QToolButton(this);
    b->setObjectName(name);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);   // 键盘焦点留在画布
    col->addWidget(b, 0, Qt::AlignHCenter);
    m_buttons.append(b);
    m_iconIds.append(iconId);
    return b;
}

void FloatToolbar::addSeparator(QVBoxLayout* col) {
    auto* s = new QFrame(this);
    s->setObjectName(QStringLiteral("ftSep"));
    s->setFixedHeight(1);
    m_seps.append(s);
    col->addWidget(s);
}

void FloatToolbar::relayoutMetrics() {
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
    retint(m_theme);   // 重渲图标 + 按钮样式(圆角随钮径)
    adjustSize();
}

void FloatToolbar::retint(const Theme& t) {
    m_theme = t;
    const int btn = m_buttons.isEmpty() ? 30 : m_buttons.first()->width();
    const int icon = int(std::lround(btn * 0.5));
    const QString btnQss = QStringLiteral(
        "QToolButton{border:none;background:transparent;border-radius:%1px;}"
        "QToolButton:hover{background:%2;}"
        "QToolButton:pressed{background:%3;}")
        .arg(std::max(4, btn / 6))
        .arg(m_theme.hoverBg.name(QColor::HexArgb))
        .arg(m_theme.hoverBg.darker(108).name(QColor::HexArgb));
    for (int i = 0; i < m_buttons.size(); ++i) {
        m_buttons.at(i)->setIcon(IconRepository::icon(m_iconIds.at(i), m_theme.icon, icon));
        m_buttons.at(i)->setStyleSheet(btnQss);
    }
    for (QWidget* s : m_seps)
        s->setStyleSheet(QStringLiteral("background:%1;border:none;")
                             .arg(m_theme.hairline.name(QColor::HexArgb)));
    update();
}

int FloatToolbar::edgeMargin() const {
    // 注:留白至少容纳投影外扩(blur+offset),贴边时阴影不被视口裁掉。
    // 1.75×字高 ≈ blur(1.5h)+offset(0.25h),兼作设计稿 8px 视觉留白。
    return std::max(6, int(std::lround(fontMetrics().height() * 1.75)));
}

QPoint FloatToolbar::clampedTo(const QRect& area, QPoint p) const {
    const int m = edgeMargin();
    p.setX(std::clamp(p.x(), m, std::max(m, area.width()  - width()  - m)));
    p.setY(std::clamp(p.y(), m, std::max(m, area.height() - height() - m)));
    return p;
}

void FloatToolbar::relayout() {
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

void FloatToolbar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal radius = std::max(8.0, height() * 0.032);   // ≈ radius-lg(14 @ 高~430)
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    painter.fillPath(path, m_theme.surface);
    painter.setPen(QPen(m_theme.hairline, 1));
    painter.drawPath(path);
    // 把手:2×3 点阵(可供性提示),色取图标弱化。
    const QRect g = gripRect();
    QColor dot = m_theme.icon; dot.setAlpha(m_dragging ? 220 : 130);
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
        update();   // 把手点阵加深
        e->accept();
        return;
    }
    QWidget::mousePressEvent(e);
}

void FloatToolbar::mouseMoveEvent(QMouseEvent* e) {
    if (m_dragging && parentWidget()) {
        const QPoint target = mapToParent(e->pos()) - m_dragOffset;
        move(clampedTo(parentWidget()->rect(), target));
        e->accept();
        return;
    }
    QWidget::mouseMoveEvent(e);
}

void FloatToolbar::mouseReleaseEvent(QMouseEvent* e) {
    if (m_dragging && e->button() == Qt::LeftButton) {
        m_dragging = false;
        unsetCursor();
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
        relayout();
        emit placementChanged();
        e->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}

void FloatToolbar::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) { relayoutMetrics(); relayout(); }
}

bool FloatToolbar::event(QEvent* e) {
    // DevicePixelRatioChange 不经 changeEvent 派发,须在 event() 拦截(F16/P58):
    // 跨屏/热插拔更高 DPI 屏时 retint 重渲图标令 IconRepository 按新最高屏 DPR
    // 供给保持锐利;尺寸系字高派生跨 DPR 稳定,故只重着色无需重排。
    const bool handled = QWidget::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) retint(m_theme);
    return handled;
}

}  // namespace janus::ui
