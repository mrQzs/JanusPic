#include "DockToggleHandle.h"

#include "janus/ui/IconRepository.h"

#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <algorithm>

namespace janus::ui {

DockToggleHandle::DockToggleHandle(QWidget* parent) : QAbstractButton(parent) {
    setObjectName(QStringLiteral("dockToggle"));
    setToolTip(QStringLiteral("显示/隐藏缩略图栏"));
    setAccessibleName(QStringLiteral("显示/隐藏缩略图栏"));
    setCursor(Qt::PointingHandCursor);
    // 未 retint 前(无主题服务的测试等)以调色板近似,避免画出无效色。
    m_theme.surface  = palette().color(QPalette::Window);
    m_theme.hover    = palette().color(QPalette::Midlight);
    m_theme.hairline = palette().color(QPalette::Mid);
    m_theme.icon     = palette().color(QPalette::WindowText);
}

void DockToggleHandle::retint(const Theme& t) {
    m_theme = t;
    update();
}

void DockToggleHandle::setCollapsed(bool collapsed) {
    if (m_collapsed == collapsed) return;
    m_collapsed = collapsed;
    update();
}

QSize DockToggleHandle::sizeHint() const {
    // 由字高派生(设计稿 46×18 @ 默认字号),随 DPI/字号缩放不写死。
    const int h = std::max(14, fontMetrics().height() + 3);
    return {h * 5 / 2, h};
}

void DockToggleHandle::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // 圆角矩形向下探出一个圆角半径,底边被控件矩形裁掉 → 顶部圆角、无下边线,
    // 左右边线直达底缘(对齐设计稿 border-bottom:0 + 顶部 radius)。
    const qreal rad = height() / 3.0;
    QPainterPath path;
    path.addRoundedRect(QRectF(0.5, 0.5, width() - 1.0, height() + rad), rad, rad);
    p.fillPath(path, m_hover ? m_theme.hover : m_theme.surface);
    p.setPen(QPen(m_theme.hairline, 1.0));
    p.drawPath(path);

    // 箭头:展开朝下,收起旋转 180° 朝上;每次绘制按当前 DPR 取图(F16/P58)。
    const int side = std::max(10, fontMetrics().height() - 3);
    const QPixmap chev =
        IconRepository::pixmap(QStringLiteral("chevron-down"), m_theme.icon, side);
    p.translate(width() / 2.0, height() / 2.0);
    if (m_collapsed) p.rotate(180);
    const QSizeF ls = chev.deviceIndependentSize();
    p.drawPixmap(QPointF(-ls.width() / 2.0, -ls.height() / 2.0), chev);
}

void DockToggleHandle::enterEvent(QEnterEvent* e) {
    QAbstractButton::enterEvent(e);
    m_hover = true;
    update();
}

void DockToggleHandle::leaveEvent(QEvent* e) {
    QAbstractButton::leaveEvent(e);
    m_hover = false;
    update();
}

}  // namespace janus::ui
