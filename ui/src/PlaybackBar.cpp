#include "PlaybackBar.h"

#include "AnimPlaybackController.h"
#include "SegmentedControl.h"
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
// HUD 深底固定暗色域(设计 --hud-bg/--hud-text/--hud-muted/--janus-cyan;
// 与 SlideshowWindow HUD 同族,不随主题模式)。
const QColor kHudText(0xf2, 0xf4, 0xf7);
const QColor kHudMuted(0xc0, 0xc5, 0xce);
const QColor kCyan(0x1c, 0xa2, 0xc3);

// 图标烙色助手(构造/同步/勾选切换三处共用)。
void setBtnIcon(QToolButton* b, const QString& id, int px,
                const QColor& color) {
    b->setIcon(IconRepository::icon(id, color, px));
    b->setIconSize(QSize(px, px));
    b->setAutoRaise(true);
    b->setCursor(Qt::PointingHandCursor);
}
}  // namespace

// scrub:JanusSlider 派生——补帧刻度(≤72,设计 #ticks)与悬停帧号气泡
//(#bubble),按下转发 scrubPressed(拖 seek 前先暂停的设计语义由宿主
// 接线完成)。值域 = 帧号 0..N-1。
class PlaybackBar::ScrubSlider final : public JanusSlider {
public:
    explicit ScrubSlider(PlaybackBar* bar) : JanusSlider(bar), m_bar(bar) {
        setMouseTracking(true);
        m_bubble = new QLabel(bar);
        m_bubble->setObjectName(QStringLiteral("playbarBubble"));
        m_bubble->setStyleSheet(QStringLiteral(
            "color:#f2f4f7;background:rgba(12,14,18,235);"
            "border:1px solid rgba(255,255,255,36);border-radius:4px;"
            "padding:1px 6px;font-family:'JetBrains Mono','Consolas',monospace;"
            "font-size:10px;"));
        m_bubble->hide();
    }

protected:
    void paintEvent(QPaintEvent* e) override {
        JanusSlider::paintEvent(e);
        // 帧刻度:内部帧各一条 1px 竖线(设计仅 total≤72 时画,防糊)。
        const int n = maximum() - minimum() + 1;
        if (n < 3 || n > 72) return;
        QPainter p(this);
        p.setPen(QPen(QColor(255, 255, 255, 56), 1.0));
        const qreal knobR = fontMetrics().height() * 0.47;
        const qreal usable = width() - knobR * 2.0;
        if (usable <= 0) return;
        const qreal cy = height() / 2.0;
        const qreal h = qMax<qreal>(3.0, fontMetrics().height() * 0.22);
        for (int k = 1; k < n - 1; ++k) {
            const qreal x = knobR + usable * k / qreal(n - 1);
            p.drawLine(QPointF(x, cy - h / 2.0), QPointF(x, cy + h / 2.0));
        }
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) emit m_bar->scrubPressed();
        JanusSlider::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        JanusSlider::mouseMoveEvent(e);
        // 悬停/拖拽帧号气泡(设计 #bubble:轨道上方跟随)。
        if (maximum() <= minimum()) return;
        const qreal knobR = fontMetrics().height() * 0.47;
        const qreal usable = width() - knobR * 2.0;
        if (usable <= 0) return;
        const qreal ratio =
            qBound<qreal>(0.0, (e->position().x() - knobR) / usable, 1.0);
        const int frame =
            minimum() + qRound(ratio * (maximum() - minimum()));
        m_bubble->setText(QStringLiteral("帧 %1").arg(frame + 1));
        m_bubble->adjustSize();
        QPoint pos = mapToParent(
            QPoint(int(e->position().x()) - m_bubble->width() / 2,
                   -m_bubble->height() - 4));
        // 联审低2:钳到条内,首末帧/上缘不裁半。
        QWidget* bar = parentWidget();
        if (bar) {
            pos.setX(qBound(4, pos.x(),
                            qMax(4, bar->width() - m_bubble->width() - 4)));
            pos.setY(qMax(2, pos.y()));
        }
        m_bubble->move(pos);
        m_bubble->show();
        m_bubble->raise();
    }
    void leaveEvent(QEvent* e) override {
        m_bubble->hide();
        JanusSlider::leaveEvent(e);
    }

private:
    PlaybackBar* m_bar;
    QLabel* m_bubble = nullptr;
};

PlaybackBar::PlaybackBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("playbackBar"));
    setAttribute(Qt::WA_StyledBackground, false);
    // 深底固定暗色域:分段钮不吃应用主题(浅色主题下全局 janusSegment
    // 是浅底,压在 HUD 深底上违和)——本件样式表覆写(级联胜全局)。
    setStyleSheet(QStringLiteral(
        "QPushButton[janusSegment]{background:transparent;border:0;"
        "border-radius:4px;padding:3px 9px;color:#c7ccd4;font-size:11px;}"
        "QPushButton[janusSegment]:hover{background:rgba(255,255,255,20);}"
        "QPushButton[janusSegment]:checked{background:rgba(255,255,255,36);"
        "color:#ffffff;}"));
    const int fh = fontMetrics().height();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(qRound(fh * 1.0), qRound(fh * 0.72),
                             qRound(fh * 1.0), qRound(fh * 0.83));
    root->setSpacing(qRound(fh * 0.72));

    // ---- scrub 行 ----
    m_scrub = new ScrubSlider(this);
    m_scrub->setObjectName(QStringLiteral("playbarScrub"));
    m_scrub->setKnobStyle(JanusSlider::KnobStyle::Outline);   // 白钮青描边
    QPalette sp = m_scrub->palette();
    sp.setColor(QPalette::Window, QColor(26, 29, 36));
    sp.setColor(QPalette::WindowText, QColor(255, 255, 255));
    sp.setColor(QPalette::Base, QColor(255, 255, 255));      // 白滑钮底
    sp.setColor(QPalette::Highlight, kCyan);                 // 青填充
    m_scrub->setPalette(sp);
    // 联审修正:只连 sliderMoved——点击跳值(setSliderPosition 于按下态)
    // 与拖拽都会发它;再连 valueChanged 每步会 seek 两次,放大解码卡顿。
    connect(m_scrub, &JanusSlider::sliderMoved, this,
            [this](int v) { emit seekRequested(v); });
    root->addWidget(m_scrub);

    // ---- 控制行 ----
    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(qRound(fh * 0.4));

    const int small = qRound(fh * 1.89);   // 34 @ fm≈18
    const int mid = qRound(fh * 2.11);     // 38
    const int playD = qRound(fh * 2.89);   // 52

    m_first = new QToolButton(this);
    m_first->setObjectName(QStringLiteral("playbarFirst"));
    m_first->setToolTip(QStringLiteral("首帧 (Home)"));
    m_first->setAccessibleName(QStringLiteral("首帧"));
    m_first->setFixedSize(small, small);
    setBtnIcon(m_first, QStringLiteral("first"), fh, kHudMuted);
    connect(m_first, &QToolButton::clicked, this,
            &PlaybackBar::firstFrameRequested);

    m_stepBack = new QToolButton(this);
    m_stepBack->setObjectName(QStringLiteral("playbarStepBack"));
    m_stepBack->setToolTip(QStringLiteral("上一帧 (,)"));
    m_stepBack->setAccessibleName(QStringLiteral("上一帧"));
    m_stepBack->setFixedSize(mid, mid);
    setBtnIcon(m_stepBack, QStringLiteral("step-back"), qRound(fh * 1.11), kHudText);
    connect(m_stepBack, &QToolButton::clicked, this,
            [this]() { emit stepRequested(-1); });

    m_play = new QToolButton(this);
    m_play->setObjectName(QStringLiteral("playbarPlay"));
    m_play->setToolTip(QStringLiteral("播放 / 暂停 (空格)"));
    m_play->setAccessibleName(QStringLiteral("播放 / 暂停"));
    m_play->setFixedSize(playD, playD);
    m_play->setStyleSheet(QStringLiteral(
        "QToolButton{border-radius:%1px;background:rgba(255,255,255,245);"
        "border:0;}QToolButton:hover{background:#ffffff;}").arg(playD / 2));
    setBtnIcon(m_play, QStringLiteral("play"), qRound(fh * 1.33),
         QColor(0x14, 0x18, 0x1d));
    connect(m_play, &QToolButton::clicked, this,
            &PlaybackBar::playToggleRequested);

    m_stepFwd = new QToolButton(this);
    m_stepFwd->setObjectName(QStringLiteral("playbarStepFwd"));
    m_stepFwd->setToolTip(QStringLiteral("下一帧 (.)"));
    m_stepFwd->setAccessibleName(QStringLiteral("下一帧"));
    m_stepFwd->setFixedSize(mid, mid);
    setBtnIcon(m_stepFwd, QStringLiteral("step-fwd"), qRound(fh * 1.11), kHudText);
    connect(m_stepFwd, &QToolButton::clicked, this,
            [this]() { emit stepRequested(+1); });

    m_last = new QToolButton(this);
    m_last->setObjectName(QStringLiteral("playbarLast"));
    m_last->setToolTip(QStringLiteral("末帧 (End)"));
    m_last->setAccessibleName(QStringLiteral("末帧"));
    m_last->setFixedSize(small, small);
    setBtnIcon(m_last, QStringLiteral("last"), fh, kHudMuted);
    connect(m_last, &QToolButton::clicked, this,
            &PlaybackBar::lastFrameRequested);

    m_frameLabel = new QLabel(this);
    m_frameLabel->setObjectName(QStringLiteral("playbarFrame"));
    m_frameLabel->setTextFormat(Qt::RichText);
    m_frameLabel->setStyleSheet(QStringLiteral(
        "color:#f2f4f7;font-family:'JetBrains Mono','Consolas',monospace;"
        "font-size:13px;"));
    m_timeLabel = new QLabel(this);
    m_timeLabel->setObjectName(QStringLiteral("playbarTime"));
    m_timeLabel->setStyleSheet(QStringLiteral(
        "color:#c0c5ce;font-family:'JetBrains Mono','Consolas',monospace;"
        "font-size:11px;"));

    auto* speedTag = new QLabel(QStringLiteral("速度"), this);
    speedTag->setObjectName(QStringLiteral("playbarSpeedTag"));
    speedTag->setStyleSheet(QStringLiteral(
        "color:#c0c5ce;font-size:10px;letter-spacing:1px;"));
    m_speedSeg = new SegmentedControl(this);
    m_speedSeg->setObjectName(QStringLiteral("playbarSpeedSeg"));
    m_speedSeg->setSegments({QStringLiteral("0.5×"), QStringLiteral("1×"),
                             QStringLiteral("2×")});
    m_speedSeg->setCurrentIndex(1);
    connect(m_speedSeg, &SegmentedControl::currentIndexChanged, this,
            [this](int i) {
                m_lastSpeedIdx = i;
                emit speedPercentRequested(i == 0 ? 50 : i == 1 ? 100 : 200);
            });

    m_loop = new QToolButton(this);
    m_loop->setObjectName(QStringLiteral("playbarLoop"));
    m_loop->setToolTip(QStringLiteral("循环播放"));
    m_loop->setAccessibleName(QStringLiteral("循环播放"));
    m_loop->setCheckable(true);
    m_loop->setFixedSize(qRound(fh * 2.0), qRound(fh * 2.0));
    setBtnIcon(m_loop, QStringLiteral("rotate-cw"), qRound(fh * 1.06), kHudMuted);
    connect(m_loop, &QToolButton::toggled, this, [this](bool on) {
        setBtnIcon(m_loop, QStringLiteral("rotate-cw"),
             qRound(fontMetrics().height() * 1.06), on ? kCyan : kHudMuted);
        emit loopToggleRequested(on);
    });

    m_export = new QToolButton(this);
    m_export->setObjectName(QStringLiteral("playbarExport"));
    m_export->setToolTip(QStringLiteral("导出当前帧为 PNG"));
    m_export->setAccessibleName(QStringLiteral("导出当前帧"));
    m_export->setFixedSize(qRound(fh * 2.0), qRound(fh * 2.0));
    setBtnIcon(m_export, QStringLiteral("download"), qRound(fh * 1.06), kHudMuted);
    connect(m_export, &QToolButton::clicked, this,
            &PlaybackBar::exportFrameRequested);

    row->addWidget(m_first);
    row->addWidget(m_stepBack);
    row->addWidget(m_play);
    row->addWidget(m_stepFwd);
    row->addWidget(m_last);
    row->addSpacing(qRound(fh * 0.5));
    row->addWidget(m_frameLabel);
    row->addWidget(m_timeLabel);
    row->addStretch(1);
    row->addWidget(speedTag);
    row->addWidget(m_speedSeg);
    row->addSpacing(qRound(fh * 0.3));
    row->addWidget(m_loop);
    row->addWidget(m_export);
    root->addLayout(row);

    // 片5:键位提示丸(设计 #kbdHint,浮于 playbar 上方,pointer 穿透)。
    // Home/End 留给图导航(片4 记录在案的偏差),文案只列动图键位。
    m_hint = new QLabel(parentWidget() ? parentWidget() : this);
    m_hint->setObjectName(QStringLiteral("playbarKbdHint"));
    m_hint->setTextFormat(Qt::RichText);
    m_hint->setText(QStringLiteral(
        "<span style='color:#f2f4f7;font-family:JetBrains Mono,Consolas'>"
        "空格</span> 播放/暂停 · <span style='color:#f2f4f7;"
        "font-family:JetBrains Mono,Consolas'>, / .</span> 逐帧"));
    m_hint->setStyleSheet(QStringLiteral(
        "color:#c0c5ce;background:rgba(24,27,33,214);"
        "border:1px solid rgba(255,255,255,36);border-radius:999px;"
        "padding:3px 12px;font-size:11px;"));
    m_hint->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_hint->hide();

    hide();
}

void PlaybackBar::syncFrom(const AnimPlaybackController* ctrl) {
    if (!ctrl) {
        hide();
        if (m_hint) m_hint->hide();
        return;
    }
    const int count = ctrl->frameCount();
    const int index = ctrl->frameIndex();
    {   // 高频回写防回环(CompareBar 同教训)。
        QSignalBlocker b(m_scrub);
        if (count > 1) {
            m_scrub->setRange(0, count - 1);
            m_scrub->setValue(qBound(0, index, count - 1));
            // 联审修正:不可向后 seek(CacheNone)时 scrub 只会弹回,
            // 干脆禁用退化为进度显示,不给可拖假象。
            m_scrub->setEnabled(ctrl->canSeekBackward());
        } else {
            m_scrub->setRange(0, 0);
            m_scrub->setEnabled(false);   // 未知帧数:禁 scrub 退化帧号显示
        }
    }
    m_frameLabel->setText(
        count > 0 ? QStringLiteral("帧 <b>%1</b> <span style='color:#c0c5ce'>"
                                   "/ %2</span>").arg(index + 1).arg(count)
                  : QStringLiteral("帧 <b>%1</b>").arg(index + 1));
    const int dur = ctrl->totalDurationMs();
    const int elapsed = ctrl->elapsedMs();
    if (dur > 0 && elapsed >= 0) {
        // 联审修正:已播时长按各帧延时精确累加(等时均摊对变帧率错)。
        m_timeLabel->setText(QStringLiteral("%1s / %2s")
                                 .arg(elapsed / 1000.0, 0, 'f', 1)
                                 .arg(dur / 1000.0, 0, 'f', 1));
        m_timeLabel->show();
    } else {
        m_timeLabel->hide();
    }
    // 播放键图标随态(播放中显暂停);Finished 显播放(=重播)。
    const bool playing =
        ctrl->state() == AnimPlaybackController::State::Playing;
    if (playing != m_playingIconShown) {
        m_playingIconShown = playing;
        const int px = qRound(fontMetrics().height() * 1.33);
        m_play->setIcon(IconRepository::icon(
            playing ? QStringLiteral("pause") : QStringLiteral("play"),
            QColor(0x14, 0x18, 0x1d), px));
        m_play->setAccessibleName(playing ? QStringLiteral("暂停")
                                          : QStringLiteral("播放"));
    }
    {
        QSignalBlocker b(m_loop);
        if (m_loop->isChecked() != ctrl->loopEnabled()) {
            m_loop->setChecked(ctrl->loopEnabled());
            setBtnIcon(m_loop, QStringLiteral("rotate-cw"),
                       qRound(fontMetrics().height() * 1.06),
                       ctrl->loopEnabled() ? kCyan : kHudMuted);
        }
    }
    {
        QSignalBlocker b(m_speedSeg);
        const int idx = ctrl->speedPercent() <= 50 ? 0
                      : ctrl->speedPercent() >= 200 ? 2 : 1;
        if (idx != m_lastSpeedIdx) {
            m_lastSpeedIdx = idx;
            m_speedSeg->setCurrentIndex(idx);
        }
    }
    // 向后 seek 不可用时禁回退键(QMovie 无缓存场景;当前恒开)。
    m_stepBack->setEnabled(ctrl->canSeekBackward());   // 联审低1:不可后退即禁
    show();
    relayout();
    raise();
}

void PlaybackBar::relayout() {
    QWidget* host = parentWidget();
    if (!host) return;
    const int fh = fontMetrics().height();
    const int w = qMin(qRound(fh * 52.0), host->width() - qRound(fh * 3.6));
    if (w <= 0) return;
    adjustSize();
    resize(w, sizeHint().height());
    // 联审低3:小视口/高 DPI 下 y 可为负——钳非负,宁与上缘贴边不外溢。
    move((host->width() - width()) / 2,
         qMax(0, host->height() - height() - qRound(fh * 1.44)));
    if (m_hint) {   // 片5:提示丸贴 playbar 上缘居中,随条显隐。
        m_hint->adjustSize();
        m_hint->move((host->width() - m_hint->width()) / 2,
                     y() - m_hint->height() - qRound(fh * 0.44));
        m_hint->setVisible(!isHidden());   // 显式态口径:未显示祖先下仍随条
        m_hint->raise();
    }
}

void PlaybackBar::applyMetrics() { relayout(); }

void PlaybackBar::paintEvent(QPaintEvent*) {
    // HUD 玻璃胶囊(设计 --hud-bg 0.72 深底 + 1px 白 14% 发丝 + 大圆角)。
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal r = fontMetrics().height() * 0.89;   // radius-lg 16 @ fm≈18
    QRectF box = rect();
    box.adjust(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(QColor(255, 255, 255, 36), 1.0));
    p.setBrush(QColor(24, 27, 33, 214));
    p.drawRoundedRect(box, r, r);
}

}  // namespace janus::ui
