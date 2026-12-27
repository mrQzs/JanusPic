#include <QCoreApplication>
#include "FullScreenBar.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include <QEvent>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QVariantAnimation>
#include <QWindow>
#include <algorithm>
#include <cmath>

namespace janus::ui {
using namespace janus::uikit;

namespace {

QColor withAlpha(QColor color, qreal alpha) {
    color.setAlphaF(alpha);
    return color;
}

using janus::plugin::monoFont;

// 控制条收起后底部的短把手(设计稿 fs=hidden):只作示意,不接鼠标、不进读屏。
class FullScreenHandle final : public QWidget {
public:
    explicit FullScreenHandle(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("fullScreenHandle"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setStyleSheet(QStringLiteral("background: transparent;"));
        hide();
    }
    void setColors(const QColor& fill, const QColor& edge) {
        m_fill = fill;
        m_edge = edge;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        // 浅色舞台上(亮色主题、图片没铺满时)半透明白条会消失,外缘加一道深色发丝。
        p.setPen(QPen(m_edge, 1));
        p.setBrush(m_fill);
        const QRectF bar = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.drawRoundedRect(bar, bar.height() / 2.0, bar.height() / 2.0);
    }

private:
    QColor m_fill;
    QColor m_edge;
};

}  // namespace

FullScreenBar::FullScreenBar(QWidget* parent, bool deferInitialTint) : QWidget(parent) {
    setObjectName(QStringLiteral("fullScreenBar"));
    setAccessibleName(qtTrId("全屏控制条"));
    // 全局 QSS 给 QWidget 涂 surface 底,会盖住自绘半透明胶囊;本子树背景清零
    // (按钮/页码的局部样式随后单独设置,优先级高于此作用域规则)。
    setStyleSheet(QStringLiteral(
        "#fullScreenBar, #fullScreenBar QWidget { background: transparent; }"));

    auto* row = new QHBoxLayout(this);
    row->setSpacing(2);   // 设计稿 gap:2px;外边距在 relayoutMetrics 按字高派生

    addButton(QStringLiteral("prev"), qtTrId("上一张 (←)"),
              QStringLiteral("fsPrev"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::prevRequested);

    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("fsCount"));
    m_count->setAlignment(Qt::AlignCenter);
    m_count->setTextFormat(Qt::RichText);
    row->addWidget(m_count);

    addButton(QStringLiteral("next"), qtTrId("下一张 (→)"),
              QStringLiteral("fsNext"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::nextRequested);
    addSeparator(row);
    addButton(QStringLiteral("fit"), qtTrId("适应窗口"),
              QStringLiteral("fsFit"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::fitRequested);
    addButton(QStringLiteral("actual"), qtTrId("实际大小"),
              QStringLiteral("fsActual"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::actualRequested);
    addSeparator(row);
    addButton(QStringLiteral("rotate-cw"), qtTrId("向右旋转 90°"),
              QStringLiteral("fsRotate"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::rotateRequested);
    addButton(QStringLiteral("info"), qtTrId("属性"),
              QStringLiteral("fsInfo"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::infoRequested);
    addSeparator(row);
    // 退出是这条上唯一带字的按钮(设计稿),字即名字,不再挂提示。
    QToolButton* exit = addButton(QStringLiteral("fullscreen-exit"), {},
                                  QStringLiteral("fsExit"), row);
    exit->setText(qtTrId("退出全屏 (Esc)"));
    exit->setAccessibleName(qtTrId("退出全屏"));
    exit->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(exit, &QToolButton::clicked, this, &FullScreenBar::exitRequested);

    m_handle = new FullScreenHandle(parent);
    if (parent) parent->installEventFilter(this);   // 父尺寸变化时重新摆放

    m_idle.setSingleShot(true);
    connect(&m_idle, &QTimer::timeout, this, &FullScreenBar::onIdleTimeout);
    m_anim = new QVariantAnimation(this);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_anim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& value) { applyProgress(value.toReal()); });
    connect(m_anim, &QVariantAnimation::finished, this, [this] {
        applyProgress(m_anim->endValue().toReal());   // 落到终值(亮相到 1 即卸透明度效果)
        if (m_progress > 0.0) return;
        // 淡出收尾:离开命中测试与读屏,换上把手。
        setGraphicsEffect(nullptr);
        hide();
        if (m_active && m_handle) {
            m_handle->show();
            m_handle->raise();
        }
        emit shownChanged(false);
    });

    if (deferInitialTint) {
        m_deferWhileHidden = true;
        m_tintDirty = true;
    } else {
        retint(m_colors);
    }
}

FullScreenBar::~FullScreenBar() {
    unwatchWindow();
    delete m_handle.data();
}

QToolButton* FullScreenBar::addButton(const QString& iconId, const QString& tip,
                                      const QString& name, QHBoxLayout* row) {
    auto* b = new QToolButton(this);
    b->setObjectName(name);
    if (!tip.isEmpty()) {
        b->setToolTip(tip);
        b->setAccessibleName(tip);
    }
    b->setAutoRaise(true);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);   // 全屏浏览键盘焦点留在画布
    row->addWidget(b);
    m_buttons.append(b);
    m_iconIds.append(iconId);
    return b;
}

void FullScreenBar::addSeparator(QHBoxLayout* row) {
    auto* s = new QFrame(this);
    s->setObjectName(QStringLiteral("fsSep"));
    row->addSpacing(4);
    row->addWidget(s, 0, Qt::AlignVCenter);
    row->addSpacing(4);
    m_separators.append(s);
}

void FullScreenBar::ensureTinted() {
    m_deferWhileHidden = false;
    if (!m_tintDirty) return;
    m_tintDirty = false;
    relayoutMetrics();
}

void FullScreenBar::retint(const Colors& colors) {
    m_colors = colors;
    if (auto* handle = static_cast<FullScreenHandle*>(m_handle.data()))
        handle->setColors(withAlpha(colors.text, 0.35), withAlpha(colors.canvas, 0.35));
    if (m_deferWhileHidden && isHidden()) {
        m_tintDirty = true;
        return;
    }
    m_tintDirty = false;
    relayoutMetrics();
    update();
}

void FullScreenBar::relayoutMetrics() {
    // 设计稿按钮高 32、图标 18、左右各留 8(@13px 基准字),按字高等比派生。
    const int fh = fontMetrics().height();
    const int btnH = std::max(26, int(std::lround(fh * 1.95)));
    const int icon = int(std::lround(btnH * 0.5625));
    const int hpad = std::max(5, int(std::lround(btnH * 0.25)));
    const int btnW = icon + 2 * hpad;
    const int vpad = std::max(4, int(std::lround(btnH * 0.19)));
    auto* row = static_cast<QHBoxLayout*>(layout());
    row->setContentsMargins(hpad, vpad, hpad, vpad);
    const QString text = m_colors.text.name();
    for (int i = 0; i < m_buttons.size(); ++i) {
        QToolButton* b = m_buttons.at(i);
        b->setIconSize(QSize(icon, icon));
        b->setIcon(IconRepository::icon(m_iconIds.at(i), m_colors.text, icon));
        b->setStyleSheet(QStringLiteral(
            "QToolButton{border:none;background:transparent;border-radius:%1px;"
            "color:%2;padding:0 %3px;}"
            "QToolButton:hover{background:rgba(255,255,255,31);}"
            "QToolButton:pressed{background:rgba(255,255,255,46);}")
                             .arg(btnH / 2).arg(text).arg(hpad));
        if (b->toolButtonStyle() == Qt::ToolButtonTextBesideIcon) {
            b->setFixedHeight(btnH);
            b->setMinimumWidth(btnW);
            b->setMaximumWidth(QWIDGETSIZE_MAX);
        } else {
            b->setFixedSize(btnW, btnH);
        }
    }
    const QString rule = withAlpha(m_colors.text, 0.22).name(QColor::HexArgb);
    for (QWidget* s : std::as_const(m_separators)) {
        s->setFixedSize(1, int(std::lround(btnH * 0.56)));
        s->setStyleSheet(QStringLiteral("QFrame#fsSep{background:%1;border:none;}").arg(rule));
    }
    m_count->setFont(monoFont(font()));
    m_count->setStyleSheet(QStringLiteral("QLabel#fsCount{color:%1;padding:0 %2px;}")
                               .arg(text).arg(hpad));
    m_countPad = hpad;
    m_count->setMinimumWidth(0);   // 由 renderCount 按新字体重算
    renderCount();
    adjustSize();
}

void FullScreenBar::setCount(int current, int total) {
    m_current = current;
    m_total = total;
    if (m_deferWhileHidden && isHidden()) {
        m_tintDirty = true;
        if (m_count) m_count->setAccessibleName(countText());
        return;
    }
    renderCount();
}

void FullScreenBar::renderCount() {
    if (!m_count) return;
    const bool known = m_total > 0 && m_current > 0;
    // 当前序号用浮层强调色(设计稿),总数照常。
    m_count->setText(known
        ? QStringLiteral("<span style=\"color:%1;font-weight:600\">%2</span> / %3")
              .arg(m_colors.accent.name()).arg(m_current).arg(m_total)
        : QStringLiteral("– / –"));
    m_count->setAccessibleName(countText());
    // 等宽数字,按总数的位数留宽:翻页时两侧按钮不跳,只在总数多一位时变宽。
    const QString digits(int(QString::number(std::max(m_total, 1)).size()), QLatin1Char('8'));
    const int width = QFontMetrics(m_count->font()).horizontalAdvance(digits + QStringLiteral(" / ") + digits)
                      + 2 * m_countPad;
    if (m_count->minimumWidth() != width) {
        m_count->setMinimumWidth(width);
        relayout();
    }
}

QString FullScreenBar::countText() const {
    return m_total > 0 && m_current > 0 ? QStringLiteral("%1 / %2").arg(m_current).arg(m_total)
                                        : QStringLiteral("– / –");
}

int FullScreenBar::bottomMargin() const {
    // 设计稿离底 28px @13px 基准字 ≈ 1.6×字高。
    return std::max(16, int(std::lround(fontMetrics().height() * 1.6)));
}

int FullScreenBar::restingTop() const {
    const QWidget* p = parentWidget();
    return p ? p->height() - height() - bottomMargin() : y();
}

void FullScreenBar::relayout() {
    QWidget* p = parentWidget();
    if (!p) return;
    adjustSize();
    const int fh = fontMetrics().height();
    // 进出场时自下方 ~14px 浮起 / 沉下;位移按当前父尺寸现算,全屏几何晚到也不会落在旧位置。
    const int lift = int(std::lround(fh * 0.8 * (1.0 - m_progress)));
    move((p->width() - width()) / 2, restingTop() + lift);
    if (m_handle) {
        // 设计稿 56×4、离底 10px;两侧各加 1px 给外缘发丝。
        const int w = int(std::lround(fh * 3.3)) + 2;
        const int h = std::max(3, int(std::lround(fh * 0.24))) + 2;
        m_handle->setGeometry((p->width() - w) / 2,
                              p->height() - h - int(std::lround(fh * 0.6)) + 1, w, h);
    }
}

void FullScreenBar::enterFullScreen() {
    ensureTinted();
    m_anim->stop();
    m_active = true;
    m_shown = false;
    m_progress = 0.0;
    m_pointerInside = false;
    watchWindow();
    if (m_handle) m_handle->hide();
    reveal();
}

void FullScreenBar::leaveFullScreen() {
    const bool wasShown = isVisible();
    m_active = false;
    m_shown = false;
    m_idle.stop();
    m_anim->stop();
    unwatchWindow();
    m_progress = 0.0;
    setGraphicsEffect(nullptr);
    hide();
    if (m_handle) m_handle->hide();
    if (wasShown) emit shownChanged(false);
}

void FullScreenBar::reveal() {
    if (!m_active) return;
    m_lastActivity.restart();
    m_idle.start(m_idleMs);
    if (m_shown) return;
    m_shown = true;
    if (m_handle) m_handle->hide();
    applyProgress(m_progress);   // 先挂上当前透明度再显示,不闪一帧全不透明
    show();
    raise();
    animateTo(1.0);
    emit shownChanged(true);
}

void FullScreenBar::conceal() {
    if (!m_shown) return;
    m_shown = false;
    m_idle.stop();
    animateTo(0.0);
}

void FullScreenBar::animateTo(qreal target) {
    m_anim->stop();
    // 设计稿动效 0.2s;中途反向时按剩余行程缩短,速度一致。
    const int duration = int(std::lround(200 * std::abs(target - m_progress)));
    m_anim->setStartValue(m_progress);
    m_anim->setEndValue(target);
    m_anim->setDuration(std::max(1, duration));
    m_anim->start();
}

void FullScreenBar::applyProgress(qreal progress) {
    m_progress = progress;
    // 透明度效果只在进出场期间挂着(离屏合成有开销),落定即卸。
    const auto fade = [progress](QWidget* w) {
        if (!w) return;
        if (progress >= 1.0) {
            w->setGraphicsEffect(nullptr);
            return;
        }
        auto* effect = qobject_cast<QGraphicsOpacityEffect*>(w->graphicsEffect());
        if (!effect) {
            effect = new QGraphicsOpacityEffect(w);
            w->setGraphicsEffect(effect);
        }
        effect->setOpacity(progress);
    };
    fade(this);
    relayout();
}

void FullScreenBar::onIdleTimeout() {
    if (!m_active || !m_shown) return;
    // 活动只记时间戳(高频移动不反复重启计时器);到点时补足剩余时长。
    const qint64 left = m_idleMs - m_lastActivity.elapsed();
    if (left > 0) {
        m_idle.start(int(left));
        return;
    }
    if (m_pointerInside && geometry().contains(m_pointer)) {   // 指针停在条上:不收
        m_lastActivity.restart();
        m_idle.start(m_idleMs);
        return;
    }
    conceal();
}

bool FullScreenBar::watchWindow() {
    QWindow* handle = window() ? window()->windowHandle() : nullptr;
    if (!handle || handle == m_window) return false;
    unwatchWindow();
    m_window = handle;
    // 过滤顶层 QWindow:不论指针落在哪个子控件、子控件是否开了鼠标追踪,移动都先到这里。
    handle->installEventFilter(this);
    return true;
}

// 启动即全屏(--fullscreen / 恢复全屏会话)时进入全屏早于窗口创建:窗口出现时从头
// 计时,冷启动慢于 3 秒的话控制条再亮一次,不让用户一睁眼就什么都没有。
void FullScreenBar::restartEntry() {
    m_lastActivity.restart();
    if (m_shown) {
        m_idle.start(m_idleMs);
        return;
    }
    reveal();
}

void FullScreenBar::unwatchWindow() {
    if (m_window) m_window->removeEventFilter(this);
    m_window = nullptr;
}

bool FullScreenBar::eventFilter(QObject* watched, QEvent* e) {
    if (watched == parentWidget()) {
        if (m_active && (e->type() == QEvent::Resize || e->type() == QEvent::Show)) {
            const bool deferred = watchWindow();   // 进入全屏时窗口还没创建的话,在这里补装
            relayout();
            if (deferred) restartEntry();
        }
        return QWidget::eventFilter(watched, e);
    }
    if (m_active && watched == m_window) {
        switch (e->type()) {
        case QEvent::MouseMove: {
            QWidget* p = parentWidget();
            const auto* me = static_cast<QMouseEvent*>(e);
            m_pointer = p->mapFrom(window(), me->position().toPoint());
            m_pointerInside = p->rect().contains(m_pointer);
            if (m_shown) {
                m_lastActivity.restart();
            } else if (m_pointerInside
                       && m_pointer.y() >= p->height() - height() - 2 * bottomMargin()) {
                reveal();   // 收起时只有移到底部才唤回
            }
            break;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::Wheel:
        case QEvent::KeyPress:
            if (m_shown) m_lastActivity.restart();   // 显示期间任何操作都重新计时;按键不唤回
            break;
        case QEvent::Leave:
            m_pointerInside = false;
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, e);
}

void FullScreenBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal radius = height() / 2.0;   // 胶囊
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    painter.fillPath(path, m_colors.canvas);
    painter.setPen(QPen(withAlpha(m_colors.text, 0.12), 1));
    painter.drawPath(path);
}

void FullScreenBar::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) {
        if (m_deferWhileHidden && isHidden()) { m_tintDirty = true; return; }
        relayoutMetrics();
        relayout();
    }
}

bool FullScreenBar::event(QEvent* e) {
    if (e->type() == QEvent::Show) ensureTinted();
    const bool handled = QWidget::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) {
        if (m_deferWhileHidden && isHidden()) { m_tintDirty = true; return handled; }
        relayoutMetrics();
        relayout();
    }
    return handled;
}

}  // namespace janus::ui
