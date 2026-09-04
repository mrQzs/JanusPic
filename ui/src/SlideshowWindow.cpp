#include "SlideshowWindow.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"   // S-SLIDE 片2:UI-Kit 药丸滑杆
#include "SegmentedControl.h"       // S-SLIDE 片2:转场/顺序段选
#include "SettingsForm.h"           // S-SLIDE 片2:JanusSwitch 胶囊开关
#include "SlideshowController.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageMetadata.h"
#include "janus/core/ThemeTokens.h"   // S-SLIDE 片1:HUD 选中态取青锚点
#include "janus/plugin/IFavoritesService.h"

#include <QCloseEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QSlider>
#include <QTimer>
#include <QVariantAnimation>
#include <QtConcurrentRun>

#include <limits>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr const char* kDarkBg = "#05070a";

QString mmss(qint64 ms) {
    const qint64 s = ms / 1000;
    return QStringLiteral("%1:%2").arg(s / 60)
        .arg(s % 60, 2, 10, QLatin1Char('0'));
}
}  // namespace

// ---- 分段刻度进度条（每张一段，当前段实时填充，点击段跳转） -----------

class SlideshowWindow::TickBar final : public QWidget {
public:
    explicit TickBar(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("ssTicks"));
        setMinimumHeight(fontMetrics().height() / 2);
        setCursor(Qt::PointingHandCursor);
    }
    void setState(int count, int cur, double frac) {
        m_count = count;
        m_cur = cur;
        m_frac = qBound(0.0, frac, 1.0);
        update();
    }
    std::function<void(int)> onJump;   // 点击段回调（播放序位置）

protected:
    void paintEvent(QPaintEvent*) override {
        if (m_count <= 0) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const double gap = 3.0;
        const double w = (width() - gap * (m_count - 1)) / double(m_count);
        for (int i = 0; i < m_count; ++i) {
            const QRectF seg(i * (w + gap), 0.0, w, double(height()));
            QColor base(255, 255, 255, 56);
            p.setPen(Qt::NoPen);
            p.setBrush(base);
            p.drawRoundedRect(seg, 2, 2);
            if (i < m_cur) {
                p.setBrush(QColor(255, 255, 255, 190));   // 已放完的段
                p.drawRoundedRect(seg, 2, 2);
            } else if (i == m_cur) {
                QRectF fill = seg;
                fill.setWidth(qMax(2.0, w * m_frac));      // 当前段实时填充
                p.setBrush(QColor(0x1c, 0xa2, 0xc3, 230));
                p.drawRoundedRect(fill, 2, 2);
            }
        }
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (m_count > 0 && onJump) {
            const int seg = qBound(0, int(e->position().x() * m_count / qMax(1, width())),
                                   m_count - 1);
            onJump(seg);
        }
        e->accept();
    }

private:
    int m_count = 0;
    int m_cur = 0;
    double m_frac = 0.0;
};

// ---- 窗口 ---------------------------------------------------------------

SlideshowWindow::SlideshowWindow(janus::core::IImageSourceRegistry* sources,
                                 const QStringList& paths, int startIndex,
                                 const SlideshowSettings& settings,
                                 QWidget* parent)
    : QWidget(parent, Qt::Window), m_sources(sources),
      m_paths(paths),
      m_transitionKind(settings.transition),
      m_kenBurns(settings.kenBurns),
      m_showInfo(settings.showInfo) {
    setObjectName(QStringLiteral("slideshowWindow"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    applyHudStyleSheet();

    m_decodePool.setMaxThreadCount(2);
    m_decodePool.setExpiryTimeout(-1);
    m_decoded.setMaxCost(256 * 1024);   // 预取缓存上限约 256 MiB
    m_decodeGeneration = std::make_shared<std::atomic<quint64>>(0);

    m_ctrl = new SlideshowController(this);
    m_ctrl->setIntervalSec(settings.intervalSec);
    m_ctrl->setLoop(settings.loop);
    if (settings.shuffle)
        m_ctrl->setOrder(SlideshowController::Order::Shuffle);

    buildChrome();
    buildSettingsPopover();

    // 双层交叉转场（设计 .42s）。
    m_transition = new QVariantAnimation(this);
    m_transition->setDuration(420);
    m_transition->setStartValue(0.0);
    m_transition->setEndValue(1.0);
    m_transition->setEasingCurve(QEasingCurve::InOutCubic);
    connect(m_transition, &QVariantAnimation::valueChanged, this,
            [this](const QVariant&) { update(); });
    connect(m_transition, &QVariantAnimation::finished, this, [this] {
        m_previous = QImage();
        update();
    });

    connect(m_ctrl, &SlideshowController::indexChanged, this,
            &SlideshowWindow::onIndexChanged);
    connect(m_ctrl, &SlideshowController::playingChanged, this,
            &SlideshowWindow::onPlayingChanged);
    connect(m_ctrl, &SlideshowController::finished, this, [this] {
        showChrome();
        if (m_idleTimer) m_idleTimer->stop();   // 末张：控制条常显
    });

    m_idleTimer = new QTimer(this);
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(3000);
    connect(m_idleTimer, &QTimer::timeout, this, &SlideshowWindow::hideChrome);

    // 进度/运镜节拍：播放中 ~10fps 更新进度段与 Ken Burns。
    m_frameTimer = new QTimer(this);
    m_frameTimer->setInterval(100);
    connect(m_frameTimer, &QTimer::timeout, this, [this] {
        if (m_ticks && m_ctrl) {
            const double frac = double(m_ctrl->slideElapsedMs())
                / qMax(1, m_ctrl->intervalSec() * 1000);
            m_ticks->setState(m_ctrl->count(), m_ctrl->playOrderPos(), frac);
        }
        updateTimeLabel();
        if (m_kenBurns) update();
    });

    m_ctrl->start(paths, startIndex);   // 触发首帧 indexChanged
    onPlayingChanged(m_ctrl->playing());
    showChrome();
}

SlideshowWindow::~SlideshowWindow() {
    if (m_decodeGeneration)
        m_decodeGeneration->fetch_add(1, std::memory_order_acq_rel);
    for (auto* watcher : m_decodeWatchers)
        disconnect(watcher, nullptr, this, nullptr);
    m_decodePool.clear();
    m_decodePool.waitForDone();
}

// S-SLIDE 片1(设计 slideshow.css):HUD 深底固定暗色域样式表;尺寸按
// 当前字高派生注入(复核修正 M1:字号/DPR 变化经 refreshHudMetrics 重施)。
void SlideshowWindow::applyHudStyleSheet() {
    const int fhQss = fontMetrics().height();
    const int playD = qRound(fhQss * 2.78);   // 设计 .cbtn.play 50 @ fm≈18
    setStyleSheet(QStringLiteral(
        "#slideshowWindow{background:%1;}"
        "#ssTopBar,#ssControls,#ssSetPop{background:rgba(18,20,26,176);border-radius:12px;}"
        "#ssName{color:#f3f5f7;font-size:20px;font-weight:600;}"
        "#ssExif{color:#aeb6c2;font-family:'JetBrains Mono','Consolas','Microsoft YaHei',monospace;font-size:13px;}"
        "#ssCounter{color:#dbe0e6;font-family:'JetBrains Mono','Consolas','Microsoft YaHei',monospace;font-size:15px;}"
        "#ssTime{color:#dbe0e6;font-family:'JetBrains Mono','Consolas',monospace;font-size:13px;}"
        "#ssSetPop QLabel{color:#e8eaee;}"
        "#ssControls QPushButton,#ssSetPop QPushButton{color:#e8eaee;background:transparent;"
        "border:0;border-radius:8px;padding:8px 12px;font-size:16px;}"
        "#ssControls QPushButton{padding:0;}"
        "#ssControls QPushButton:hover,#ssSetPop QPushButton:hover{background:rgba(255,255,255,28);}"
        "#ssControls QPushButton:checked,#ssSetPop QPushButton:checked{color:#1ca2c3;}"
        // 复核修正 M2:窗级 #ssSetPop QPushButton 规则会盖掉全局 UI-Kit 的
        // janusSegment 段(窗自有样式表在级联中胜出)——HUD 内补分段专属
        // 规则(设计 .popseg:透明段钮/选中白 14% 底白字)。
        "#ssSetPop QPushButton[janusSegment]{background:transparent;border:0;"
        "border-radius:4px;padding:4px 10px;color:#c7ccd4;font-size:12px;}"
        "#ssSetPop QPushButton[janusSegment]:hover{background:rgba(255,255,255,20);}"
        "#ssSetPop QPushButton[janusSegment]:checked{background:rgba(255,255,255,36);"
        "color:#ffffff;}"
        // 播放键白圆底:须带祖先提特异度——「#ssControls QPushButton」是
        // (id+类型)权重,裸「#ssPlay」会被其 transparent 覆盖(实测)。
        "#ssControls #ssPlay{border-radius:%2px;background:rgba(255,255,255,242);}"
        "#ssControls #ssPlay:hover{background:#ffffff;}"
        "#ssSep{background:rgba(255,255,255,30);}"
        // 复核修正 M2(补):QLabel#id 与 #ssSetPop QLabel 同特异度,靠
        // 书写顺序在后胜出——保持本组规则位于通配标签规则之后。
        "QLabel#ssSetPopSection{color:#9aa0aa;font-size:11px;font-weight:600;"
        "letter-spacing:1px;}"
        "QLabel#ssSetPopDesc{color:#8b919c;font-size:11px;}")
        .arg(QString::fromUtf8(kDarkBg))
        .arg(playD / 2));
}

// 复核修正 M1:HUD 度量/位图集中重施——字号(changeEvent FontChange)与
// DPR(event 内 DevicePixelRatioChange,Qt6 不转发进 changeEvent,记忆
// 条目)变化时按当前 fontMetrics 重算尺寸并重渲图标(含当前勾选态)。
void SlideshowWindow::refreshHudMetrics() {
    if (!m_controls) return;
    applyHudStyleSheet();
    const int fh = fontMetrics().height();
    const int btnD = qRound(fh * 2.11);
    const int optD = qRound(fh * 2.0);
    const int playD = qRound(fh * 2.78);
    const auto btn = [this](const char* n) {
        return m_controls->findChild<QPushButton*>(QLatin1String(n));
    };
    if (auto* b = btn("ssPrev")) {
        b->setFixedSize(btnD, btnD);
        setHudIcon(b, QStringLiteral("prev"), false);
    }
    if (auto* b = btn("ssNext")) {
        b->setFixedSize(btnD, btnD);
        setHudIcon(b, QStringLiteral("next"), false);
    }
    if (auto* b = btn("ssSettings")) {
        b->setFixedSize(optD, optD);
        setHudIcon(b, QStringLiteral("settings"), false);
    }
    if (auto* b = btn("ssClose")) {
        b->setFixedSize(optD, optD);
        setHudIcon(b, QStringLiteral("fullscreen-exit"), false);
    }
    if (m_loopBtn) {
        m_loopBtn->setFixedSize(optD, optD);
        setHudIcon(m_loopBtn, QStringLiteral("rotate-cw"), m_loopBtn->isChecked());
    }
    if (m_shuffleBtn) {
        m_shuffleBtn->setFixedSize(optD, optD);
        setHudIcon(m_shuffleBtn, QStringLiteral("shuffle"),
                   m_shuffleBtn->isChecked());
    }
    if (m_infoBtn) {
        m_infoBtn->setFixedSize(optD, optD);
        setHudIcon(m_infoBtn, QStringLiteral("info"), m_infoBtn->isChecked());
    }
    if (m_playBtn) {
        m_playBtn->setFixedSize(playD, playD);
        if (m_ctrl) onPlayingChanged(m_ctrl->playing());   // 播放键图标重渲
    }
    if (auto* sep = m_controls->findChild<QFrame*>(QStringLiteral("ssSep")))
        sep->setFixedSize(1, qRound(fh * 1.22));
}

void SlideshowWindow::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange
        || e->type() == QEvent::ApplicationFontChange)
        refreshHudMetrics();
}

bool SlideshowWindow::event(QEvent* e) {
    const bool r = QWidget::event(e);
    // DevicePixelRatioChange 在 event() 内部消化不进 changeEvent(Qt6),
    // 基类处理完再重渲位图图标(烙色像素随 DPR)。
    if (e->type() == QEvent::DevicePixelRatioChange) refreshHudMetrics();
    return r;
}

void SlideshowWindow::buildChrome() {
    // 顶部信息浮层：文件名 + EXIF 行（快门·光圈·ISO·相机）+ 计数。
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("ssTopBar"));
    auto* th = new QHBoxLayout(m_topBar);
    th->setContentsMargins(18, 10, 18, 10);
    auto* names = new QVBoxLayout;
    names->setSpacing(2);
    m_nameLabel = new QLabel(m_topBar);
    m_nameLabel->setObjectName(QStringLiteral("ssName"));
    m_exifLabel = new QLabel(m_topBar);
    m_exifLabel->setObjectName(QStringLiteral("ssExif"));
    names->addWidget(m_nameLabel);
    names->addWidget(m_exifLabel);
    m_counterLabel = new QLabel(m_topBar);
    m_counterLabel->setObjectName(QStringLiteral("ssCounter"));
    // D9 ★ 收藏:服务注入前隐藏;点击 toggle 当前图并刷新 ★ 态。
    m_favBtn = new QPushButton(m_topBar);
    m_favBtn->setObjectName(QStringLiteral("ssFavorite"));
    m_favBtn->setFlat(true);
    m_favBtn->setCursor(Qt::PointingHandCursor);
    m_favBtn->hide();
    connect(m_favBtn, &QPushButton::clicked, this, [this] {
        auto* svc = m_favoritesProvider ? m_favoritesProvider() : nullptr;
        if (!svc || !m_ctrl) { refreshFavoriteButton(); return; }
        const QString path = m_ctrl->currentPath();
        if (path.isEmpty()) return;
        svc->toggle(path);
        refreshFavoriteButton();
        showChrome();
    });
    th->addLayout(names);
    th->addStretch(1);
    th->addWidget(m_favBtn);
    th->addSpacing(8);
    th->addWidget(m_counterLabel);

    // 底部控制条：刻度进度 + 时间 + 传输键 + 开关组 + 设置/退出。
    m_controls = new QWidget(this);
    m_controls->setObjectName(QStringLiteral("ssControls"));
    auto* cv = new QVBoxLayout(m_controls);
    cv->setContentsMargins(14, 10, 14, 10);
    cv->setSpacing(6);

    auto* progressRow = new QHBoxLayout;
    m_ticks = new TickBar(m_controls);
    m_ticks->onJump = [this](int pos) {
        // 点击段跳转：按播放序推进到该位置（顺序模式=真实索引）。
        if (!m_ctrl) return;
        const int delta = pos - m_ctrl->playOrderPos();
        for (int i = 0; i < qAbs(delta); ++i)
            delta > 0 ? m_ctrl->next() : m_ctrl->previous();
        showChrome();
    };
    m_timeLabel = new QLabel(m_controls);
    m_timeLabel->setObjectName(QStringLiteral("ssTime"));
    progressRow->addWidget(m_ticks, /*stretch=*/1);
    progressRow->addWidget(m_timeLabel);
    cv->addLayout(progressRow);

    // S-SLIDE 片1:传输/开关键全图标化(设计 .cbtn 38 / .opt 36 / .cbtn.play
    // 50 实心白);勾选态图标重打为青(HUD 深底,IconRepository 烙色位图)。
    auto* ch = new QHBoxLayout;
    ch->setSpacing(6);
    const int fh = fontMetrics().height();
    const int btnD = qRound(fh * 2.11);   // .cbtn 38 @ fm≈18
    const int optD = qRound(fh * 2.0);    // .opt 36
    const int playD = qRound(fh * 2.78);  // .cbtn.play 50
    auto* prev = new QPushButton(m_controls);
    prev->setObjectName(QStringLiteral("ssPrev"));
    prev->setToolTip(QStringLiteral("上一张 (←)"));
    prev->setAccessibleName(QStringLiteral("上一张"));
    prev->setFixedSize(btnD, btnD);
    setHudIcon(prev, QStringLiteral("prev"), false);
    m_playBtn = new QPushButton(m_controls);
    m_playBtn->setObjectName(QStringLiteral("ssPlay"));
    m_playBtn->setToolTip(QStringLiteral("播放 / 暂停 (空格)"));
    m_playBtn->setAccessibleName(QStringLiteral("播放 / 暂停"));
    m_playBtn->setFixedSize(playD, playD);
    auto* next = new QPushButton(m_controls);
    next->setObjectName(QStringLiteral("ssNext"));
    next->setToolTip(QStringLiteral("下一张 (→)"));
    next->setAccessibleName(QStringLiteral("下一张"));
    next->setFixedSize(btnD, btnD);
    setHudIcon(next, QStringLiteral("next"), false);
    m_loopBtn = new QPushButton(m_controls);
    m_loopBtn->setObjectName(QStringLiteral("ssLoop"));
    m_loopBtn->setCheckable(true);
    m_loopBtn->setChecked(m_ctrl->loop());
    m_loopBtn->setToolTip(QStringLiteral("循环播放"));
    m_loopBtn->setAccessibleName(QStringLiteral("循环播放"));
    m_loopBtn->setFixedSize(optD, optD);
    setHudIcon(m_loopBtn, QStringLiteral("rotate-cw"), m_loopBtn->isChecked());
    m_shuffleBtn = new QPushButton(m_controls);
    m_shuffleBtn->setObjectName(QStringLiteral("ssShuffle"));
    m_shuffleBtn->setCheckable(true);
    // 持久化 shuffle 读入后 UI 同步(connect 前设置,避免重复 applyShuffle)。
    m_shuffleBtn->setChecked(m_ctrl->order() == SlideshowController::Order::Shuffle);
    m_shuffleBtn->setToolTip(QStringLiteral("随机顺序"));
    m_shuffleBtn->setAccessibleName(QStringLiteral("随机顺序"));
    m_shuffleBtn->setFixedSize(optD, optD);
    setHudIcon(m_shuffleBtn, QStringLiteral("shuffle"), m_shuffleBtn->isChecked());
    m_infoBtn = new QPushButton(m_controls);
    m_infoBtn->setObjectName(QStringLiteral("ssInfo"));
    m_infoBtn->setCheckable(true);
    m_infoBtn->setChecked(m_showInfo);
    m_infoBtn->setToolTip(QStringLiteral("显示信息浮层"));
    m_infoBtn->setAccessibleName(QStringLiteral("显示信息浮层"));
    m_infoBtn->setFixedSize(optD, optD);
    setHudIcon(m_infoBtn, QStringLiteral("info"), m_infoBtn->isChecked());
    auto* setBtn = new QPushButton(m_controls);
    setBtn->setObjectName(QStringLiteral("ssSettings"));
    setBtn->setToolTip(QStringLiteral("放映设置"));
    setBtn->setAccessibleName(QStringLiteral("放映设置"));
    setBtn->setFixedSize(optD, optD);
    setHudIcon(setBtn, QStringLiteral("settings"), false);
    auto* closeBtn = new QPushButton(m_controls);
    closeBtn->setObjectName(QStringLiteral("ssClose"));
    closeBtn->setToolTip(QStringLiteral("退出放映 (Esc)"));
    closeBtn->setAccessibleName(QStringLiteral("退出放映"));
    closeBtn->setFixedSize(optD, optD);
    setHudIcon(closeBtn, QStringLiteral("fullscreen-exit"), false);
    // 勾选态图标重打(QSS :checked 只改字色,位图图标须重渲)。
    for (QPushButton* b : {m_loopBtn, m_shuffleBtn, m_infoBtn}) {
        const QString id = b == m_loopBtn ? QStringLiteral("rotate-cw")
                         : b == m_shuffleBtn ? QStringLiteral("shuffle")
                                             : QStringLiteral("info");
        connect(b, &QPushButton::toggled, this,
                [this, b, id](bool on) { setHudIcon(b, id, on); });
    }
    // 设计 .csep:开关组与设置/退出之间 1×22 竖分隔线。
    auto* sep = new QFrame(m_controls);
    sep->setObjectName(QStringLiteral("ssSep"));
    sep->setFrameShape(QFrame::NoFrame);
    sep->setFixedSize(1, qRound(fh * 1.22));
    ch->addWidget(prev);
    ch->addWidget(m_playBtn);
    ch->addWidget(next);
    ch->addSpacing(12);
    ch->addWidget(m_loopBtn);
    ch->addWidget(m_shuffleBtn);
    ch->addWidget(m_infoBtn);
    ch->addSpacing(6);
    ch->addWidget(sep);
    ch->addSpacing(6);
    ch->addWidget(setBtn);
    ch->addWidget(closeBtn);
    cv->addLayout(ch);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 22, 24, 28);
    root->addWidget(m_topBar);
    root->addStretch(1);
    auto* crow = new QHBoxLayout;
    crow->addStretch(1);
    crow->addWidget(m_controls);
    crow->addStretch(1);
    root->addLayout(crow);

    connect(prev, &QPushButton::clicked, this, [this] { m_ctrl->previous(); showChrome(); });
    connect(m_playBtn, &QPushButton::clicked, this, [this] { m_ctrl->togglePlay(); showChrome(); });
    connect(next, &QPushButton::clicked, this, [this] { m_ctrl->next(); showChrome(); });
    connect(m_loopBtn, &QPushButton::toggled, this, [this](bool on) { m_ctrl->setLoop(on); showChrome(); });
    connect(m_shuffleBtn, &QPushButton::toggled, this, [this](bool on) { applyShuffle(on); showChrome(); });
    connect(m_infoBtn, &QPushButton::toggled, this, [this](bool on) {
        m_showInfo = on;
        m_topBar->setVisible(on);
        showChrome();
    });
    connect(setBtn, &QPushButton::clicked, this, [this] {
        m_setPop->setVisible(!m_setPop->isVisible());
        if (m_setPop->isVisible()) {
            m_setPop->raise();
            m_setPop->move(width() - m_setPop->width() - 32,
                           height() - m_setPop->height() - m_controls->height() - 48);
        }
        showChrome();
    });
    connect(closeBtn, &QPushButton::clicked, this, [this] { close(); });
}

void SlideshowWindow::buildSettingsPopover() {
    // S-SLIDE 片2(设计 .setpop):UI-Kit 收编——间隔换 JanusSlider,转场/
    // 顺序换 SegmentedControl,Ken Burns/循环/信息换 JanusSwitch 胶囊,分节
    // 小帽头(播放/画面)。背景音乐依赖 Qt Multimedia,记遗留不塞空壳。
    m_setPop = new QFrame(this);
    m_setPop->setObjectName(QStringLiteral("ssSetPop"));
    // 深底 HUD 调色板:自绘件(滑杆/开关)取调色板着色——Highlight=青锚点
    // (恒定语义)、Base=浮层深底(滑钮描边)、Window/WindowText=深底/浅字
    // (轨道混色基)。分段钮走窗级 QSS(#ssSetPop QPushButton:checked 青字)。
    QPalette pop = palette();
    const QColor dark(18, 20, 26);
    pop.setColor(QPalette::Window, dark);
    pop.setColor(QPalette::WindowText, QColor(0xe8, 0xea, 0xee));
    pop.setColor(QPalette::Base, dark);
    pop.setColor(QPalette::Highlight,
                 janus::core::tokenColor(janus::plugin::ThemeToken::AccentCyan,
                                         janus::plugin::ThemeMode::Dark));
    pop.setColor(QPalette::HighlightedText, QColor(0x14, 0x18, 0x1d));
    m_setPop->setPalette(pop);

    auto* lay = new QVBoxLayout(m_setPop);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(7);
    const auto section = [this, lay](const QString& t) {
        auto* l = new QLabel(t, m_setPop);
        l->setObjectName(QStringLiteral("ssSetPopSection"));
        lay->addWidget(l);
    };

    section(QStringLiteral("播放"));

    auto* intervalRow = new QHBoxLayout;
    intervalRow->addWidget(new QLabel(QStringLiteral("切换间隔"), m_setPop));
    m_intervalSlider = new JanusSlider(m_setPop);
    m_intervalSlider->setObjectName(QStringLiteral("ssIntervalSlider"));
    // 复核修正 H1:窗级样式表在场时调色板不向子树可靠传播——自绘件逐个
    // 直接上 HUD 调色板(paintEvent 读自身 palette)。
    m_intervalSlider->setPalette(pop);
    m_intervalSlider->setAccessibleName(QStringLiteral("切换间隔"));
    // 间隔范围统一 1-30s(设置页 P25 全局定义;浮层稿 2-15 从属)。
    m_intervalSlider->setRange(1, 30);
    m_intervalSlider->setValue(m_ctrl->intervalSec());
    m_intervalValue = new QLabel(QStringLiteral("%1s").arg(m_ctrl->intervalSec()),
                                 m_setPop);
    m_intervalValue->setObjectName(QStringLiteral("ssIntervalValue"));
    connect(m_intervalSlider, &QSlider::valueChanged, this, [this](int v) {
        m_ctrl->setIntervalSec(v);
        m_intervalValue->setText(QStringLiteral("%1s").arg(v));
        updateTimeLabel();
    });
    intervalRow->addWidget(m_intervalSlider, /*stretch=*/1);
    intervalRow->addWidget(m_intervalValue);
    lay->addLayout(intervalRow);

    lay->addWidget(new QLabel(QStringLiteral("转场效果"), m_setPop));
    auto* transSeg = new SegmentedControl(m_setPop);
    transSeg->setObjectName(QStringLiteral("ssTransitionSeg"));
    // 段序沿用既有 kind 语义(0无/1淡入/2滑动/3缩放),不做持久值迁移;
    // 与设计稿段序差异属陈列顺序,不改语义。
    transSeg->setSegments({QStringLiteral("无"), QStringLiteral("淡入"),
                           QStringLiteral("滑动"), QStringLiteral("缩放")});
    transSeg->setCurrentIndex(m_transitionKind);
    connect(transSeg, &SegmentedControl::currentIndexChanged, this,
            [this](int i) { m_transitionKind = i; });
    lay->addWidget(transSeg);

    // 开关行:左标签(可带描述)+ 右胶囊开关(设计 .set-row + .tsw)。
    const auto switchRow = [this, lay](const QString& title,
                                       const QString& desc,
                                       const QString& name,
                                       bool checked) {
        auto* row = new QHBoxLayout;
        if (desc.isEmpty()) {
            row->addWidget(new QLabel(title, m_setPop));
        } else {
            auto* labels = new QVBoxLayout;
            labels->setSpacing(1);
            labels->addWidget(new QLabel(title, m_setPop));
            auto* d = new QLabel(desc, m_setPop);
            d->setObjectName(QStringLiteral("ssSetPopDesc"));
            labels->addWidget(d);
            row->addLayout(labels);
        }
        row->addStretch(1);
        auto* sw = new JanusSwitch(m_setPop);
        sw->setObjectName(name);
        sw->setChecked(checked);
        sw->setPalette(m_setPop->palette());   // 复核修正 H1:直接上 HUD 调色板
        sw->setAccessibleName(title);          // 复核修正 H2:无文本开关须有名
        row->addWidget(sw);
        lay->addLayout(row);
        return sw;
    };

    auto* kbSwitch = switchRow(QStringLiteral("Ken Burns 运镜"),
                               QStringLiteral("缓慢平移与缩放"),
                               QStringLiteral("ssKenBurns"), m_kenBurns);
    connect(kbSwitch, &QCheckBox::toggled, this, [this](bool on) {
        m_kenBurns = on;
        update();
    });

    section(QStringLiteral("画面"));

    auto* orderRow = new QHBoxLayout;
    orderRow->addWidget(new QLabel(QStringLiteral("播放顺序"), m_setPop));
    orderRow->addStretch(1);
    m_orderSeg = new SegmentedControl(m_setPop);
    m_orderSeg->setObjectName(QStringLiteral("ssOrderSeg"));
    m_orderSeg->setSegments({QStringLiteral("顺序"), QStringLiteral("随机")});
    m_orderSeg->setCurrentIndex(m_shuffleBtn->isChecked() ? 1 : 0);
    connect(m_orderSeg, &SegmentedControl::currentIndexChanged, this,
            [this](int i) {
        m_shuffleBtn->setChecked(i == 1);   // 联动控制条随机钮 → applyShuffle
    });
    orderRow->addWidget(m_orderSeg);
    lay->addLayout(orderRow);

    // 循环/信息浮层镜像行(设计 .setpop 同列),与控制条按钮双向同步
    // (setChecked/setCurrentIndex 均值变才发信号,天然去环)。
    auto* loopSw = switchRow(QStringLiteral("循环播放"), QString(),
                             QStringLiteral("ssLoopSwitch"),
                             m_loopBtn->isChecked());
    connect(loopSw, &QCheckBox::toggled, this,
            [this](bool on) { m_loopBtn->setChecked(on); });
    connect(m_loopBtn, &QPushButton::toggled, loopSw,
            [loopSw](bool on) { loopSw->setChecked(on); });
    auto* infoSw = switchRow(QStringLiteral("显示信息浮层"), QString(),
                             QStringLiteral("ssInfoSwitch"),
                             m_infoBtn->isChecked());
    connect(infoSw, &QCheckBox::toggled, this,
            [this](bool on) { m_infoBtn->setChecked(on); });
    connect(m_infoBtn, &QPushButton::toggled, infoSw,
            [infoSw](bool on) { infoSw->setChecked(on); });

    m_setPop->adjustSize();
    m_setPop->hide();
}

void SlideshowWindow::onIndexChanged(int index, const QString& path) {
    const quint64 generation =
        m_decodeGeneration->fetch_add(1, std::memory_order_acq_rel) + 1;
    m_requestedPath = path;
    m_nameLabel->setText(QFileInfo(path).fileName());
    refreshFavoriteButton();   // D9:★ 态随换片刷新
    updateInfoOverlay(QString());
    m_counterLabel->setText(QStringLiteral("%1 / %2")
                                .arg(index + 1).arg(m_ctrl->count()));
    if (m_ticks)
        m_ticks->setState(m_ctrl->count(), m_ctrl->playOrderPos(), 0.0);
    updateTimeLabel();
    update();

    if (const QImage* image = m_decoded.object(path)) {
        SlideDecodeResult ready;
        ready.generation = generation;
        ready.path = path;
        ready.image = *image;
        ready.exifText = m_exifCache.value(path);
        applyDecodedSlide(ready);
    } else {
        requestDecode(path, generation);
    }

    // 当前图先入队；空闲槽随后预取自然序相邻两张。乱序模式下仍可提升
    // 手动前后翻的命中率，且所有结果都受 requestedPath 校验。
    if (index + 1 < m_paths.size()) requestDecode(m_paths.at(index + 1), generation);
    if (index > 0) requestDecode(m_paths.at(index - 1), generation);
}

void SlideshowWindow::requestDecode(const QString& path, quint64 generation) {
    if (path.isEmpty() || m_decodeInFlight.contains(path)
        || m_decoded.contains(path))
        return;
    m_decodeInFlight.insert(path);
    auto* watcher = new QFutureWatcher<SlideDecodeResult>(this);
    m_decodeWatchers.push_back(watcher);
    connect(watcher, &QFutureWatcher<SlideDecodeResult>::finished, this,
            [this, watcher] {
        const SlideDecodeResult result = watcher->result();
        m_decodeWatchers.removeAll(watcher);
        m_decodeInFlight.remove(result.path);
        watcher->deleteLater();
        if (m_closeWhenIdle) {
            if (m_decodeWatchers.isEmpty())
                QTimer::singleShot(0, this, &QWidget::close);
            return;
        }

        if (result.stale) {
            // 同一路径原先只是旧代际预取、现在却成了当前图：立即以最新
            // 代际重排，避免被 in-flight 去重后永远没有当前请求。
            if (result.path == m_requestedPath)
                requestDecode(result.path,
                              m_decodeGeneration->load(std::memory_order_acquire));
            return;
        }
        if (!result.image.isNull()) cacheDecodedSlide(result);
        if (result.path == m_requestedPath && !result.image.isNull())
            applyDecodedSlide(result);
    });

    auto* sources = m_sources;
    const auto token = m_decodeGeneration;
    watcher->setFuture(QtConcurrent::run(
        &m_decodePool, [sources, path, token, generation] {
            SlideDecodeResult result;
            result.generation = generation;
            result.path = path;
            if (token->load(std::memory_order_acquire) != generation) {
                result.stale = true;
                return result;
            }
            try {
                janus::base::HeavyWorkPermit permit;
                if (token->load(std::memory_order_acquire) != generation) {
                    result.stale = true;
                    return result;
                }
                if (sources) {
                    if (auto stream = sources->open(path))
                        result.image = stream->readFrame(0);
                }
                if (result.image.isNull()) return result;

                const auto meta = janus::core::readImageMetadata(path);
                QStringList parts;
                const QString exposure = janus::core::exposureSummary(meta);
                if (!exposure.isEmpty()) parts << exposure;
                if (!meta.cameraModel.isEmpty()) parts << meta.cameraModel;
                result.exifText = parts.join(QStringLiteral(" · "));
            } catch (...) {
                result.image = QImage();
                result.exifText.clear();
            }
            return result;
        }));
}

void SlideshowWindow::cacheDecodedSlide(const SlideDecodeResult& result) {
    const qint64 kb = qMax<qint64>(1, result.image.sizeInBytes() / 1024);
    const int cost = int(qMin<qint64>(kb, std::numeric_limits<int>::max()));
    if (!m_decoded.insert(result.path, new QImage(result.image), cost)) return;
    m_exifCache.insert(result.path, result.exifText);
    m_cacheOrder.removeAll(result.path);
    m_cacheOrder.push_back(result.path);
    while (m_cacheOrder.size() > 8) {
        const QString old = m_cacheOrder.takeFirst();
        m_decoded.remove(old);
        m_exifCache.remove(old);
    }
}

void SlideshowWindow::applyDecodedSlide(const SlideDecodeResult& result) {
    if (result.path != m_requestedPath || result.image.isNull()) return;
    if (m_displayedPath == result.path && !m_current.isNull()) {
        updateInfoOverlay(result.exifText);
        return;
    }
    // 双层交叉：真正解码完成后才替换；加载期间保留旧帧，避免黑屏。
    m_previous = m_current;
    m_current = result.image;
    m_displayedPath = result.path;
    if (m_transitionKind != 0 && !m_previous.isNull()) {
        m_transition->stop();
        m_transition->start();
    } else {
        m_previous = QImage();
    }
    updateInfoOverlay(result.exifText);
    update();
}

void SlideshowWindow::updateInfoOverlay(const QString& text) {
    m_exifLabel->setText(text);
    m_exifLabel->setVisible(!text.isEmpty());
}

void SlideshowWindow::updateTimeLabel() {
    if (!m_timeLabel || !m_ctrl) return;
    const qint64 total = qint64(m_ctrl->intervalSec()) * 1000;
    const qint64 cur = qMin(m_ctrl->slideElapsedMs(), total);
    m_timeLabel->setText(QStringLiteral("%1 / %2").arg(mmss(cur), mmss(total)));
}

void SlideshowWindow::applyShuffle(bool on) {
    m_ctrl->setOrder(on ? SlideshowController::Order::Shuffle
                        : SlideshowController::Order::Sequential);
    if (m_ticks)
        m_ticks->setState(m_ctrl->count(), m_ctrl->playOrderPos(), 0.0);
    // 设置浮层顺序段联动(片2:SegmentedControl,幂等去重不回环)。
    if (m_orderSeg) m_orderSeg->setCurrentIndex(on ? 1 : 0);
}

SlideshowSettings SlideshowWindow::currentSettings() const {
    SlideshowSettings s;
    s.intervalSec = m_ctrl->intervalSec();
    s.loop = m_ctrl->loop();
    s.transition = m_transitionKind;
    s.kenBurns = m_kenBurns;
    s.shuffle = m_ctrl->order() == SlideshowController::Order::Shuffle;
    s.showInfo = m_showInfo;
    return s;
}

// HUD 图标烙色:普通=浅灰(设计 .opt oklch(0.82)),勾选=青锚点(.opt.on
// var(--janus-cyan),恒定语义不随强调族)。深底 HUD 属固定暗色域,不随
// 主题模式切换。
void SlideshowWindow::setHudIcon(QPushButton* b, const QString& id,
                                 bool accent) {
    const int px = fontMetrics().height();   // 设计 .i 18 @ fm≈18
    const QColor color = accent
        ? janus::core::tokenColor(janus::plugin::ThemeToken::AccentCyan,
                                  janus::plugin::ThemeMode::Dark)
        : QColor(0xc9, 0xcd, 0xd4);
    b->setIcon(IconRepository::icon(id, color, px));
    b->setIconSize(QSize(px, px));
}

void SlideshowWindow::onPlayingChanged(bool on) {
    // 实心白播放键:深字图标(设计 .cbtn.play color #14181d),播放中显暂停。
    const int px = qRound(fontMetrics().height() * 1.33);   // .play .i 24
    m_playBtn->setIcon(IconRepository::icon(
        on ? QStringLiteral("pause") : QStringLiteral("play"),
        QColor(0x14, 0x18, 0x1d), px));
    m_playBtn->setIconSize(QSize(px, px));
    // 复核修正 H2:读屏名随播放态(图标键无文本,名即语义)。
    m_playBtn->setAccessibleName(on ? QStringLiteral("暂停")
                                    : QStringLiteral("播放"));
    if (on) {
        m_frameTimer->start();
        if (m_idleTimer) m_idleTimer->start();
    } else {
        m_frameTimer->stop();
        showChrome();   // 暂停：保持可见
    }
}

void SlideshowWindow::showChrome() {
    if (m_topBar) m_topBar->setVisible(m_showInfo);
    if (m_controls) m_controls->show();
    unsetCursor();
    if (m_idleTimer && m_ctrl && m_ctrl->playing()) m_idleTimer->start();
}

void SlideshowWindow::hideChrome() {
    if (!m_ctrl || !m_ctrl->playing()) return;   // 仅播放中隐藏
    if (m_topBar) m_topBar->hide();
    if (m_controls) m_controls->hide();
    if (m_setPop) m_setPop->hide();
    setCursor(Qt::BlankCursor);
}

QRectF SlideshowWindow::kenBurnsSource(const QImage& img, double progress,
                                       int seed) const {
    // 4 向缓慢运镜：随进度从 1.0 放大到 1.08 并按方向平移源窗口。
    const double zoom = 1.0 + 0.08 * progress;
    const double w = img.width() / zoom;
    const double h = img.height() / zoom;
    const double maxX = img.width() - w;
    const double maxY = img.height() - h;
    double fx = 0.5, fy = 0.5;   // 平移终点因子（起点为中心）
    switch (seed % 4) {
    case 0: fx = 0.0; fy = 0.0; break;   // 向左上推
    case 1: fx = 1.0; fy = 0.0; break;
    case 2: fx = 0.0; fy = 1.0; break;
    case 3: fx = 1.0; fy = 1.0; break;
    }
    const double x = maxX * (0.5 + (fx - 0.5) * progress);
    const double y = maxY * (0.5 + (fy - 0.5) * progress);
    return QRectF(x, y, w, h);
}

void SlideshowWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(QString::fromUtf8(kDarkBg)));
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const double t = (m_transition->state() == QAbstractAnimation::Running)
        ? m_transition->currentValue().toDouble() : 1.0;
    const double slideProgress = m_ctrl
        ? qBound(0.0, double(m_ctrl->slideElapsedMs())
                          / qMax(1, m_ctrl->intervalSec() * 1000), 1.0)
        : 0.0;

    const auto drawLayer = [&](const QImage& img, double opacity,
                               double slideOffset, double zoomExtra,
                               bool kenBurns, int kbSeed) {
        if (img.isNull() || opacity <= 0.0) return;
        QSize sz = img.size();
        sz.scale(size(), Qt::KeepAspectRatio);
        QRectF target(QPointF(0, 0), QSizeF(sz));
        target.moveCenter(QRectF(rect()).center());
        if (zoomExtra != 0.0) {
            const double grow = 1.0 + zoomExtra;
            const QSizeF gs(target.width() * grow, target.height() * grow);
            QRectF zoomed(QPointF(0, 0), gs);
            zoomed.moveCenter(target.center());
            target = zoomed;
        }
        if (slideOffset != 0.0)
            target.translate(slideOffset * width(), 0);
        p.setOpacity(opacity);
        if (kenBurns) {
            p.drawImage(target, img, kenBurnsSource(img, slideProgress, kbSeed));
        } else {
            p.drawImage(target, img);
        }
    };

    const bool transiting = m_transition->state() == QAbstractAnimation::Running
                            && !m_previous.isNull();
    const int kbSeed = m_ctrl ? m_ctrl->index() : 0;
    switch (transiting ? m_transitionKind : 0) {
    case 2:   // 滑动：旧图左出、新图右进
        drawLayer(m_previous, 1.0 - t, -t, 0.0, false, 0);
        drawLayer(m_current, 1.0, 1.0 - t, 0.0, m_kenBurns, kbSeed);
        break;
    case 3:   // 缩放：新图 0.96→1 放大淡入
        drawLayer(m_previous, 1.0 - t, 0.0, 0.0, false, 0);
        drawLayer(m_current, t, 0.0, -0.04 * (1.0 - t), m_kenBurns, kbSeed);
        break;
    case 1:   // 淡入交叉
        drawLayer(m_previous, 1.0 - t, 0.0, 0.0, false, 0);
        drawLayer(m_current, t, 0.0, 0.0, m_kenBurns, kbSeed);
        break;
    default:  // 无转场 / 转场结束
        drawLayer(m_current, 1.0, 0.0, 0.0, m_kenBurns, kbSeed);
        break;
    }
    p.setOpacity(1.0);

    // 暗角（设计 .vignette）。
    QRadialGradient vignette(QRectF(rect()).center(),
                             qMax(width(), height()) * 0.72);
    vignette.setColorAt(0.62, QColor(0, 0, 0, 0));
    vignette.setColorAt(1.0, QColor(0, 0, 0, 96));
    p.fillRect(rect(), vignette);
}

void SlideshowWindow::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_Space:  m_ctrl->togglePlay(); showChrome(); e->accept(); return;
        case Qt::Key_Left:   m_ctrl->previous();   showChrome(); e->accept(); return;
        case Qt::Key_Right:  m_ctrl->next();       showChrome(); e->accept(); return;
        case Qt::Key_Escape: close();              e->accept(); return;
        case Qt::Key_F: {    // D9:放映中收藏(与主窗 F 键一致)
            auto* svc = m_favoritesProvider ? m_favoritesProvider() : nullptr;
            if (svc && m_ctrl && !m_ctrl->currentPath().isEmpty()) {
                svc->toggle(m_ctrl->currentPath());
                refreshFavoriteButton();
                showChrome();
            } else {
                // 服务已注销(插件卸载):顺手隐藏残留 ★(Codex 审核中级项)。
                refreshFavoriteButton();
            }
            e->accept();
            return;
        }
        default: break;
    }
    QWidget::keyPressEvent(e);
}

void SlideshowWindow::setFavoritesProvider(FavoritesProvider provider) {
    m_favoritesProvider = std::move(provider);
    refreshFavoriteButton();
}

void SlideshowWindow::refreshFavoriteButton() {
    if (!m_favBtn) return;
    auto* svc = m_favoritesProvider ? m_favoritesProvider() : nullptr;
    m_favBtn->setVisible(svc != nullptr);   // 服务注销(插件卸载)即隐藏
    if (!svc || !m_ctrl) return;
    const QString path = m_ctrl->currentPath();
    const bool on = !path.isEmpty() && svc->contains(path);
    const int px = m_favBtn->fontMetrics().height() + 2;   // 字高派生,自适应
    m_favBtn->setIcon(IconRepository::icon(
        on ? QStringLiteral("favorite-on") : QStringLiteral("favorite"),
        on ? QColor(0xf6, 0xb7, 0x3c) : QColor(0xe8, 0xea, 0xf0), px));
    m_favBtn->setIconSize(QSize(px, px));
    m_favBtn->setToolTip(on ? QStringLiteral("取消收藏 (F)")
                            : QStringLiteral("收藏 (F)"));
}

void SlideshowWindow::mouseMoveEvent(QMouseEvent* e) {
    showChrome();
    QWidget::mouseMoveEvent(e);
}

void SlideshowWindow::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    if (m_setPop && m_setPop->isVisible())
        m_setPop->move(width() - m_setPop->width() - 32,
                       height() - m_setPop->height()
                           - (m_controls ? m_controls->height() : 0) - 48);
}

void SlideshowWindow::closeEvent(QCloseEvent* e) {
    if (m_decodeGeneration)
        m_decodeGeneration->fetch_add(1, std::memory_order_acq_rel);
    if (m_ctrl) {
        m_ctrl->stop();
        if (!m_closingEmitted) {
            m_closingEmitted = true;
            emit closing(currentSettings());
        }
    }
    if (!m_decodeWatchers.isEmpty()) {
        m_closeWhenIdle = true;
        hide();
        e->ignore();
        return;
    }
    QWidget::closeEvent(e);
}

}  // namespace janus::ui
