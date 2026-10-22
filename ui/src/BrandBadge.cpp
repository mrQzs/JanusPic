#include "BrandBadge.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>

#include <algorithm>

namespace janus::ui {

BrandBadge::BrandBadge(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("brandBadge"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 0, 12, 0);   // B2-12:左 10、菜单前 12
    row->setSpacing(0);

    m_logo = new QLabel(this);
    m_logo->setObjectName(QStringLiteral("brandLogo"));   // 徽标,relayoutLogo 按尺寸/DPR 缩放
    m_logo->setAlignment(Qt::AlignCenter);

    // 字色/字重由全局 QSS 给(#brandJanus bar.ink 600、#brandSub bar.ink2 12px)。
    m_janus = new QLabel(QStringLiteral("JanusPic"), this);
    m_janus->setObjectName(QStringLiteral("brandJanus"));
    m_sub = new QLabel(localizedSubName(), this);
    m_sub->setObjectName(QStringLiteral("brandSub"));
    m_sub->setVisible(!m_sub->text().isEmpty());

    row->addWidget(m_logo);
    row->addSpacing(8);
    row->addWidget(m_janus);
    if (m_sub->isVisibleTo(this)) row->addSpacing(8);
    row->addWidget(m_sub);

    relayoutLogo();
}

void BrandBadge::setBadgeColors(const QColor& disc, const QColor& ring) {
    if (disc == m_disc && ring == m_ring) return;
    m_disc = disc;
    m_ring = ring;
    relayoutLogo();
}

void BrandBadge::relayoutLogo() {
    if (!m_logo) return;
    // 设计 26px @ 13px 字号(字高≈18):由字高派生,随 DPI/字号缩放。
    const int s = std::max(16, fontMetrics().height() + 8);
    m_logo->setFixedSize(s, s);
    m_logo->setPixmap(composeBadge(s, devicePixelRatioF(), m_disc, m_ring));
}

QPixmap BrandBadge::composeBadge(int side, qreal dpr, const QColor& disc,
                                 const QColor& ring) {
    // 物理像素级缩放 + DPR 标记,HiDPI 下保持锐利(源图 512px,足够 4K 标题栏)。
    // QImage 而非 QPixmap:函数内静态对象在 QGuiApplication 析构后才销毁。
    static const QImage source(QStringLiteral(":/janus/brand/logo.png"));
    const QSize phys = QSize(side, side) * dpr;
    QPixmap composed(phys);
    composed.fill(Qt::transparent);
    {
        QPainter p(&composed);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        // 圆底略小于格子,下方留出投影:两层渐弱的偏移椭圆近似柔和阴影
        // (一次性画进位图,运行时零开销)。
        const qreal ringW = dpr;
        const qreal d = phys.width() - 2.0 * dpr;
        const QRectF discRect((phys.width() - d) / 2.0, dpr * 0.4, d, d);
        const bool darkDisc = disc.lightness() < 128;
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 2; ++i) {
            QColor sh(0, 0, 0, darkDisc ? (i ? 70 : 110) : (i ? 26 : 44));
            p.setBrush(sh);
            p.drawEllipse(discRect.translated(0, dpr * (0.8 + 0.6 * i))
                              .adjusted(-0.3 * dpr * i, 0, 0.3 * dpr * i, 0.2 * dpr * i));
        }
        // 中性圆底 + 1px 细圈(扁平 Logo 同色瓣在金属栏上对比不足)。
        p.setPen(QPen(ring, ringW));
        p.setBrush(disc);
        p.drawEllipse(discRect.adjusted(ringW / 2, ringW / 2, -ringW / 2, -ringW / 2));
        // 受光:圆圈上半一道亮弧(光源在左上,与金属栏高光同向)。
        QColor lit(255, 255, 255, darkDisc ? 70 : 200);
        p.setPen(QPen(lit, ringW, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawArc(discRect.adjusted(ringW, ringW, -ringW, -ringW), 40 * 16, 110 * 16);
        // Logo 比圆底小一圈,居中于圆底。
        const int logoPx = std::max(1, qRound(d - 2 * dpr));
        const QImage logo = source.scaled(QSize(logoPx, logoPx), Qt::KeepAspectRatio,
                                          Qt::SmoothTransformation);
        p.drawImage(QPointF(discRect.center().x() - logo.width() / 2.0,
                             discRect.center().y() - logo.height() / 2.0), logo);
    }
    composed.setDevicePixelRatio(dpr);
    return composed;
}

QString BrandBadge::subNameFor(const QString& translated) {
    QString folded = translated;
    folded.remove(QLatin1Char(' '));
    return folded.compare(QStringLiteral("JanusPic"), Qt::CaseInsensitive) == 0 ? QString()
                                                                              : translated;
}

QString BrandBadge::localizedSubName() { return subNameFor(qtTrId("双映")); }

QString BrandBadge::wordmark() const { return m_janus ? m_janus->text() : QString(); }

QString BrandBadge::subtitle() const { return m_sub ? m_sub->text() : QString(); }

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
    // 须在 event() 拦截:跨屏/热插拔更高 DPI 屏时按新 devicePixelRatioF() 重渲徽标
    // 保持锐利(F16/P58)。
    const bool handled = QWidget::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) relayoutLogo();
    return handled;
}

}  // namespace janus::ui
