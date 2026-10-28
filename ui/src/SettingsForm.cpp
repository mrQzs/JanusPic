#include <QCoreApplication>
#include "SettingsForm.h"
#include "SettingsSearchIndex.h"
#include "janus/core/ThemeTokens.h"   // 主题卡预览:目标模式令牌色
#include "janus/ui/IconRepository.h"
#include "MetalBar.h"                  // 主题卡预览:迷你金属标题栏/状态栏
#include <algorithm>
#include <QAbstractButton>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
// 双色线性混合(off 轨道色 = 前景弱化叠底,palette 无 surface-active 角色)。
QColor mixColor(const QColor& base, const QColor& over, qreal t) {
    return QColor(qRound(base.red()   + (over.red()   - base.red())   * t),
                  qRound(base.green() + (over.green() - base.green()) * t),
                  qRound(base.blue()  + (over.blue()  - base.blue())  * t));
}
}  // namespace

namespace {
constexpr int kSwitchRingPad = 2;   // 焦点环预留边距(环画界内不被裁)
constexpr int kCardRingPad   = 4;   // 主题卡选中环预留(设计 3px focus-ring)
}

// ---- 步进器(设计 .pstep) ----

JanusStepper::JanusStepper(QWidget* parent) : QFrame(parent) {
    setProperty("janusStepper", true);
    setFrameShape(QFrame::NoFrame);
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    m_minus = new QToolButton(this);
    m_minus->setProperty("janusQuickBtn", true);
    m_minus->setText(QStringLiteral("−"));
    m_minus->setAccessibleName(qtTrId("减少"));
    m_minus->setAutoRepeat(true);
    // Codex 复核修正(中2):±钮退出 Tab 链——janusQuickBtn 无焦点态可辨,
    // 键盘路径走 spin 的上下键;鼠标可点性不受影响。
    m_minus->setFocusPolicy(Qt::NoFocus);
    m_spin = new QSpinBox(this);
    m_spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_spin->setAlignment(Qt::AlignCenter);
    m_plus = new QToolButton(this);
    m_plus->setProperty("janusQuickBtn", true);
    m_plus->setText(QStringLiteral("+"));
    m_plus->setAccessibleName(qtTrId("增加"));
    m_plus->setAutoRepeat(true);
    m_plus->setFocusPolicy(Qt::NoFocus);
    connect(m_minus, &QToolButton::clicked, m_spin, &QSpinBox::stepDown);
    connect(m_plus, &QToolButton::clicked, m_spin, &QSpinBox::stepUp);
    lay->addWidget(m_minus);
    lay->addWidget(m_spin, 1);
    lay->addWidget(m_plus);
    applyMetrics();
}

// Codex 复核修正(中1):字高派生几何抽出,FontChange(对话框内改字号
// 缩放)时重算,否则值域/±字形按旧字高裁剪。
void JanusStepper::applyMetrics() {
    const int fh = fontMetrics().height();
    m_minus->setFixedWidth(qRound(fh * 1.78));   // 设计 32px @ fm≈18
    m_plus->setFixedWidth(qRound(fh * 1.78));
    m_spin->setMinimumWidth(qRound(fh * 2.9));   // 设计 .v 52px
    setFixedHeight(qRound(fh * 1.9));            // 设计 34px @ fm≈18
}

void JanusStepper::changeEvent(QEvent* e) {
    QFrame::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::ApplicationFontChange)
        applyMetrics();
}

// ---- 缓存用量条(设计 .usage) ----

namespace {
// 字节 → 人读(≥1GB 一位小数,其余取整 MB;图例与无障碍描述共用)。
QString formatBytes(qint64 bytes) {
    constexpr double kGb = 1024.0 * 1024 * 1024;
    if (bytes >= qint64(kGb))
        return QStringLiteral("%1 GB").arg(bytes / kGb, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(qRound(bytes / (1024.0 * 1024)));
}

// 复核修正(二轮中):上限(memory/cacheBudgetMB)只约束帧缓存;缩略图
// 是独立的计数 LRU,不受该预算修剪——不得画进同一预算轨道谎报容量。
// 轨道只呈现帧缓存对预算的占用,缩略图作图例独立项并标注。
qint64 usageFreeBytes(qint64 frame, qint64 budget) {
    return std::max<qint64>(0, budget - frame);
}

QString usageLegendText(qint64 frame, qint64 thumb, qint64 budget) {
    return qtTrId("帧缓存 %1 · 剩余 %2 / 上限 %3 · 缩略图 %4(独立缓存)")
        .arg(formatBytes(frame),
             formatBytes(usageFreeBytes(frame, budget)),
             formatBytes(budget), formatBytes(thumb));
}
}  // namespace

CacheUsageBar::CacheUsageBar(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CacheUsageBar::setUsage(qint64 frameBytes, qint64 thumbBytes,
                             qint64 budgetBytes) {
    m_frame  = std::max<qint64>(0, frameBytes);
    m_thumb  = std::max<qint64>(0, thumbBytes);
    m_budget = std::max<qint64>(0, budgetBytes);
    // 图例即无障碍描述:读屏与像素呈现同源(数值变化才刷,幂等)。
    setAccessibleDescription(usageLegendText(m_frame, m_thumb, m_budget));
    update();
}

QSize CacheUsageBar::sizeHint() const {
    const int fh = fontMetrics().height();
    return QSize(qRound(fh * 20.0), qRound(fh * 2.2));
}

QSize CacheUsageBar::minimumSizeHint() const {
    const int fh = fontMetrics().height();
    return QSize(qRound(fh * 12.0), qRound(fh * 2.2));
}

void CacheUsageBar::paintEvent(QPaintEvent*) {
    using janus::core::tokenColor;
    using janus::plugin::ThemeMode;
    using janus::plugin::ThemeToken;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette& pal = palette();
    const int fh = fontMetrics().height();

    // 轨道(设计 10px 胶囊,surface-active 近似=前景 12% 叠底)。
    const qreal barH = qMax<qreal>(6.0, fh * 0.55);
    QRectF track(0, 0, width(), barH);
    const QColor trackColor = mixColor(pal.color(QPalette::Window),
                                       pal.color(QPalette::WindowText), 0.12);
    p.setPen(Qt::NoPen);
    p.setBrush(trackColor);
    p.drawRoundedRect(track, barH / 2, barH / 2);

    // 轨道段:只画帧缓存对预算的占用(复核修正:缩略图不受该预算约束,
    // 不上轨道)。B10-07 用量条:解码预览 = 强调填充,缩略图 = accent.ring
    // (调色板 Accent),同族不同明度,色点在两套主题都可分辨。
    const QColor colA = pal.color(QPalette::Highlight);
    const QColor colB = pal.color(QPalette::Accent);
    if (m_budget > 0) {
        const qreal wA = track.width()
            * std::min<qreal>(1.0, double(m_frame) / double(m_budget));
        QPainterPath clip;
        clip.addRoundedRect(track, barH / 2, barH / 2);
        p.save();
        p.setClipPath(clip);
        if (wA > 0.5) p.fillRect(QRectF(track.left(), track.top(), wA, barH), colA);
        p.restore();
    }

    // 图例:色点 + 文本(设计 .usage-legend,小一号 muted)。复核修正:
    // 生产 QSS 用像素字号(pointSizeF()==-1),须按 pixelSize 分支缩放。
    QFont f = font();
    if (f.pixelSize() > 0)
        f.setPixelSize(std::max(8, qRound(f.pixelSize() * 0.92)));
    else
        f.setPointSizeF(std::max(6.0, f.pointSizeF() * 0.92));
    p.setFont(f);
    const QFontMetricsF lfm(f);
    const qreal dotD = qMax<qreal>(5.0, fh * 0.4);
    const qreal lineY = barH + fh * 0.45;
    const qreal lineH = lfm.height();
    qreal x = 0;
    const auto legendItem = [&](const QColor& dot, bool outline, const QString& text) {
        p.setPen(Qt::NoPen);
        if (outline) {
            QColor border = pal.color(QPalette::WindowText);
            border.setAlphaF(0.30);
            p.setPen(QPen(border, 1));
        }
        p.setBrush(dot);
        p.drawRoundedRect(QRectF(x, lineY + (lineH - dotD) / 2, dotD, dotD), 2, 2);
        x += dotD + fh * 0.35;
        p.setPen(pal.color(QPalette::WindowText));
        p.drawText(QRectF(x, lineY, width() - x, lineH),
                   Qt::AlignLeft | Qt::AlignVCenter, text);
        x += lfm.horizontalAdvance(text) + fh * 0.9;
    };
    const qint64 freeBytes = usageFreeBytes(m_frame, m_budget);
    legendItem(colA, false, qtTrId("帧缓存 %1").arg(formatBytes(m_frame)));
    legendItem(trackColor, true, qtTrId("剩余 %1 / 上限 %2")
                                     .arg(formatBytes(freeBytes), formatBytes(m_budget)));
    legendItem(colB, false, qtTrId("缩略图 %1(独立缓存)")
                                .arg(formatBytes(m_thumb)));
}

// ---- 主题选择卡(设计 .tcard) ----

ThemeCard::ThemeCard(Preview preview, const QString& name, QWidget* parent)
    : QRadioButton(name, parent), m_preview(preview) {
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize ThemeCard::sizeHint() const {
    // B10-05 @ fm≈18:四等分卡(多了「跟随使用模式」),预览 118 + 名称行
    // (不显示说明,AGENTS.md 规则 6)。宽只是下限,卡按行宽均分。
    const int fh = fontMetrics().height();
    return QSize(qRound(fh * 7.4) + kCardRingPad * 2,
                 qRound(fh * 6.55) + qRound(fh * 2.2) + kCardRingPad * 2);
}

QSize ThemeCard::minimumSizeHint() const { return sizeHint(); }

void ThemeCard::setDescription(const QString& text) {
    // 说明不画在卡上(预览已说明一切);留给读屏与悬停提示。
    if (text == m_description) return;
    m_description = text;
    setAccessibleDescription(text);
    setToolTip(text);
}

bool ThemeCard::hitButton(const QPoint& pos) const {
    return rect().contains(pos);   // 全卡命中(QRadioButton 默认只有指示器区)
}

void ThemeCard::paintEvent(QPaintEvent*) {
    using janus::core::ChromeToken;
    using janus::core::MetalBar;
    using janus::core::chromeColor;
    using janus::core::metalBarPalette;
    using janus::core::tokenColor;
    using janus::plugin::ThemeMode;
    using janus::plugin::ThemeToken;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) p.setOpacity(0.45);

    const QPalette& pal = palette();
    const int fh = fontMetrics().height();
    const QRectF card = QRectF(rect()).adjusted(
        kCardRingPad, kCardRingPad, -kCardRingPad, -kCardRingPad);
    const qreal radius = fh * 0.55;   // 设计 10px @ fm≈18
    const QColor ring = pal.color(QPalette::Accent);   // accent.ring

    // 键盘焦点(未选中卡):外圈 2px 焦点环画在预留边距内。
    if (hasFocus() && !isChecked()) {
        p.setPen(QPen(ring, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(card.adjusted(-2, -2, 2, 2), radius + 2, radius + 2);
    }

    QPainterPath clip;
    clip.addRoundedRect(card, radius, radius);
    p.save();
    p.setClipPath(clip);

    // ---- 预览区:按「目标主题」绘制(非当前主题)——白/黑工作区 + 本主题
    // 金属标题栏 + 另一品牌色状态栏 + 示例照片 + 强调填充小按钮(带 1px 边)。
    const qreal metaH = fh * 2.2;
    const QRectF prev(card.left(), card.top(), card.width(), card.height() - metaH);
    const qreal titleH = qMax<qreal>(8.0, fh * 0.9);    // 设计 16px
    const qreal statusH = qMax<qreal>(5.0, fh * 0.56);  // 设计 10px
    const auto paintPreview = [&](ThemeMode m) {
        p.fillRect(prev, m == ThemeMode::Dark ? chromeColor(ChromeToken::Chrome, m)
                                              : tokenColor(ThemeToken::Surface, m));
        paintMetalBar(p, QRectF(prev.left(), prev.top(), prev.width(), titleH),
                      metalBarPalette(MetalBar::Title, m), MetalEdge::Bottom);
        paintMetalBar(p, QRectF(prev.left(), prev.bottom() - statusH, prev.width(), statusH),
                      metalBarPalette(MetalBar::Status, m), MetalEdge::Top);
        // 示例照片(设计 inset 18 / 28 / 22,暮色渐变——取样数据,非令牌)。
        const QRectF photo = prev.adjusted(fh, fh * 1.55, -fh, -fh * 1.22);
        QLinearGradient g(photo.topLeft(), photo.bottomLeft());
        g.setColorAt(0.00, QColor(0x25, 0x31, 0x4A));
        g.setColorAt(0.30, QColor(0x7E, 0x6A, 0x80));
        g.setColorAt(0.52, QColor(0xD9, 0xA0, 0x7E));
        g.setColorAt(0.60, QColor(0xED, 0xBB, 0x8E));
        g.setColorAt(1.00, QColor(0x26, 0x2E, 0x42));
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawRoundedRect(photo, 3, 3);
        // 强调填充小按钮(设计 46×16,右 12、上 24),1px accent.edge。
        const QRectF btn(prev.right() - fh * 0.67 - fh * 2.55, prev.top() + fh * 1.33,
                         fh * 2.55, fh * 0.9);
        p.setPen(QPen(tokenColor(ThemeToken::AccentCyanLine, m), 1));
        p.setBrush(tokenColor(ThemeToken::AccentCyan, m));
        p.drawRoundedRect(btn, 4, 4);
    };
    if (m_preview == Preview::Auto) {
        // 设计 clip-path polygon(100% 0, 100% 100%, 0 100%):右下三角为红黑。
        paintPreview(ThemeMode::Light);
        p.save();
        QPainterPath tri;
        tri.addPolygon(QPolygonF({prev.topRight(), prev.bottomRight(), prev.bottomLeft()}));
        tri.closeSubpath();
        p.setClipPath(tri, Qt::IntersectClip);
        paintPreview(ThemeMode::Dark);
        p.restore();
    } else if (m_preview == Preview::Mode) {
        // 跟随使用模式:左半绿白(看图),右半红黑(修图),竖直分开以区别于跟随系统的斜分。
        paintPreview(ThemeMode::Light);
        p.save();
        p.setClipRect(QRectF(prev.center().x(), prev.top(), prev.width() / 2, prev.height()),
                      Qt::IntersectClip);
        paintPreview(ThemeMode::Dark);
        p.restore();
    } else {
        paintPreview(m_preview == Preview::Dark ? ThemeMode::Dark : ThemeMode::Light);
    }

    // ---- 名称行(卡 chrome 随当前主题):raised 底 + 单选圈 + 名称 ----
    const QRectF meta(card.left(), prev.bottom(), card.width(), metaH);
    p.fillRect(meta, pal.color(QPalette::Base));
    const qreal padX = fh * 0.66;
    const qreal rd = fh * 0.9;   // 单选圈(设计 16px)
    const QRectF dot(meta.left() + padX, meta.center().y() - rd / 2, rd, rd);
    p.setBrush(Qt::NoBrush);
    if (isChecked()) {   // 设计 inset 5px 粗圈
        const qreal w = rd * 0.31;
        p.setPen(QPen(ring, w));
        p.drawEllipse(dot.adjusted(w / 2, w / 2, -w / 2, -w / 2));
    } else {
        p.setPen(QPen(mixColor(pal.color(QPalette::Window),
                               pal.color(QPalette::WindowText), 0.30), 1.5));
        p.drawEllipse(dot.adjusted(0.75, 0.75, -0.75, -0.75));
    }
    const qreal textX = dot.right() + fh * 0.45;
    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    p.setFont(nameFont);
    p.setPen(pal.color(QPalette::WindowText));
    const QRectF nameRect(textX, meta.top(), meta.right() - padX - textX, metaH);
    p.drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter, text());
    p.restore();

    // 卡边框:选中 = accent.ring 2px(1px 边 + 1px 外环);否则发丝线,悬停加深。
    if (isChecked())
        p.setPen(QPen(ring, 2));
    else
        p.setPen(QPen(mixColor(pal.color(QPalette::Window), pal.color(QPalette::WindowText),
                               underMouse() ? 0.30 : 0.14), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(card, radius, radius);
}

JanusSwitch::JanusSwitch(QWidget* parent) : QCheckBox(parent) {
    setCursor(Qt::PointingHandCursor);
}

QSize JanusSwitch::sizeHint() const {
    const int fh = fontMetrics().height();
    const int h = qMax(18, qRound(fh * 1.28));          // 设计 23px @ fm≈18
    // 设计 40×23 比例 + 四周焦点环边距(复核修正:环曾画界外被裁)。
    return QSize(qRound(h * 40.0 / 23.0) + kSwitchRingPad * 2,
                 h + kSwitchRingPad * 2);
}

QSize JanusSwitch::minimumSizeHint() const { return sizeHint(); }

bool JanusSwitch::hitButton(const QPoint& pos) const {
    return rect().contains(pos);
}

void JanusSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) p.setOpacity(0.45);

    const QSize s = sizeHint();
    const qreal trackW = s.width() - kSwitchRingPad * 2;
    const qreal trackH = s.height() - kSwitchRingPad * 2;
    const QRectF track((width() - trackW) / 2.0, (height() - trackH) / 2.0,
                       trackW, trackH);
    const qreal radius = track.height() / 2.0;
    const QPalette& pal = palette();
    const bool on = isChecked();

    // 轨道(B10 SW):开 = 强调填充 + 1px accent.edge;关 = sunken 底 +
    // 1px strong 边(调色板无 sunken/strong 角色,按前景比例混出近似),悬停略深。
    const bool dark = pal.color(QPalette::Window).lightness() < 128;
    const QColor trackColor = on ? pal.color(QPalette::Highlight)
                                 : mixColor(pal.color(QPalette::Window),
                                            pal.color(QPalette::WindowText),
                                            underMouse() ? 0.08 : 0.04);
    const QColor edge = on ? janus::core::tokenColor(
                                 janus::plugin::ThemeToken::AccentCyanLine,
                                 dark ? janus::plugin::ThemeMode::Dark
                                      : janus::plugin::ThemeMode::Light)
                           : mixColor(pal.color(QPalette::Window),
                                      pal.color(QPalette::WindowText), 0.24);
    p.setPen(QPen(edge, 1));
    p.setBrush(trackColor);
    p.drawRoundedRect(track.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);

    // 键盘焦点环(accent.ring 细描,无障碍可视):画在预留边距内不被裁
    // (外扩 0.5 + 半笔宽 1 = 1.5 ≤ kSwitchRingPad)。
    if (hasFocus()) {
        p.setPen(QPen(pal.color(QPalette::Accent), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(track.adjusted(-0.5, -0.5, 0.5, 0.5),
                          radius + 0.5, radius + 0.5);
    }

    // 滑钮(设计 16px,内缩 3px):开 = 填充上的字色(绿白深青、红黑白)贴右;
    // 关 = 绿白白、红黑 tertiary 灰贴左。
    const qreal inset = qMax<qreal>(2.0, track.height() * 0.14);
    const qreal knobD = track.height() - inset * 2;
    const qreal knobX = on ? track.right() - inset - knobD : track.left() + inset;
    p.setPen(Qt::NoPen);
    p.setBrush(on ? pal.color(QPalette::HighlightedText)
                  : (dark ? pal.color(QPalette::PlaceholderText) : QColor(255, 255, 255)));
    p.drawEllipse(QRectF(knobX, track.top() + inset, knobD, knobD));
}

// ---- 引导横幅(F34 片3) ----

AssocOnboardingBanner::AssocOnboardingBanner(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("assocOnboardBanner"));
    setProperty("janusNoteAccent", true);
    setFrameShape(QFrame::NoFrame);
    const int fh = fontMetrics().height();
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(qRound(fh * 0.7), qRound(fh * 0.55),
                            qRound(fh * 0.7), qRound(fh * 0.55));
    lay->setSpacing(qRound(fh * 0.5));
    auto* texts = new QVBoxLayout;
    texts->setContentsMargins(0, 0, 0, 0);
    texts->setSpacing(qRound(fh * 0.17));
    auto* title = new QLabel(qtTrId("将 JanusPic 设为默认看图器"), this);
    title->setProperty("janusRole", QStringLiteral("rowTitle"));
    m_text = new QLabel(this);
    m_text->setObjectName(QStringLiteral("assocOnboardText"));
    m_text->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_text->setWordWrap(true);
    texts->addWidget(title);
    texts->addWidget(m_text);
    lay->addLayout(texts, 1);
    auto* accept = new QPushButton(qtTrId("设为默认"), this);
    accept->setObjectName(QStringLiteral("assocOnboardAccept"));
    auto* later = new QPushButton(qtTrId("稍后"), this);
    later->setObjectName(QStringLiteral("assocOnboardLater"));
    auto* dismiss = new QPushButton(qtTrId("不再提示"), this);
    dismiss->setObjectName(QStringLiteral("assocOnboardDismiss"));
    connect(accept, &QPushButton::clicked,
            this, &AssocOnboardingBanner::setDefaultRequested);
    connect(later, &QPushButton::clicked,
            this, &AssocOnboardingBanner::laterRequested);
    connect(dismiss, &QPushButton::clicked,
            this, &AssocOnboardingBanner::dismissForeverRequested);
    lay->addWidget(accept);
    lay->addWidget(later);
    lay->addWidget(dismiss);
}

void AssocOnboardingBanner::setPendingCount(int n) {
    if (n <= 0) {
        hide();
        return;
    }
    m_text->setText(qtTrId(
        "%1 种常用图片格式仍由其他应用打开,交给 JanusPic 更顺手。").arg(n));
    setAccessibleDescription(m_text->text());
    show();
}

// ---- 交接对话框(F34 片3) ----

DefaultAppsHandoffDialog::DefaultAppsHandoffDialog(QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("assocHandoffDialog"));
    setWindowTitle(qtTrId("设为系统默认看图器"));
    setModal(true);
    const int fh = fontMetrics().height();
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(fh, fh, fh, fh);
    lay->setSpacing(qRound(fh * 0.6));
    auto* head = new QLabel(qtTrId("即将打开系统「默认应用」设置"), this);
    head->setProperty("janusRole", QStringLiteral("rowTitle"));
    auto* desc = new QLabel(qtTrId(
        "Windows 保护默认应用选择,JanusPic 不能静默接管。点击「前往确认」"
        "会先把以下格式注册到当前用户(HKCU),再打开系统设置,由你选择 "
        "JanusPic 完成最后一步。"), this);
    desc->setProperty("janusRole", QStringLiteral("rowDesc"));
    desc->setWordWrap(true);
    m_chipHost = new QWidget(this);
    m_chipHost->setObjectName(QStringLiteral("assocHandoffChips"));
    m_chipGrid = new QGridLayout(m_chipHost);
    m_chipGrid->setContentsMargins(0, 0, 0, 0);
    m_chipGrid->setSpacing(qRound(fh * 0.33));
    lay->addWidget(head);
    lay->addWidget(desc);
    lay->addWidget(m_chipHost);
    auto* btnRow = new QHBoxLayout;
    auto* cancel = new QPushButton(qtTrId("取消"), this);
    cancel->setObjectName(QStringLiteral("assocHandoffCancel"));
    auto* confirm = new QPushButton(qtTrId("前往系统设置确认"), this);
    confirm->setObjectName(QStringLiteral("assocHandoffConfirm"));
    confirm->setDefault(true);
    btnRow->addStretch(1);
    btnRow->addWidget(cancel);
    btnRow->addWidget(confirm);
    lay->addLayout(btnRow);
    connect(confirm, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
}

void DefaultAppsHandoffDialog::setFormats(const QStringList& formats) {
    m_formats = formats;
    // 芯片行重建(格式数 ≤15,直接清重建)。
    while (QLayoutItem* it = m_chipGrid->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    const int fh = fontMetrics().height();
    int i = 0;
    for (const QString& e : formats) {
        auto* chip = new QFrame(m_chipHost);
        chip->setObjectName(QStringLiteral("assocChip_") + e);
        chip->setProperty("janusChip", true);
        chip->setFrameShape(QFrame::NoFrame);
        auto* cl = new QHBoxLayout(chip);
        cl->setContentsMargins(qRound(fh * 0.5), qRound(fh * 0.2),
                               qRound(fh * 0.5), qRound(fh * 0.2));
        cl->addWidget(new QLabel(e.toUpper(), chip));
        m_chipGrid->addWidget(chip, i / 6, i % 6, Qt::AlignLeft);
        ++i;
    }
    m_chipGrid->setColumnStretch(qMin(6, qMax(1, i)), 1);   // 靠左不撑满
}

// ---- 关联格式磁贴(设计 .fmt 富卡,S-SETTINGS 片1) ----

AssocFormatTile::AssocFormatTile(const QString& name, const QStringList& exts,
                                 QWidget* parent)
    : QToolButton(parent), m_name(name), m_exts(exts) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);   // 键盘可勾选(空格),滚轮不夺焦
    QStringList dotted;
    for (const QString& e : exts) dotted << QStringLiteral(".") + e;
    m_extLine = dotted.join(QLatin1Char(' '));
    // 文本口径:搜索过滤按行内按钮文本匹配、读屏读全名;绘制走自绘不经 style。
    setText(name + QLatin1Char(' ') + m_extLine);
    setToolTip(QStringLiteral("%1(%2)").arg(name, m_extLine));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize AssocFormatTile::sizeHint() const {
    const int fh = fontMetrics().height();
    // 设计 .fmt:padding 11/12 + box 20 + 两行文字,高 ≈ 2.9×字高;
    // 栅格列宽下限 ≈ 设计 minmax(186px) @ fm≈18。
    return QSize(qRound(fh * 10.3), qRound(fh * 2.9));
}

QSize AssocFormatTile::minimumSizeHint() const {
    return QSize(qRound(fontMetrics().height() * 7.0), sizeHint().height());
}

void AssocFormatTile::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) p.setOpacity(0.45);
    const QPalette& pal = palette();
    const int fh = fontMetrics().height();
    const bool on = isChecked();

    // 卡面:surface 底 + hairline 描边;hover 描边加深;选中 = accent.ring
    // 描边 + accent.soft 底(B10-06 磁贴)。
    const QRectF card = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
    const qreal radius = fh * 0.5;   // 设计 radius-md 9px @ fm≈18
    QColor border;
    const auto mode = pal.color(QPalette::Window).lightness() < 128 ? janus::plugin::ThemeMode::Dark
                                                  : janus::plugin::ThemeMode::Light;
    if (on) {
        border = pal.color(QPalette::Accent);
    } else {
        border = mixColor(pal.color(QPalette::Window),
                          pal.color(QPalette::WindowText),
                          underMouse() ? 0.30 : 0.16);
    }
    p.setPen(QPen(border, on ? 1.5 : 1.0));
    p.setBrush(on ? janus::core::tokenColor(janus::plugin::ThemeToken::AccentCyanSoft, mode)
                  : pal.color(QPalette::Base));
    p.drawRoundedRect(card, radius, radius);
    // 复核修正(中2):键盘焦点环独立于选中态——选中卡描边本就是 1.5px
    // 强调线,焦点若只并入描边宽,已选卡间 Tab 无从辨认。内缩实环
    // (JanusSwitch 同族口径:accent.ring × 2px),选中/未选两态皆可辨。
    if (hasFocus()) {
        p.setPen(QPen(pal.color(QPalette::Accent), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(card.adjusted(2.5, 2.5, -2.5, -2.5),
                          qMax<qreal>(2.0, radius - 1.5),
                          qMax<qreal>(2.0, radius - 1.5));
    }

    // 勾选指示框(设计 .box 20px):选中 = 强调填充 + 1px accent.edge + 填充上
    // 字色 ✓(绿白青底白勾只有 1.5:1);未选 = 弱框。
    const qreal boxD = qMax<qreal>(14.0, fh * 1.1);
    const QRectF box(card.left() + fh * 0.66, card.center().y() - boxD / 2,
                     boxD, boxD);
    if (on) {
        p.setPen(QPen(janus::core::tokenColor(janus::plugin::ThemeToken::AccentCyanLine, mode), 1));
        p.setBrush(pal.color(QPalette::Highlight));
        p.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), boxD * 0.22, boxD * 0.22);
        p.setPen(QPen(pal.color(QPalette::HighlightedText), qMax<qreal>(1.6, boxD * 0.14),
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        QPainterPath tick;
        tick.moveTo(box.left() + boxD * 0.26, box.top() + boxD * 0.54);
        tick.lineTo(box.left() + boxD * 0.44, box.top() + boxD * 0.72);
        tick.lineTo(box.left() + boxD * 0.76, box.top() + boxD * 0.32);
        p.drawPath(tick);
    } else {
        QColor bc = pal.color(QPalette::WindowText);
        bc.setAlphaF(0.35);
        p.setPen(QPen(bc, 1.5));
        p.setBrush(pal.color(QPalette::Base));
        p.drawRoundedRect(box, boxD * 0.22, boxD * 0.22);
    }

    // 两行文本:格式名(选中转强调色)+ 扩展名串(mono faint,超宽省略)。
    const qreal textX = box.right() + fh * 0.6;
    const qreal textW = card.right() - fh * 0.55 - textX;
    if (textW <= 0) return;   // 极窄兜底:只剩勾选框也不画越界文本
    QFont nameF = font();
    nameF.setWeight(QFont::Medium);
    QFont extF = font();
    extF.setFamilies({QStringLiteral("JetBrains Mono"),
                      QStringLiteral("Consolas"),
                      QStringLiteral("Microsoft YaHei")});
    // 复核修正(低2):生产 QSS 用像素字号(pointSizeF() 为 -1),须分支
    // 处理,否则副行 82% 缩字在真样式下不生效(CacheUsageBar 同教训)。
    if (font().pixelSize() > 0)
        extF.setPixelSize(qMax(8, qRound(font().pixelSize() * 0.82)));
    else if (font().pointSizeF() > 0)
        extF.setPointSizeF(qMax(6.0, font().pointSizeF() * 0.82));
    const QFontMetricsF nfm(nameF), efm(extF);
    const qreal lineGap = fh * 0.12;
    const qreal top =
        card.top() + (card.height() - nfm.height() - lineGap - efm.height()) / 2.0;
    p.setFont(nameF);
    p.setPen(on ? pal.color(QPalette::Link)   // accent.ink
                : pal.color(QPalette::WindowText));
    p.drawText(QPointF(textX, top + nfm.ascent()),
               nfm.elidedText(m_name, Qt::ElideRight, textW));
    QColor faint = pal.color(QPalette::WindowText);
    faint.setAlphaF(0.55);
    p.setFont(extF);
    p.setPen(faint);
    p.drawText(QPointF(textX, top + nfm.height() + lineGap + efm.ascent()),
               efm.elidedText(m_extLine, Qt::ElideRight, textW));
}

// ---- 关联汇总环(F34 片2) ----

AssocSummaryRing::AssocSummaryRing(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void AssocSummaryRing::setSummary(int registered, int total) {
    m_total      = std::max(0, total);
    m_registered = std::clamp(registered, 0, m_total);
    // 无障碍描述与像素呈现同源(CacheUsageBar 同教训)。复核修正(低1):
    // 环按扩展名计数,与「已选 N 个格式族」单位不同,描述里点名单位。
    setAccessibleDescription(qtTrId("已关联 %1 / %2 个扩展名")
                                 .arg(m_registered).arg(m_total));
    update();
}

QSize AssocSummaryRing::sizeHint() const {
    const int d = qRound(fontMetrics().height() * 3.2);
    return QSize(d, d);
}

QSize AssocSummaryRing::minimumSizeHint() const { return sizeHint(); }

void AssocSummaryRing::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette& pal = palette();
    const int fh = fontMetrics().height();
    const qreal stroke = qMax<qreal>(3.0, fh * 0.28);
    const qreal d = qMin(width(), height()) - stroke;
    if (d <= 0) return;
    const QRectF r((width() - d) / 2.0, (height() - d) / 2.0, d, d);

    // 轨道整圈(前景 12% 叠底,与用量条轨道同法)。
    QPen track(mixColor(pal.color(QPalette::Window),
                        pal.color(QPalette::WindowText), 0.12), stroke);
    track.setCapStyle(Qt::FlatCap);
    p.setPen(track);
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(r);

    // 进度弧:12 点起顺时针(Qt 正角逆时针,负 span 即顺时针)。
    if (m_total > 0 && m_registered > 0) {
        QPen arc(pal.color(QPalette::Accent), stroke);   // accent.ring
        arc.setCapStyle(m_registered < m_total ? Qt::RoundCap : Qt::FlatCap);
        p.setPen(arc);
        p.drawArc(r, 90 * 16,
                  qRound(-360.0 * 16.0 * double(m_registered) / m_total));
    }

    // 中心计数(小一号加粗;生产 QSS 用像素字号,须双分支缩放)。
    QFont f = font();
    if (f.pixelSize() > 0)
        f.setPixelSize(std::max(8, qRound(f.pixelSize() * 0.92)));
    else
        f.setPointSizeF(std::max(6.0, f.pointSizeF() * 0.92));
    f.setBold(true);
    p.setFont(f);
    p.setPen(pal.color(QPalette::WindowText));
    p.drawText(rect(), Qt::AlignCenter,
               QStringLiteral("%1/%2").arg(m_registered).arg(m_total));
}

SettingsGroup::SettingsGroup(const QString& title, const QString& iconId,
                             QWidget* parent)
    : QWidget(parent), m_iconId(iconId), m_title(title) {
    const int fh = fontMetrics().height();
    m_lay = new QVBoxLayout(this);
    m_lay->setContentsMargins(0, 0, 0, 0);
    m_lay->setSpacing(qRound(fh * 0.25));   // 组头与卡之间 ≈ 4px

    // B10:组头不带图标,组名与描述同一行(描述可折行,挂件靠右)。
    auto* head = new QWidget(this);
    auto* headLay = new QHBoxLayout(head);
    headLay->setContentsMargins(qRound(fh * 0.12), 0, 0, 0);
    headLay->setSpacing(qRound(fh * 0.45));
    auto* titleLabel = new QLabel(title, head);
    titleLabel->setProperty("janusRole", QStringLiteral("groupTitle"));
    titleLabel->setProperty("janusSettingsGroupTitle", true);
    headLay->addWidget(titleLabel, 0, Qt::AlignVCenter);
    headLay->addStretch(1);
    m_headLay = headLay;
    m_lay->addWidget(head);

    m_card = new QFrame(this);
    m_card->setProperty("janusSettingsCard", true);
    m_card->setFrameShape(QFrame::NoFrame);
    m_cardLay = new QVBoxLayout(m_card);
    m_cardLay->setContentsMargins(0, 0, 0, 0);
    m_cardLay->setSpacing(0);
    m_lay->addWidget(m_card);
}

void SettingsGroup::setCardless(bool cardless) {
    m_cardless = cardless;
    m_card->setVisible(!cardless);
}

void SettingsGroup::setHeaderTrailing(QWidget* w) {
    // stretch 之后 → 靠右;挂件随组头行,不参与 applyFilter 行过滤。
    m_headLay->addWidget(w);
}

void SettingsGroup::setDescription(const QString& text) {
    m_description = text;
    auto* desc = new QLabel(text, this);
    desc->setProperty("janusRole", QStringLiteral("groupDesc"));
    desc->setWordWrap(true);
    // 紧跟组名(index 1),占掉原来的弹性空白。
    m_headLay->insertWidget(1, desc, 1, Qt::AlignVCenter);
    m_headLay->setStretch(2, 0);
}

QWidget* SettingsGroup::addRow(const QString& title, const QString& desc,
                               QWidget* control) {
    const int fh = fontMetrics().height();
    auto* row = new QWidget(this);
    row->setProperty("janusSettingsRow", true);
    row->setAttribute(Qt::WA_StyledBackground);   // 搜索命中 / 刚改动的行要铺底色
    auto* lay = new QHBoxLayout(row);
    // B10 行:卡内左右 14px、上下 13px,左右块间距 24px @ fm≈18。
    const int padX = m_cardless ? 0 : qRound(fh * 0.78);
    lay->setContentsMargins(padX, qRound(fh * 0.72), padX, qRound(fh * 0.72));
    lay->setSpacing(qRound(fh * 1.33));
    auto* labels = new QVBoxLayout;
    labels->setContentsMargins(0, 0, 0, 0);
    labels->setSpacing(qRound(fh * 0.17));
    auto* lt = new QLabel(title, row);
    lt->setProperty("janusRole", QStringLiteral("rowTitle"));
    // B10 「刚刚改动」:标题旁的小徽标,平时藏着,改了这一行的设置时随「已自动保存」一起亮。
    auto* titleLine = new QHBoxLayout;
    titleLine->setContentsMargins(0, 0, 0, 0);
    titleLine->setSpacing(qRound(fh * 0.45));
    titleLine->addWidget(lt);
    auto* badge = new QLabel(qtTrId("刚刚改动"), row);
    badge->setObjectName(QStringLiteral("settingsRowBadge"));
    badge->setProperty("janusRole", QStringLiteral("rowBadge"));
    badge->hide();
    titleLine->addWidget(badge);
    titleLine->addStretch(1);
    labels->addLayout(titleLine);
    if (!desc.isEmpty()) {
        auto* ld = new QLabel(desc, row);
        ld->setProperty("janusRole", QStringLiteral("rowDesc"));
        ld->setWordWrap(true);
        labels->addWidget(ld);
    }
    lay->addLayout(labels, 1);
    if (control) {
        lay->addWidget(control, 0, Qt::AlignVCenter);
        // Codex 复核修正(中1/二轮中2):无障碍名要落在真正持焦的控件上——
        // 控件本体持焦则命其名;为包装容器时命其内持焦且未具名、自身无文本
        // 的子控件(读屏到达的是子件不是容器);buddy 指向首个持焦件。
        QVector<QWidget*> targets;
        if (control->focusPolicy() & Qt::TabFocus) targets.push_back(control);
        else
            for (auto* w : control->findChildren<QWidget*>())
                if (w->focusPolicy() & Qt::TabFocus) targets.push_back(w);
        QWidget* firstFocusable = targets.isEmpty() ? nullptr : targets.first();
        for (QWidget* t : targets) {
            const auto* btn = qobject_cast<QAbstractButton*>(t);
            if (t->accessibleName().isEmpty() && !(btn && !btn->text().isEmpty()))
                t->setAccessibleName(title);
        }
        lt->setBuddy(firstFocusable ? firstFocusable : control);
        if (control->accessibleName().isEmpty())
            control->setAccessibleName(title);
    }
    return appendRow(row);
}

QWidget* SettingsGroup::addWideRow(QWidget* content) {
    const int fh = fontMetrics().height();
    auto* row = new QWidget(this);
    row->setProperty("janusSettingsRow", true);
    row->setAttribute(Qt::WA_StyledBackground);
    auto* lay = new QVBoxLayout(row);
    const int padX = m_cardless ? 0 : qRound(fh * 0.78);
    lay->setContentsMargins(padX, qRound(fh * 0.72), padX, qRound(fh * 0.72));
    lay->setSpacing(0);
    lay->addWidget(content);
    return appendRow(row);
}

QWidget* SettingsGroup::appendRow(QWidget* row) {
    QVBoxLayout* target = m_cardless ? m_lay : m_cardLay;
    if (m_rowCount > 0) {
        // 行间 hairline(设计 .srow border-bottom,末行无线 → 只在行间插)。
        auto* sep = new QFrame(this);
        sep->setProperty("janusHairline", true);
        sep->setFrameShape(QFrame::NoFrame);
        sep->setFixedHeight(1);
        target->addWidget(sep);
        m_seps.push_back(sep);
    }
    target->addWidget(row);
    m_rows.push_back(row);
    ++m_rowCount;
    return row;
}

// Read live widget text so translations and dynamic option lists stay in sync.
namespace {
settings_search::NormalizedFields rowSearchFields(QWidget* row, const QString& path,
                                                  const QString& groupDescription) {
    settings_search::NormalizedFields fields;
    QStringList descriptions{groupDescription};
    for (auto* lab : row->findChildren<QLabel*>()) {
        const QString role = lab->property("janusRole").toString();
        if (role == QLatin1String("rowTitle"))
            fields.title = settings_search::normalized(lab->text());
        else if (role != QLatin1String("rowBadge"))   // 「刚刚改动」不是这一行的内容
            descriptions.push_back(lab->text());
    }
    for (auto* btn : row->findChildren<QAbstractButton*>())
        fields.optionLabels.push_back(settings_search::normalized(btn->text()));
    for (auto* combo : row->findChildren<QComboBox*>())
        for (int i = 0; i < combo->count(); ++i)
            fields.optionLabels.push_back(settings_search::normalized(combo->itemText(i)));
    fields.description = settings_search::normalized(descriptions.join(u' '));
    fields.path = settings_search::normalized(path);
    fields.aliases = settings_search::normalizedList(
        row->property("janusSearchKeywords").toStringList());
    return fields;
}
}  // namespace

int SettingsGroup::applyFilter(const QString& query, const QString& pageTitle) {
    const QString q = settings_search::normalized(query);
    const QStringList tokens = q.split(u' ', Qt::SkipEmptyParts);
    const QString path = pageTitle + QStringLiteral(" / ") + m_title;
    m_bestMatchScore = -1;
    m_bestMatchRow = nullptr;
    QVector<bool> vis(m_rows.size());
    int visible = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        const int score = q.isEmpty() ? 0 : settings_search::entryScore(
            rowSearchFields(m_rows.at(i), path, m_description), tokens, q);
        vis[i] = score >= 0;
        m_rows.at(i)->setVisible(vis.at(i));
        if (vis.at(i)) ++visible;
        if (score > m_bestMatchScore) {
            m_bestMatchScore = score;
            m_bestMatchRow = m_rows.at(i);
        }
    }
    // 分隔线只留在两个可见行之间(首个可见行前不留)。
    bool anyBefore = !vis.isEmpty() && vis.at(0);
    for (int i = 0; i < m_seps.size(); ++i) {
        m_seps.at(i)->setVisible(anyBefore && vis.at(i + 1));
        anyBefore = anyBefore || vis.at(i + 1);
    }
    if (!m_cardless) m_card->setVisible(visible > 0);   // 整组没命中时别留一张空卡
    return visible;
}

namespace {
void collectFocusablesFromWidget(QWidget* w, QVector<QWidget*>& out);

// 按布局树先序收集可 Tab 部件(视觉序)。
void collectFocusablesFromLayout(QLayout* lay, QVector<QWidget*>& out) {
    for (int i = 0; i < lay->count(); ++i) {
        QLayoutItem* item = lay->itemAt(i);
        if (QWidget* w = item->widget()) collectFocusablesFromWidget(w, out);
        else if (QLayout* sub = item->layout()) collectFocusablesFromLayout(sub, out);
    }
}

void collectFocusablesFromWidget(QWidget* w, QVector<QWidget*>& out) {
    if (w->focusPolicy() & Qt::TabFocus) out.push_back(w);
    if (w->layout()) collectFocusablesFromLayout(w->layout(), out);
}

// Codex 复核修正(中2):行式重排后构造序≠视觉序(如性能页内存组先建、
// 视觉却在解码组后),Qt 焦点链跟构造序会跨组乱跳——按布局视觉序重链。
void fixTabOrderToVisual(QWidget* page) {
    if (!page->layout()) return;
    QVector<QWidget*> order;
    collectFocusablesFromLayout(page->layout(), order);
    for (int i = 0; i + 1 < order.size(); ++i)
        QWidget::setTabOrder(order.at(i), order.at(i + 1));
}
}  // namespace

QWidget* wrapSettingsPage(QWidget* page) {
    fixTabOrderToVisual(page);
    auto* scroll = new QScrollArea;
    scroll->setObjectName(page->objectName() + QStringLiteral("Scroll"));
    scroll->setProperty("janusSettingsPage", true);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    // Codex 复核修正(中3):窄窗下超宽内容须可横向滚达,AlwaysOff 会裁掉
    // 最右控件(设计 hidden 语义让位于可达性)。
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidget(page);
    return scroll;
}

}  // namespace janus::ui
