#include <QCoreApplication>
#include "PlaybackBar.h"
#include "AnimPlaybackController.h"
#include "SegmentedControl.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/JanusSlider.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace janus::ui {
using namespace janus::uikit;

namespace {
// HUD 深底固定暗色域(设计 --hud-bg/--hud-text/--hud-muted/--janus-cyan;
// 与 SlideshowWindow HUD 同族,不随主题模式)。
const QColor kHudText(0xF2, 0xF2, 0xF4);
const QColor kHudMuted(0xA9, 0xAC, 0xB5);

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
        // B3-06:浅底深字的气泡,压在深色条上一眼能看到。
        m_bubble->setStyleSheet(QStringLiteral(
            "color:#121722;background:#F2F2F4;border-radius:4px;"
            "padding:1px 6px;font-family:'JetBrains Mono','SF Mono','Menlo','Consolas',monospace;"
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
        const qreal knobR = fontMetrics().height() * 0.47;
        const qreal usable = width() - knobR * 2.0;
        if (usable <= 0) return;
        const qreal cy = height() / 2.0;
        // B3-06:播放头之前的刻度深、之后的浅;每 12 帧一根长刻度。
        const qreal h = qMax<qreal>(3.0, fontMetrics().height() * 0.45);
        const qreal hLong = qMax<qreal>(5.0, fontMetrics().height() * 0.8);
        const int at = value() - minimum();
        for (int k = 1; k < n - 1; ++k) {
            const qreal x = knobR + usable * k / qreal(n - 1);
            const qreal len = k % 12 == 0 ? hLong : h;
            p.setPen(QPen(k <= at ? QColor(0, 0, 0, 89) : QColor(255, 255, 255, 64), 1.0));
            p.drawLine(QPointF(x, cy - len / 2.0), QPointF(x, cy + len / 2.0));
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
        m_bubble->setText(qtTrId("帧 %1").arg(frame + 1));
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
    sp.setColor(QPalette::Highlight, m_accent);              // 浮层强调色填充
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

    // B3-06:播放键 36 圆(强调色实心),其余 30 方钮 6 圆角(@13px 基准字等比)。
    const int small = qRound(fh * 1.7);    // 30
    const int mid = small;
    const int playD = qRound(fh * 2.05);   // 36

    m_first = new QToolButton(this);
    m_first->setObjectName(QStringLiteral("playbarFirst"));
    m_first->setToolTip(qtTrId("首帧"));   // Home / End 留给图片导航
    m_first->setAccessibleName(qtTrId("首帧"));
    m_first->setFixedSize(small, small);
    setBtnIcon(m_first, QStringLiteral("first"), fh, kHudMuted);
    connect(m_first, &QToolButton::clicked, this,
            &PlaybackBar::firstFrameRequested);

    m_stepBack = new QToolButton(this);
    m_stepBack->setObjectName(QStringLiteral("playbarStepBack"));
    m_stepBack->setToolTip(qtTrId("上一帧 (,)"));
    m_stepBack->setAccessibleName(qtTrId("上一帧"));
    m_stepBack->setFixedSize(mid, mid);
    setBtnIcon(m_stepBack, QStringLiteral("step-back"), qRound(fh * 1.11), kHudText);
    connect(m_stepBack, &QToolButton::clicked, this,
            [this]() { emit stepRequested(-1); });

    m_play = new QToolButton(this);
    m_play->setObjectName(QStringLiteral("playbarPlay"));
    m_play->setToolTip(qtTrId("播放 (空格)"));
    m_play->setAccessibleName(qtTrId("播放 / 暂停"));
    m_play->setFixedSize(playD, playD);
    setBtnIcon(m_play, QStringLiteral("play"), qRound(fh * 1.0), m_ink);
    connect(m_play, &QToolButton::clicked, this,
            &PlaybackBar::playToggleRequested);

    m_stepFwd = new QToolButton(this);
    m_stepFwd->setObjectName(QStringLiteral("playbarStepFwd"));
    m_stepFwd->setToolTip(qtTrId("下一帧 (.)"));
    m_stepFwd->setAccessibleName(qtTrId("下一帧"));
    m_stepFwd->setFixedSize(mid, mid);
    setBtnIcon(m_stepFwd, QStringLiteral("step-fwd"), qRound(fh * 1.11), kHudText);
    connect(m_stepFwd, &QToolButton::clicked, this,
            [this]() { emit stepRequested(+1); });

    m_last = new QToolButton(this);
    m_last->setObjectName(QStringLiteral("playbarLast"));
    m_last->setToolTip(qtTrId("末帧"));
    m_last->setAccessibleName(qtTrId("末帧"));
    m_last->setFixedSize(small, small);
    setBtnIcon(m_last, QStringLiteral("last"), fh, kHudMuted);
    connect(m_last, &QToolButton::clicked, this,
            &PlaybackBar::lastFrameRequested);

    m_frameLabel = new QLabel(this);
    m_frameLabel->setObjectName(QStringLiteral("playbarFrame"));
    m_frameLabel->setTextFormat(Qt::RichText);
    m_frameLabel->setStyleSheet(QStringLiteral(
        "color:#F2F2F4;font-family:'JetBrains Mono','SF Mono','Menlo','Consolas',monospace;"
        "font-size:12px;"));
    m_timeLabel = new QLabel(this);
    m_timeLabel->setObjectName(QStringLiteral("playbarTime"));
    m_timeLabel->setStyleSheet(QStringLiteral(
        "color:#A9ACB5;font-family:'JetBrains Mono','SF Mono','Menlo','Consolas',monospace;"
        "font-size:11px;"));
    // 设计稿倍速段前的「速度」小字不写(规则 6,0.5× / 1× / 2× 自明)。
    m_speedSeg = new SegmentedControl(this);
    m_speedSeg->setObjectName(QStringLiteral("playbarSpeedSeg"));
    m_speedSeg->setAccessibleName(qtTrId("播放速度"));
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
    m_loop->setToolTip(qtTrId("循环播放"));
    m_loop->setAccessibleName(qtTrId("循环播放"));
    m_loop->setCheckable(true);
    m_loop->setFixedSize(qRound(fh * 2.0), qRound(fh * 2.0));
    setBtnIcon(m_loop, QStringLiteral("rotate-cw"), qRound(fh * 1.06), kHudMuted);
    connect(m_loop, &QToolButton::toggled, this, [this](bool on) {
        setBtnIcon(m_loop, QStringLiteral("rotate-cw"),
             qRound(fontMetrics().height() * 1.06), on ? m_accent : kHudMuted);
        emit loopToggleRequested(on);
    });

    m_export = new QToolButton(this);
    m_export->setObjectName(QStringLiteral("playbarExport"));
    m_export->setToolTip(qtTrId("导出当前帧为 PNG"));
    m_export->setAccessibleName(qtTrId("导出当前帧"));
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
    row->addWidget(m_speedSeg);
    row->addSpacing(qRound(fh * 0.3));
    row->addWidget(m_loop);
    row->addWidget(m_export);
    root->addLayout(row);

    // 片5 的键位提示丸:B3-06 起不显示(规则 6,键位在各按钮提示里)。对象保留供
    // 旧接口 / 测试查找,一直隐藏。
    m_hint = new QLabel(parentWidget() ? parentWidget() : this);
    m_hint->setObjectName(QStringLiteral("playbarKbdHint"));
    m_hint->setTextFormat(Qt::RichText);
    m_hint->setText(qtTrId(
        "<span style='color:#f2f4f7;font-family:JetBrains Mono,Consolas'>"
        "空格</span> 播放/暂停 · <span style='color:#f2f4f7;"
        "font-family:JetBrains Mono,Consolas'>, / .</span> 逐帧"));
    m_hint->setStyleSheet(QStringLiteral(
        "color:#c0c5ce;background:rgba(24,27,33,214);"
        "border:1px solid rgba(255,255,255,36);border-radius:999px;"
        "padding:3px 12px;font-size:11px;"));
    m_hint->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_hint->hide();

    setAccent(m_accent, m_ink);
    hide();
}

void PlaybackBar::setAccent(const QColor& accent, const QColor& ink) {
    m_accent = accent;
    m_ink = ink;
    setStyleSheet(QStringLiteral(
        "QToolButton{border:0;border-radius:6px;background:transparent;}"
        "QToolButton:hover{background:rgba(255,255,255,26);}"
        "QToolButton#playbarPlay{border-radius:%3px;background:%1;}"
        "QToolButton#playbarPlay:hover{background:%1;}"
        "QPushButton[janusSegment]{background:transparent;border:0;"
        "border-radius:4px;padding:3px 9px;color:#F2F2F4;font-size:11px;}"
        "QPushButton[janusSegment]:hover{background:rgba(255,255,255,20);}"
        "QPushButton[janusSegment]:checked{background:%1;color:%2;font-weight:600;}")
        .arg(accent.name(), ink.name()).arg(m_play ? m_play->width() / 2 : 18));
    if (m_scrub) {
        QPalette sp = m_scrub->palette();
        sp.setColor(QPalette::Highlight, accent);
        m_scrub->setPalette(sp);
    }
    if (m_play)
        m_play->setIcon(IconRepository::icon(
            m_playingIconShown ? QStringLiteral("pause") : QStringLiteral("play"), ink,
            qRound(fontMetrics().height() * 1.0)));
    if (m_loop)
        setBtnIcon(m_loop, QStringLiteral("rotate-cw"), qRound(fontMetrics().height() * 1.06),
                   m_loop->isChecked() ? accent : kHudMuted);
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
    // B3-06:「帧 18 / 48」,当前帧号用浮层强调色加粗。
    const QString cur = QStringLiteral("<span style='color:%1;font-weight:600'>%2</span>")
                            .arg(m_accent.name()).arg(index + 1);
    m_frameLabel->setText(count > 0 ? qtTrId("帧 %1 / %2").arg(cur).arg(count)
                                    : qtTrId("帧 %1").arg(cur));
    const int dur = ctrl->totalDurationMs();
    const int elapsed = ctrl->elapsedMs();
    if (dur > 0 && elapsed >= 0) {
        // 联审修正:已播时长按各帧延时精确累加(等时均摊对变帧率错)。
        m_timeLabel->setText(QStringLiteral("%1 / %2 s")
                                 .arg(elapsed / 1000.0, 0, 'f', 2)
                                 .arg(dur / 1000.0, 0, 'f', 2));
        m_timeLabel->show();
    } else {
        m_timeLabel->hide();
    }
    // 播放键图标随态(播放中显暂停);Finished 显播放(=重播)。
    const bool playing =
        ctrl->state() == AnimPlaybackController::State::Playing;
    if (playing != m_playingIconShown) {
        m_playingIconShown = playing;
        const int px = qRound(fontMetrics().height() * 1.0);
        m_play->setIcon(IconRepository::icon(
            playing ? QStringLiteral("pause") : QStringLiteral("play"), m_ink, px));
        m_play->setAccessibleName(playing ? qtTrId("暂停")
                                          : qtTrId("播放"));
        m_play->setToolTip(playing ? qtTrId("暂停 (空格)") : qtTrId("播放 (空格)"));
    }
    {
        QSignalBlocker b(m_loop);
        if (m_loop->isChecked() != ctrl->loopEnabled()) {
            m_loop->setChecked(ctrl->loopEnabled());
            setBtnIcon(m_loop, QStringLiteral("rotate-cw"),
                       qRound(fontMetrics().height() * 1.06),
                       ctrl->loopEnabled() ? m_accent : kHudMuted);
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
    const int w = qMin(qRound(fh * 50.6), host->width() - qRound(fh * 3.6));   // 设计 860
    if (w <= 0) return;
    adjustSize();
    resize(w, sizeHint().height());
    // 联审低3:小视口/高 DPI 下 y 可为负——钳非负,宁与上缘贴边不外溢。
    move((host->width() - width()) / 2,
         qMax(0, host->height() - height() - qRound(fh * 0.95)));   // 离底 16
}

void PlaybackBar::applyMetrics() { relayout(); }

void PlaybackBar::paintEvent(QPaintEvent*) {
    // HUD 玻璃胶囊(设计 --hud-bg 0.72 深底 + 1px 白 14% 发丝 + 大圆角)。
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal r = fontMetrics().height() * 0.82;   // 设计 14
    QRectF box = rect();
    box.adjust(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(QColor(242, 242, 244, 31), 1.0));
    p.setBrush(QColor(0x12, 0x14, 0x17, 219));       // B3-06 rgba(18,20,23,.86)
    p.drawRoundedRect(box, r, r);
}

}  // namespace janus::ui
