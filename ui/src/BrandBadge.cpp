#include "BrandBadge.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

namespace janus::ui {

namespace {

// 裁去 logo-metal.png 外围 14.4% 冗余透明留白并校准几何圆心至正中(444×444)。
QImage buildOpticalMaster() {
    const QImage raw(QStringLiteral(":/janus/brand/logo-metal.png"));
    if (raw.isNull() || raw.width() < 480 || raw.height() < 480) return raw;
    return raw.copy(32, 33, 444, 444).convertToFormat(QImage::Format_ARGB32);
}

// 仅按邻域不透明度加权做轻量反锐化掩模:强化小尺寸金边与双面轮廓,透明边缘零黑边溢色。
QImage sharpenSmallEmblem(const QImage& src, double amount) {
    if (src.width() < 4 || src.height() < 4 || amount <= 0.0) return src;
    const QImage in = src.format() == QImage::Format_ARGB32
                          ? src
                          : src.convertToFormat(QImage::Format_ARGB32);
    QImage out = in;
    const int w = in.width();
    const int h = in.height();
    for (int y = 1; y < h - 1; ++y) {
        const auto* prev = reinterpret_cast<const QRgb*>(in.constScanLine(y - 1));
        const auto* curr = reinterpret_cast<const QRgb*>(in.constScanLine(y));
        const auto* next = reinterpret_cast<const QRgb*>(in.constScanLine(y + 1));
        auto* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 1; x < w - 1; ++x) {
            const QRgb c = curr[x];
            const int a = qAlpha(c);
            if (a <= 24) continue;
            const QRgb nb[4] = {curr[x - 1], curr[x + 1], prev[x], next[x]};
            double wSum = 0.0, rSum = 0.0, gSum = 0.0, bSum = 0.0;
            for (QRgb n : nb) {
                const double wa = qAlpha(n);
                if (wa <= 0.0) continue;
                wSum += wa;
                rSum += wa * qRed(n);
                gSum += wa * qGreen(n);
                bSum += wa * qBlue(n);
            }
            if (wSum <= 0.0) continue;
            const int r = std::clamp(qRound(qRed(c) + amount * (qRed(c) - rSum / wSum)), 0, 255);
            const int g = std::clamp(qRound(qGreen(c) + amount * (qGreen(c) - gSum / wSum)), 0, 255);
            const int b = std::clamp(qRound(qBlue(c) + amount * (qBlue(c) - bSum / wSum)), 0, 255);
            dst[x] = qRgba(r, g, b, a);
        }
    }
    return out;
}

}  // namespace

BrandBadge::BrandBadge(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("brandBadge"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 0, 12, 0);   // B2-12:左 10、菜单前 12
    row->setSpacing(0);

    m_logo = new QLabel(this);
    m_logo->setObjectName(QStringLiteral("brandLogo"));   // 徽标,relayoutLogo 按尺寸/DPR 缩放
    m_logo->setAlignment(Qt::AlignCenter);
    m_logo->setAttribute(Qt::WA_TransparentForMouseEvents);

    // 字色/字重由全局 QSS 给(#brandJanus bar.ink 600)。标题栏只放字标,不带
    // 中文副名「双映」(产品决定 2026-10-22;副名只出现在关于页等品牌页)。
    m_janus = new QLabel(QStringLiteral("JanusPic"), this);
    m_janus->setObjectName(QStringLiteral("brandJanus"));
    m_janus->setAttribute(Qt::WA_TransparentForMouseEvents);

    row->addWidget(m_logo);
    row->addSpacing(8);
    row->addWidget(m_janus);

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
    // 26px @ 15–16px 字高(取偶数像素以在 36/38px 金属顶栏内上下严格对称),随字号线性缩放。
    int s = std::max(18, fontMetrics().height() + 10);
    if (s & 1) ++s;
    m_logo->setFixedSize(s, s);
    m_logo->setPixmap(composeBadge(s, devicePixelRatioF(), m_disc, m_ring));
}

QPixmap BrandBadge::composeBadge(int side, qreal dpr, const QColor& disc,
                                 const QColor& ring) {
    static const QImage opticalMaster = buildOpticalMaster();
    const qreal safeDpr = (std::isfinite(dpr) && dpr > 0.0) ? dpr : 1.0;
    const int safeSide = std::max(1, side);
    const QSize phys(std::max(1, qRound(safeSide * safeDpr)),
                     std::max(1, qRound(safeSide * safeDpr)));
    QPixmap composed(phys);
    composed.fill(Qt::transparent);
    {
        QPainter p(&composed);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const bool darkDisc = disc.lightness() < 128;

        if (darkDisc) {
            // 方案 A · 曜石鎏金星盘:对称胭脂暗紫嵌槽 + 立体斜向香槟鎏金外圈 + 微暖曜石径向内底。
            const qreal pad = 0.75 * safeDpr;
            const QRectF outerRect(pad, pad,
                                   std::max(1.0, phys.width() - 2.0 * pad),
                                   std::max(1.0, phys.height() - 2.0 * pad));
            const QPointF center = outerRect.center();
            const qreal rOut = outerRect.width() * 0.5;
            const qreal bezelW = std::max(1.08 * safeDpr, outerRect.width() * 0.048);
            const qreal rIn = std::max(1.0, rOut - bezelW);

            // 1) 对称嵌槽接触环(取代原先在绯红金属栏上发脏的两层下移黑煤灰阴影)
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(38, 0, 16, 118));
            p.drawEllipse(center, rOut + 0.55 * safeDpr, rOut + 0.55 * safeDpr);

            // 2) 立体斜向香槟鎏金金属倒角圈(左上高光、中段品牌金、右下古铜反光)
            QLinearGradient bezelGrad(outerRect.topLeft(), outerRect.bottomRight());
            bezelGrad.setColorAt(0.00, QColor(0xFD, 0xE8, 0xB6));
            bezelGrad.setColorAt(0.26, QColor(0xE8, 0xBE, 0x76));
            bezelGrad.setColorAt(0.55, QColor(0xCA, 0x9B, 0x52));
            bezelGrad.setColorAt(0.84, QColor(0x88, 0x60, 0x28));
            bezelGrad.setColorAt(1.00, QColor(0xAA, 0x7E, 0x3B));
            p.setBrush(bezelGrad);
            p.drawEllipse(center, rOut, rOut);

            // 3) 曜石径向表盘(以传入 disc 为边缘锚点,内孔维持纯净近黑高对比)
            QRadialGradient coreGrad(
                QPointF(center.x() - 0.16 * rIn, center.y() - 0.16 * rIn), rIn * 1.10);
            coreGrad.setColorAt(0.00, QColor(std::min(255, disc.red() + 6),
                                             std::min(255, disc.green() + 3),
                                             std::min(255, disc.blue() + 5), disc.alpha()));
            coreGrad.setColorAt(0.50, QColor(std::min(255, disc.red() + 1),
                                             disc.green(),
                                             std::min(255, disc.blue() + 1), disc.alpha()));
            coreGrad.setColorAt(1.00, disc);
            p.setPen(QPen(QColor(0, 0, 0, 110), 0.45 * safeDpr));
            p.setBrush(coreGrad);
            p.drawEllipse(center, rIn, rIn);

            // 4) 切齐白边后的金属徽标饱满嵌入曜石内腔;奇偶对齐物理像素格以避免 0.5px 二次双线性糊化
            if (!opticalMaster.isNull()) {
                int logoPx = std::max(1, qRound(rIn * 2.0 * 0.885));
                if (logoPx > 2 && ((logoPx & 1) != (phys.width() & 1))) --logoPx;
                QImage logo = opticalMaster.scaled(QSize(logoPx, logoPx), Qt::KeepAspectRatio,
                                                   Qt::SmoothTransformation);
                if (logoPx <= 52) logo = sharpenSmallEmblem(logo, 0.30);
                p.drawImage(QPoint((phys.width() - logo.width()) / 2,
                                   (phys.height() - logo.height()) / 2),
                            logo);
            }
        } else {
            // 绿白模式:保持原有洁净珍珠白圆底 + 品牌墨青细圈 + 左上高光弧几何不变
            static const QImage rawSource(QStringLiteral(":/janus/brand/logo-metal.png"));
            const qreal ringW = safeDpr;
            const qreal d = std::max(2.0, phys.width() - 2.0 * safeDpr);
            const QRectF discRect((phys.width() - d) * 0.5, safeDpr * 0.4, d, d);
            p.setPen(Qt::NoPen);
            for (int i = 0; i < 2; ++i) {
                p.setBrush(QColor(0, 0, 0, i ? 26 : 44));
                p.drawEllipse(discRect.translated(0, safeDpr * (0.8 + 0.6 * i))
                                  .adjusted(-0.3 * safeDpr * i, 0,
                                            0.3 * safeDpr * i, 0.2 * safeDpr * i));
            }
            p.setPen(QPen(ring, ringW));
            p.setBrush(disc);
            p.drawEllipse(discRect.adjusted(ringW * 0.5, ringW * 0.5, -ringW * 0.5, -ringW * 0.5));

            p.setPen(QPen(QColor(255, 255, 255, 200), ringW, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            p.drawArc(discRect.adjusted(ringW, ringW, -ringW, -ringW), 40 * 16, 110 * 16);

            if (!rawSource.isNull()) {
                const int logoPx = std::max(1, qRound(d - 2.0 * safeDpr));
                const QImage logo = rawSource.scaled(QSize(logoPx, logoPx), Qt::KeepAspectRatio,
                                                     Qt::SmoothTransformation);
                p.drawImage(QPointF(discRect.center().x() - logo.width() * 0.5,
                                    discRect.center().y() - logo.height() * 0.5),
                            logo);
            }
        }
    }
    composed.setDevicePixelRatio(safeDpr);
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
