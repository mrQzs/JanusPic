#include <QCoreApplication>
#include "NavEdgeArrow.h"
#include "janus/uikit/IconRepository.h"
#include <QPainter>
#include <QPen>
#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

NavEdgeArrow::NavEdgeArrow(Direction dir, QWidget* parent)
    : QAbstractButton(parent), m_dir(dir) {
    const bool prev = (dir == Direction::Prev);
    setObjectName(prev ? QStringLiteral("navPrevArrow")
                       : QStringLiteral("navNextArrow"));
    setToolTip(prev ? qtTrId("上一张 (←)") : qtTrId("下一张 (→)"));
    setAccessibleName(prev ? qtTrId("上一张") : qtTrId("下一张"));
    setCursor(Qt::PointingHandCursor);
    // 品牌双色(logo 青/品红),恒定不随主题;底盘未 retint 前以调色板近似
    // (无主题服务的测试等),避免画出无效色。
    m_glyph = prev ? QColor(0x21, 0xd3, 0xef) : QColor(0xed, 0x6e, 0xf3);
    m_theme.surface  = palette().color(QPalette::Window);
    m_theme.hover    = palette().color(QPalette::Midlight);
    m_theme.hairline = palette().color(QPalette::Mid);
}

void NavEdgeArrow::retint(const Theme& t) {
    m_theme = t;
    update();
}

QSize NavEdgeArrow::sizeHint() const {
    // 圆钮直径由字高派生(默认字号约 32px),随 DPI/字号缩放不写死。
    const int d = std::max(28, fontMetrics().height() * 2);
    return {d, d};
}

void NavEdgeArrow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(m_theme.hairline, 1.0));
    p.setBrush(m_hover ? m_theme.hover : m_theme.surface);
    p.drawEllipse(QRectF(0.5, 0.5, width() - 1.0, height() - 1.0));

    // chevron-down 旋转成左/右(屏幕坐标系正角顺时针:南→西=左,南→东=右);
    // 每次绘制按当前 DPR 取图(F16/P58)。
    const int side = std::max(12, fontMetrics().height());
    const QPixmap chev = IconRepository::pixmap(QStringLiteral("chevron-down"),
                                                m_glyph, side);
    p.translate(width() / 2.0, height() / 2.0);
    p.rotate(m_dir == Direction::Prev ? 90 : -90);
    const QSizeF ls = chev.deviceIndependentSize();
    p.drawPixmap(QPointF(-ls.width() / 2.0, -ls.height() / 2.0), chev);
}

void NavEdgeArrow::enterEvent(QEnterEvent* e) {
    QAbstractButton::enterEvent(e);
    m_hover = true;
    update();
}

void NavEdgeArrow::leaveEvent(QEvent* e) {
    QAbstractButton::leaveEvent(e);
    m_hover = false;
    update();
}

}  // namespace janus::ui
