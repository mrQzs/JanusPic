#include <QCoreApplication>
#include "GestureOverlay.h"
#include "janus/ui/IconRepository.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace janus::ui {

namespace {
// 品牌轨迹色(设计稿 --janus-cyan → --janus-magenta);HUD/pop 深底走内联
// QSS(rgba(35,39,47,230) 等,FullScreenBar 同族跨主题恒定)。
const QColor kTrailCyan(64, 171, 199);
const QColor kTrailMagenta(199, 64, 143);
constexpr int kMaxTrailPoints = 4096;   // 丢最老,防病态轨迹无界内存
}  // namespace

GestureOverlay::GestureOverlay(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("gestureOverlay"));
    setAttribute(Qt::WA_TransparentForMouseEvents);   // 纯呈现,事件全穿透
    setAttribute(Qt::WA_NoSystemBackground);
    setStyleSheet(QStringLiteral(
        "#gestureOverlay QWidget { background: transparent; }"));

    const int fh = fontMetrics().height();

    // ---- 实时 HUD(底部中):箭头串 + 动作名 ----
    m_hud = new QWidget(this);
    m_hud->setObjectName(QStringLiteral("gestureHud"));
    auto* hudLay = new QVBoxLayout(m_hud);
    hudLay->setContentsMargins(std::max(12, fh), std::max(8, fh / 2),
                               std::max(12, fh), std::max(8, fh / 2));
    hudLay->setSpacing(std::max(4, fh / 4));
    m_hudSeq = new QLabel(m_hud);
    m_hudSeq->setObjectName(QStringLiteral("gestureHudSeq"));
    m_hudSeq->setAlignment(Qt::AlignCenter);
    m_hudAction = new QLabel(m_hud);
    m_hudAction->setObjectName(QStringLiteral("gestureHudAction"));
    m_hudAction->setAlignment(Qt::AlignCenter);
    hudLay->addWidget(m_hudSeq);
    hudLay->addWidget(m_hudAction);
    m_hud->hide();

    // ---- 确认 pop(中心):图标 + 动作名 ----
    m_pop = new QWidget(this);
    m_pop->setObjectName(QStringLiteral("gesturePop"));
    auto* popLay = new QVBoxLayout(m_pop);
    popLay->setContentsMargins(std::max(14, fh), std::max(10, fh / 2),
                               std::max(14, fh), std::max(10, fh / 2));
    popLay->setSpacing(std::max(6, fh / 3));
    m_popIcon = new QLabel(m_pop);
    m_popIcon->setObjectName(QStringLiteral("gesturePopIcon"));
    m_popIcon->setAlignment(Qt::AlignCenter);
    m_popLabel = new QLabel(m_pop);
    m_popLabel->setObjectName(QStringLiteral("gesturePopLabel"));
    m_popLabel->setAlignment(Qt::AlignCenter);
    popLay->addWidget(m_popIcon);
    popLay->addWidget(m_popLabel);
    m_pop->hide();

    // HUD/pop 底色:子件自绘走样式(深底圆角,轨迹渐变在 paintEvent)。
    const QString panelQss = QStringLiteral(
        "QWidget { background: rgba(35,39,47,230); border: 1px solid "
        "rgba(255,255,255,31); border-radius: %1px; } QLabel { border: none; "
        "background: transparent; }").arg(std::max(8, fh / 2));
    m_hud->setStyleSheet(panelQss);
    m_pop->setStyleSheet(panelQss);
    m_hudAction->setStyleSheet(
        QStringLiteral("color: rgb(249,250,251); font-weight: 600;"));
    m_popLabel->setStyleSheet(
        QStringLiteral("color: rgb(249,250,251); font-weight: 600;"));

    m_popTimer = new QTimer(this);
    m_popTimer->setSingleShot(true);
    m_popTimer->setInterval(m_popMs);
    connect(m_popTimer, &QTimer::timeout, this, [this]() { m_pop->hide(); });

    m_fadeTimer = new QTimer(this);
    m_fadeTimer->setInterval(m_fadeStepMs);
    connect(m_fadeTimer, &QTimer::timeout, this, [this]() {
        m_trailOpacity -= 0.1;   // 10 步 × 30ms = 契约 300ms(片2/3 复核低1)
        if (m_trailOpacity <= 0.0) {
            m_fadeTimer->stop();
            m_trail.clear();
            m_trailOpacity = 1.0;
        }
        update();
    });
}

QString GestureOverlay::arrowsFor(const QString& seqText) {
    QStringList parts;
    for (const QChar c : seqText) {
        if (c == u'U') parts << QStringLiteral("↑");
        else if (c == u'D') parts << QStringLiteral("↓");
        else if (c == u'L') parts << QStringLiteral("←");
        else if (c == u'R') parts << QStringLiteral("→");
    }
    return parts.join(QLatin1Char(' '));
}

void GestureOverlay::beginStroke(const QPoint& p) {
    m_fadeTimer->stop();
    m_trailOpacity = 1.0;
    m_trail.clear();
    m_trail.append(p);
    m_trailFarthest = p;
    m_trailFarthestDist2 = 0;
    m_pop->hide();
    m_popTimer->stop();
    update();
}

void GestureOverlay::extendStroke(const QPoint& p, const QString& seqText,
                                  const QString& actionName, bool matched) {
    m_trail.append(p);
    if (m_trail.size() > kMaxTrailPoints) m_trail.removeFirst();
    // 渐变轴增量维护(片2/3 复核中):折返手势(UD)首尾重合,first→last
    // 向量趋零时 QLinearGradient 退化为整条单色——改 first→最远点,折返
    // 时最远点即拐点,渐变方向恒有意义。O(1) 每点。
    if (!m_trail.isEmpty()) {
        const QPoint d = p - m_trail.first();
        const qint64 dist2 = qint64(d.x()) * d.x() + qint64(d.y()) * d.y();
        if (dist2 > m_trailFarthestDist2) {
            m_trailFarthestDist2 = dist2;
            m_trailFarthest = p;
        }
    }
    if (seqText.isEmpty()) {
        m_hud->hide();   // 未达首段:不闪 HUD(静态点击零视觉)
    } else {
        m_hudSeq->setText(arrowsFor(seqText));
        m_hudSeq->setStyleSheet(matched
            ? QStringLiteral("color: rgb(64,171,199); font-weight: 700; "
                             "font-size: %1px;").arg(fontMetrics().height() * 3 / 2)
            : QStringLiteral("color: rgb(160,167,180); font-weight: 700; "
                             "font-size: %1px;").arg(fontMetrics().height() * 3 / 2));
        m_hudAction->setText(matched ? actionName
                                     : qtTrId("未识别手势"));
        m_hud->adjustSize();
        repositionHud();
        m_hud->show();
        m_hud->raise();
    }
    update();
}

void GestureOverlay::finishMatched(const QString& iconId,
                                   const QString& actionName) {
    m_hud->hide();
    const int iconPx = fontMetrics().height() * 2;
    m_popIcon->setPixmap(
        IconRepository::icon(iconId, kTrailCyan, iconPx).pixmap(iconPx, iconPx));
    m_popLabel->setText(actionName);
    m_pop->adjustSize();
    repositionPop();
    m_pop->show();
    m_pop->raise();
    m_popTimer->setInterval(m_popMs);
    m_popTimer->start();
    startFade();
}

void GestureOverlay::finishFaded() {
    m_hud->hide();
    startFade();
}

void GestureOverlay::cancelStroke() {
    m_fadeTimer->stop();
    m_popTimer->stop();
    m_trail.clear();
    m_trailOpacity = 1.0;
    m_hud->hide();
    m_pop->hide();
    update();
}

void GestureOverlay::startFade() {
    m_fadeTimer->setInterval(m_fadeStepMs);
    m_fadeTimer->start();
}

void GestureOverlay::setBottomInset(int px) {
    m_bottomInset = std::max(0, px);
    if (!m_hud->isHidden()) repositionHud();
}

void GestureOverlay::setTimingsForTest(int popMs, int fadeStepMs) {
    m_popMs = std::max(1, popMs);
    m_fadeStepMs = std::max(1, fadeStepMs);
}

void GestureOverlay::repositionHud() {
    const int margin = std::max(16, fontMetrics().height());
    const QSize s = m_hud->size();
    m_hud->move((width() - s.width()) / 2,
                height() - m_bottomInset - margin - s.height());
}

void GestureOverlay::repositionPop() {
    const QSize s = m_pop->size();
    m_pop->move((width() - s.width()) / 2, (height() - s.height()) / 2);
}

void GestureOverlay::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    if (!m_hud->isHidden()) repositionHud();
    if (!m_pop->isHidden()) repositionPop();
}

void GestureOverlay::paintEvent(QPaintEvent*) {
    if (m_trail.size() < 2) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(m_trailOpacity);
    // 首→最远点渐变(折返首尾重合时 first→last 退化单色,片2/3 复核中);
    // 最远点距首 <1px(原地抖)回退固定水平轴防零向量。
    QPointF gradEnd = m_trailFarthest;
    if (m_trailFarthestDist2 < 1)
        gradEnd = m_trail.first() + QPoint(1, 0);
    QLinearGradient grad(m_trail.first(), gradEnd);
    grad.setColorAt(0.0, kTrailCyan);
    grad.setColorAt(1.0, kTrailMagenta);
    QPainterPath path(m_trail.first());
    for (int i = 1; i < m_trail.size(); ++i) path.lineTo(m_trail.at(i));
    QPen pen(QBrush(grad), 4.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.strokePath(path, pen);
    p.setPen(Qt::NoPen);
    p.setBrush(kTrailMagenta);
    p.drawEllipse(m_trail.last(), 6, 6);
}

}  // namespace janus::ui
