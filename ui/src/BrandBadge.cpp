#include "BrandBadge.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>

#include <algorithm>

namespace janus::ui {

BrandBadge::BrandBadge(QWidget* parent)
    : QWidget(parent),
      m_logoSource(QStringLiteral(":/janus/brand/logo.png")) {
    setObjectName(QStringLiteral("brandBadge"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 0, 8, 0);
    row->setSpacing(0);   // 字标 Janus|Pic 紧贴;logo 与字标间距单独加

    m_logo = new QLabel(this);
    m_logo->setObjectName(QStringLiteral("brandLogo"));   // 品牌图,relayoutLogo 按尺寸/DPR 缩放
    m_logo->setAlignment(Qt::AlignCenter);

    // 渐变顶栏(app.html .wordmark{color:#fff}):字标恒白,不随明暗主题。
    m_janus = new QLabel(QStringLiteral("Janus"), this);
    m_janus->setObjectName(QStringLiteral("brandJanus"));
    m_janus->setStyleSheet(QStringLiteral("font-weight:500; color:#fff;"));
    m_pic = new QLabel(QStringLiteral("Pic"), this);
    m_pic->setObjectName(QStringLiteral("brandPic"));
    m_pic->setStyleSheet(QStringLiteral("font-weight:800; color:#fff;"));

    row->addWidget(m_logo);
    row->addSpacing(7);     // logo 与字标间距
    row->addWidget(m_janus);
    row->addWidget(m_pic);

    relayoutLogo();
}

void BrandBadge::relayoutLogo() {
    if (!m_logo) return;
    const int s = std::max(12, fontMetrics().height() + 2);   // 由字高派生,随 DPI/字号缩放
    m_logo->setFixedSize(s, s);
    // 物理像素级缩放 + DPR 标记,HiDPI 下保持锐利(源图 512px,足够 4K 标题栏)。
    const qreal dpr = devicePixelRatioF();
    QPixmap px = m_logoSource.scaled(QSize(s, s) * dpr, Qt::KeepAspectRatio,
                                     Qt::SmoothTransformation);
    px.setDevicePixelRatio(dpr);
    m_logo->setPixmap(px);
}

QString BrandBadge::wordmark() const {
    return (m_janus ? m_janus->text() : QString())
         + (m_pic ? m_pic->text() : QString());
}

int BrandBadge::logoSide() const { return m_logo ? m_logo->width() : 0; }

QPixmap BrandBadge::logoPixmap() const {
    return m_logo ? m_logo->pixmap() : QPixmap();
}

void BrandBadge::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) relayoutLogo();
}

bool BrandBadge::event(QEvent* e) {
    // DevicePixelRatioChange 不经 changeEvent 派发(QWidget::event 内部消化后 break),
    // 原先挂在 changeEvent 里是死代码;须在 event() 拦截:跨屏/热插拔更高 DPI 屏时
    // 按新 devicePixelRatioF() 重渲 logo 保持锐利(F16/P58)。
    const bool handled = QWidget::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) relayoutLogo();
    return handled;
}

}  // namespace janus::ui
