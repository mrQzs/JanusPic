#include "BrandLogo.h"

#include <QPainter>

namespace janus::ui {

BrandLogo::BrandLogo(Variant variant, int side, QWidget* parent)
    : QWidget(parent),
      m_variant(variant),
      m_source(variant == Variant::Metal ? QStringLiteral(":/janus/brand/logo-metal.png")
                                         : QStringLiteral(":/janus/brand/logo.png")) {
    setAccessibleName(QStringLiteral("JanusPic"));
    // 无 Q_OBJECT 的 QWidget 子类会被全局 QSS 当普通 QWidget 铺底(WA_StyledBackground),
    // 在品牌面板渐变上露出方块;透明底让 Logo 直接落在所在底色上。
    setStyleSheet(QStringLiteral("background: transparent;"));
    setFixedSize(side, side);
}

void BrandLogo::paintEvent(QPaintEvent*) {
    if (m_source.isNull()) return;
    const qreal dpr = devicePixelRatioF();
    const QSize px = (QSizeF(size()) * dpr).toSize();
    if (m_cache.isNull() || m_cacheDpr != dpr || m_cacheSize != px) {
        m_cache = m_source.scaled(px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        m_cache.setDevicePixelRatio(dpr);
        m_cacheDpr = dpr;
        m_cacheSize = px;
    }
    QPainter p(this);
    const QSizeF logical = QSizeF(m_cache.size()) / dpr;
    p.drawPixmap(QPointF((width() - logical.width()) / 2.0,
                         (height() - logical.height()) / 2.0), m_cache);
}

}  // namespace janus::ui
