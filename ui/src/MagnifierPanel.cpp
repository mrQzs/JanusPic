#include "MagnifierPanel.h"

#include "janus/core/OklchColor.h"

#include <QPainter>
#include <QPaintEvent>
#include <QPen>

#include <algorithm>

namespace janus::ui {

MagnifierPanel::MagnifierPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("magnifierPanel"));   // 宿主经 objectName 观察显隐
    // 点击穿透:鼠标事件落到主视图,悬停追踪不被面板挡断(与 AerialOverlay 可点不同)。
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::NoFocus);
    // 方形面板,尺寸按字高派生(适配 1080p/4K,不写死像素)。
    const int edge = std::max(160, fontMetrics().height() * 11);
    resize(edge, edge);
}

void MagnifierPanel::setSource(const QImage& shown) {
    m_shown = shown;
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

void MagnifierPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QRect r = rect();
    p.fillRect(r, QColor(0, 0, 0, 160));   // 深底(越界/空图兜底)

    if (!m_shown.isNull()) {
        const QRect imgRect(QPoint(0, 0), m_shown.size());
        // 面板中心对应 m_center;每侧需 halfSrc 个源像素铺满半个面板。+1 容整数余量。
        const int halfSrc = r.width() / (2 * m_zoom) + 1;
        const QRect want(m_center.x() - halfSrc, m_center.y() - halfSrc,
                         2 * halfSrc, 2 * halfSrc);
        const QRect src = want.intersected(imgRect);
        if (!src.isEmpty()) {
            // 目标矩形:把 src 按 zoom 放大,并平移使 m_center 落在面板中心
            // (near-edge 时 src 被裁,dst 随之偏移,聚焦点始终对准中心)。
            const QPoint c = r.center();
            const QRect dst(c.x() + (src.x() - m_center.x()) * m_zoom,
                            c.y() + (src.y() - m_center.y()) * m_zoom,
                            src.width() * m_zoom, src.height() * m_zoom);
            p.setClipRect(r);
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);   // 像素级清晰,便于审片
            p.drawImage(dst, m_shown, src);
        }
    }

    // 准星:品牌青,过中心的十字(中间留小缺口,露出被测像素)。跨主题恒定语义锚点。
    const QColor cyan = core::oklchToSrgb(0.66, 0.115, 220.0);
    QColor line = cyan; line.setAlpha(210);
    p.setPen(QPen(line, 1));
    const QPoint c = r.center();
    const int gap = std::max(3, r.width() / 24);
    p.drawLine(c.x(), r.top(), c.x(), c.y() - gap);
    p.drawLine(c.x(), c.y() + gap, c.x(), r.bottom());
    p.drawLine(r.left(), c.y(), c.x() - gap, c.y());
    p.drawLine(c.x() + gap, c.y(), r.right(), c.y());

    // 1px 浅边框区分浮层范围(同 AerialOverlay)。
    p.setPen(QPen(QColor(255, 255, 255, 60), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r.adjusted(0, 0, -1, -1));
}

}  // namespace janus::ui
