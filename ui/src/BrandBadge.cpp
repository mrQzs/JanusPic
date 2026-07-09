#include "BrandBadge.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>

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
    const QSize phys = QSize(s, s) * dpr;
    QPixmap composed(phys);
    composed.fill(Qt::transparent);
    {
        QPainter p(&composed);
        p.setRenderHint(QPainter::Antialiasing);
        // 片1 Codex 复核中级:logo.png 中缝/内孔为透明像素,旧菜单栏 surface
        // 底色恰好衬出隔离环;渐变顶栏下青半环会没入同色背景。按设计稿 .logo
        // (中缝/内圈取 var(--surface))以 surface 圆盘垫底:盘径 0.82 边,
        // 边缘藏在不透明外环(外缘≈0.87 边)之下不外露;色取调色板 Window
        // (=Surface 令牌),PaletteChange 时重渲随主题。
        p.setPen(Qt::NoPen);
        p.setBrush(palette().color(QPalette::Window));
        const qreal d = phys.width() * 0.82;
        const qreal off = (phys.width() - d) / 2.0;
        p.drawEllipse(QRectF(off, off, d, d));
        p.drawPixmap(0, 0, m_logoSource.scaled(phys, Qt::KeepAspectRatio,
                                               Qt::SmoothTransformation));
    }
    composed.setDevicePixelRatio(dpr);
    m_logo->setPixmap(composed);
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
    // PaletteChange:垫盘色取自调色板 Window(=Surface 令牌),主题切换重渲。
    if (e->type() == QEvent::FontChange || e->type() == QEvent::PaletteChange)
        relayoutLogo();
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
