#include <QCoreApplication>
#include "SlideshowWindow.h"
#include "UiPerf.h"
#include <QScopeGuard>
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"   // S-SLIDE 片2:UI-Kit 药丸滑杆
#include "SegmentedControl.h"       // S-SLIDE 片2:转场/顺序段选
#include "SettingsForm.h"           // S-SLIDE 片2:JanusSwitch 胶囊开关
#include "SlideshowController.h"
#include "SlideshowImageLoader.h"
#include "SlideshowMusicController.h"
#include "janus/core/ThemeTokens.h"   // HUD 选中态取画布浮层强调色
#include <QGuiApplication>
#include "janus/plugin/IFavoritesService.h"
#include <QCloseEvent>
#include <QFileInfo>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QSlider>
#include <QScrollArea>
#include <QScrollBar>
#include <QScreen>
#include <QSignalBlocker>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>

namespace janus::ui {

namespace {

// 放映 HUD 在深色浮层上:强调色取 overlay.accent(绿白青 #52E4FC、红黑亮绯
// #FF4F9D),按应用调色板明暗判当前主题(本窗不持主题服务)。
QColor overlayAccent() {
    const bool dark = QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
    return janus::core::chromeColor(janus::core::ChromeToken::OverlayAccent,
                                    dark ? janus::plugin::ThemeMode::Dark
                                         : janus::plugin::ThemeMode::Light);
}
constexpr const char* kDarkBg = "#05070a";

int hudUnit(const QWidget* window) {
    // Eight icon buttons share one row. Keep the text font independent while
    // reserving room for the fixed margins, gaps and separator on small screens.
    const int available = qMax(12, (window->width() - 192) / 17);
    return qMin(window->fontMetrics().height(), available);
}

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
                                 QWidget* parent, SlideshowMusicBackend* musicBackend)
    : QWidget(parent, Qt::Window),
      m_paths(paths),
      m_transitionKind(settings.transition),
      m_kenBurns(settings.kenBurns),
      m_showInfo(settings.showInfo) {
    setObjectName(QStringLiteral("slideshowWindow"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    applyHudStyleSheet();
    m_loader = new SlideshowImageLoader(sources, this);
    connect(m_loader, &SlideshowImageLoader::imageReady, this, &SlideshowWindow::applyDecodedSlide);
    connect(m_loader, &SlideshowImageLoader::imageFailed, this, &SlideshowWindow::onSlideFailed);
    connect(m_loader, &SlideshowImageLoader::drained, this, [this] {
        base::perfInstant("ui.slideshow.window_drained", perf::context(this));
        if (m_closingEmitted) QTimer::singleShot(0, this, &QWidget::close);
    });

    m_ctrl = new SlideshowController(this);
    m_ctrl->setIntervalSec(settings.intervalSec);
    m_ctrl->setLoop(settings.loop);
    if (settings.shuffle)
        m_ctrl->setOrder(SlideshowController::Order::Shuffle);

    m_music = musicBackend ? new SlideshowMusicController(musicBackend, this)
                           : new SlideshowMusicController(this);
    m_music->setPlaylist(settings.musicFiles);
    m_music->setEnabled(settings.musicEnabled);
    m_music->setVolume(settings.musicVolume);
    m_music->setMuted(settings.musicMuted);
    m_music->setLoop(settings.musicLoop);

    buildChrome();
    buildSettingsPopover();
    connect(m_music, &SlideshowMusicController::changed, this, &SlideshowWindow::refreshMusicUi);
    refreshMusicUi();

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
        perf::counter(this, "perfImageHolderBytes", "ui.slideshow.window_unique_image_bytes",
            perf::uniqueImageBytes({&m_previous, &m_current}));
        update();
    });

    connect(m_ctrl, &SlideshowController::indexChanged, this,
            &SlideshowWindow::onIndexChanged);
    connect(m_ctrl, &SlideshowController::playingChanged, this,
            &SlideshowWindow::onPlayingChanged);
    connect(m_ctrl, &SlideshowController::finished, this, [this] {
        if (m_music) m_music->stop();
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
        // The HUD is hidden after the idle timeout. Keep the Ken Burns
        // animation ticking for visual fidelity, but do not rebuild hidden
        // progress widgets or relayout the time label on every 100ms tick.
        // showChrome() refreshes both values before exposing the controls.
        if (m_controls && m_controls->isVisible()) refreshPlaybackUi();
        if (m_errorCard && m_errorCard->isVisible()) refreshErrorCard();
        if (m_kenBurns) update();
    });

    // ---- B11-05 解码失败卡:放映不停,到点照常跳下一张;可暂停或立即跳过 ----
    {
        const int fh = fontMetrics().height();
        m_errorCard = new QFrame(this);
        m_errorCard->setObjectName(QStringLiteral("ssErrorCard"));
        m_errorCard->setStyleSheet(QStringLiteral(
            "QFrame#ssErrorCard { background: transparent; }"
            "QFrame#ssErrorCard QLabel { background: transparent; color: #F2F2F4; }"
            "QLabel#ssErrorTitle { font-weight: 600; }"
            "QLabel#ssErrorSub { color: rgba(242,242,244,0.75); }"
            "QLabel#ssErrorCountdown { color: rgba(242,242,244,0.6);"
            " font-family: 'JetBrains Mono','Cascadia Mono','Consolas'; }"
            "QPushButton { background: transparent; color: #F2F2F4; border: 1px solid rgba(255,255,255,0.3);"
            " border-radius: 6px; padding: 6px 14px; }"
            "QPushButton:hover { background: rgba(255,255,255,0.08); }"
            "QPushButton#ssErrorSkip { background: %1; color: %2; border-color: %1;"
            " font-weight: 600; }")
            .arg(overlayAccent().name(),
                 janus::core::chromeColor(janus::core::ChromeToken::OverlayAccentInk,
                     QGuiApplication::palette().color(QPalette::Window).lightness() < 128
                         ? janus::plugin::ThemeMode::Dark : janus::plugin::ThemeMode::Light).name()));
        auto* el = new QVBoxLayout(m_errorCard);
        el->setSpacing(qRound(fh * 0.55));
        auto* icon = new QLabel(m_errorCard);
        icon->setAlignment(Qt::AlignCenter);
        icon->setPixmap(IconRepository::pixmap(QStringLiteral("file-off"), QColor(0xFF, 0x7A, 0x5C),
                                               qRound(fh * 2.0)));
        auto* title = new QLabel(qtTrId("无法显示这张图片"), m_errorCard);
        title->setObjectName(QStringLiteral("ssErrorTitle"));
        title->setAlignment(Qt::AlignCenter);
        QFont tf = title->font();
        tf.setPixelSize(qRound(fh * 1.05));
        tf.setBold(true);
        title->setFont(tf);
        m_errorSub = new QLabel(m_errorCard);
        m_errorSub->setObjectName(QStringLiteral("ssErrorSub"));
        m_errorSub->setAlignment(Qt::AlignCenter);
        m_errorSub->setWordWrap(true);
        m_errorCountdown = new QLabel(m_errorCard);
        m_errorCountdown->setObjectName(QStringLiteral("ssErrorCountdown"));
        m_errorCountdown->setAlignment(Qt::AlignCenter);
        auto* btns = new QHBoxLayout;
        btns->addStretch(1);
        m_errorPause = new QPushButton(m_errorCard);
        m_errorPause->setObjectName(QStringLiteral("ssErrorPause"));
        m_errorPause->setFocusPolicy(Qt::NoFocus);   // 键盘照旧由放映窗收(空格 / ← →)
        auto* skip = new QPushButton(qtTrId("立即跳过"), m_errorCard);
        skip->setObjectName(QStringLiteral("ssErrorSkip"));
        skip->setFocusPolicy(Qt::NoFocus);
        connect(m_errorPause, &QPushButton::clicked, this, [this] { m_ctrl->togglePlay(); refreshErrorCard(); });
        connect(skip, &QPushButton::clicked, this, [this] { m_ctrl->next(); });
        btns->addWidget(m_errorPause);
        btns->addWidget(skip);
        btns->addStretch(1);
        el->addWidget(icon);
        el->addWidget(title);
        el->addWidget(m_errorSub);
        el->addWidget(m_errorCountdown);
        el->addLayout(btns);
        m_errorCard->setFixedWidth(fh * 26);
        m_errorCard->hide();

        m_hiddenTip = new QLabel(qtTrId("已隐藏控制条 · 移动鼠标唤出"), this);
        m_hiddenTip->setObjectName(QStringLiteral("ssHiddenTip"));
        m_hiddenTip->setStyleSheet(QStringLiteral(
            "QLabel#ssHiddenTip { background: rgba(18,20,23,0.6); color: rgba(242,242,244,0.85);"
            " border-radius: 12px; padding: 5px 12px; }"));
        m_hiddenTip->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_hiddenTip->hide();
        m_hiddenTipTimer = new QTimer(this);
        m_hiddenTipTimer->setSingleShot(true);
        m_hiddenTipTimer->setInterval(2500);
        connect(m_hiddenTipTimer, &QTimer::timeout, m_hiddenTip, &QWidget::hide);
    }

    m_ctrl->start(paths, startIndex);   // 触发首帧 indexChanged
    onPlayingChanged(m_ctrl->playing());
    showChrome();
}

SlideshowWindow::~SlideshowWindow() {
    m_loader->shutdown();
    m_musicClosing = true;
    if (m_music) m_music->shutdown();
    delete m_loader; // Join before this window and its source-registry owner leave scope.
}

// S-SLIDE 片1(设计 slideshow.css):HUD 深底固定暗色域样式表;尺寸按
// 当前字高派生注入(复核修正 M1:字号/DPR 变化经 refreshHudMetrics 重施)。
void SlideshowWindow::applyHudStyleSheet() {
    const int fhQss = hudUnit(this);
    const int playD = qRound(fhQss * 2.78);   // 设计 .cbtn.play 50 @ fm≈18
    setStyleSheet(QStringLiteral(
        "#slideshowWindow{background:%1;}"
        "#ssTopBar,#ssControls{background:rgba(18,20,26,176);border-radius:12px;}"
        "#ssSetPop{background:#12141a;border-radius:12px;}"
        "#ssName{color:#f3f5f7;font-size:20px;font-weight:600;}"
        "#ssExif{color:#aeb6c2;font-family:'JetBrains Mono','Consolas','Microsoft YaHei',monospace;font-size:13px;}"
        "#ssCounter{color:#dbe0e6;font-family:'JetBrains Mono','Consolas','Microsoft YaHei',monospace;font-size:15px;}"
        "#ssTime{color:#dbe0e6;font-family:'JetBrains Mono','Consolas',monospace;font-size:13px;}"
        "#ssSetPop QLabel{color:#e8eaee;}"
        "#ssSettingsScroll,#ssSettingsBody{background:transparent;border:0;}"
        "#ssSettingsScroll QScrollBar:vertical{background:#0d0f14;width:12px;border:0;}"
        "#ssSettingsScroll QScrollBar:horizontal{background:#0d0f14;height:12px;border:0;}"
        "#ssSettingsScroll QScrollBar::handle{background:#505663;border-radius:4px;margin:2px;}"
        "#ssSettingsScroll QScrollBar::handle:vertical{min-height:24px;}"
        "#ssSettingsScroll QScrollBar::handle:horizontal{min-width:24px;}"
        "#ssSettingsScroll QScrollBar::handle:hover{background:#717987;}"
        "#ssSettingsScroll QScrollBar::add-line,#ssSettingsScroll QScrollBar::sub-line{width:0;height:0;}"
        "#ssSettingsScroll QScrollBar::add-page,#ssSettingsScroll QScrollBar::sub-page{background:transparent;}"
        "#ssMusicList{background:rgba(0,0,0,70);color:#e8eaee;border:1px solid rgba(255,255,255,28);border-radius:6px;}"
        "#ssMusicList::item:selected{background:rgba(28,162,195,100);color:#ffffff;}"
        "#ssControls QPushButton,#ssSetPop QPushButton{color:#e8eaee;background:transparent;"
        "border:0;border-radius:8px;padding:8px 12px;font-size:16px;}"
        "#ssControls QPushButton{padding:0;}"
        "#ssControls QPushButton:hover,#ssSetPop QPushButton:hover{background:rgba(255,255,255,28);}"
        "#ssSetPop QPushButton:disabled{color:#737985;}"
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
    const int fh = hudUnit(this);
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
    if (m_musicList) m_musicList->setFixedHeight(qMax(96, fontMetrics().height() * 5 + 12));
    positionSettingsPopover();
    // Child layout/font changes settle after the parent's FontChange handler.
    QTimer::singleShot(0, this, &SlideshowWindow::positionSettingsPopover);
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
    const int fh = hudUnit(this);
    const int btnD = qRound(fh * 2.11);   // .cbtn 38 @ fm≈18
    const int optD = qRound(fh * 2.0);    // .opt 36
    const int playD = qRound(fh * 2.78);  // .cbtn.play 50
    auto* prev = new QPushButton(m_controls);
    prev->setObjectName(QStringLiteral("ssPrev"));
    prev->setToolTip(qtTrId("上一张 (←)"));
    prev->setAccessibleName(qtTrId("上一张"));
    prev->setFixedSize(btnD, btnD);
    setHudIcon(prev, QStringLiteral("prev"), false);
    m_playBtn = new QPushButton(m_controls);
    m_playBtn->setObjectName(QStringLiteral("ssPlay"));
    m_playBtn->setToolTip(qtTrId("播放 / 暂停 (空格)"));
    m_playBtn->setAccessibleName(qtTrId("播放 / 暂停"));
    m_playBtn->setFixedSize(playD, playD);
    auto* next = new QPushButton(m_controls);
    next->setObjectName(QStringLiteral("ssNext"));
    next->setToolTip(qtTrId("下一张 (→)"));
    next->setAccessibleName(qtTrId("下一张"));
    next->setFixedSize(btnD, btnD);
    setHudIcon(next, QStringLiteral("next"), false);
    m_loopBtn = new QPushButton(m_controls);
    m_loopBtn->setObjectName(QStringLiteral("ssLoop"));
    m_loopBtn->setCheckable(true);
    m_loopBtn->setChecked(m_ctrl->loop());
    m_loopBtn->setToolTip(qtTrId("循环播放"));
    m_loopBtn->setAccessibleName(qtTrId("循环播放"));
    m_loopBtn->setFixedSize(optD, optD);
    setHudIcon(m_loopBtn, QStringLiteral("rotate-cw"), m_loopBtn->isChecked());
    m_shuffleBtn = new QPushButton(m_controls);
    m_shuffleBtn->setObjectName(QStringLiteral("ssShuffle"));
    m_shuffleBtn->setCheckable(true);
    // 持久化 shuffle 读入后 UI 同步(connect 前设置,避免重复 applyShuffle)。
    m_shuffleBtn->setChecked(m_ctrl->order() == SlideshowController::Order::Shuffle);
    m_shuffleBtn->setToolTip(qtTrId("随机顺序"));
    m_shuffleBtn->setAccessibleName(qtTrId("随机顺序"));
    m_shuffleBtn->setFixedSize(optD, optD);
    setHudIcon(m_shuffleBtn, QStringLiteral("shuffle"), m_shuffleBtn->isChecked());
    m_infoBtn = new QPushButton(m_controls);
    m_infoBtn->setObjectName(QStringLiteral("ssInfo"));
    m_infoBtn->setCheckable(true);
    m_infoBtn->setChecked(m_showInfo);
    m_infoBtn->setToolTip(qtTrId("显示信息浮层"));
    m_infoBtn->setAccessibleName(qtTrId("显示信息浮层"));
    m_infoBtn->setFixedSize(optD, optD);
    setHudIcon(m_infoBtn, QStringLiteral("info"), m_infoBtn->isChecked());
    auto* setBtn = new QPushButton(m_controls);
    setBtn->setObjectName(QStringLiteral("ssSettings"));
    setBtn->setToolTip(qtTrId("放映设置"));
    setBtn->setAccessibleName(qtTrId("放映设置"));
    setBtn->setFixedSize(optD, optD);
    setHudIcon(setBtn, QStringLiteral("settings"), false);
    auto* closeBtn = new QPushButton(m_controls);
    closeBtn->setObjectName(QStringLiteral("ssClose"));
    closeBtn->setToolTip(qtTrId("退出放映 (Esc)"));
    closeBtn->setAccessibleName(qtTrId("退出放映"));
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
    // Responsive icon sizes, rather than a stale layout minimum, determine
    // whether this fullscreen-capable window fits a smaller display.
    root->setSizeConstraint(QLayout::SetNoConstraint);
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
            positionSettingsPopover();
        }
        showChrome();
    });
    connect(closeBtn, &QPushButton::clicked, this, [this] { close(); });
}

void SlideshowWindow::buildSettingsPopover() {
    // S-SLIDE 片2(设计 .setpop):UI-Kit 收编——间隔换 JanusSlider,转场/
    // 顺序换 SegmentedControl,Ken Burns/循环/信息换 JanusSwitch 胶囊,分节
    // 小帽头(播放/画面/音乐),内容可滚动,小屏仍可访问所有设置。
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
    pop.setColor(QPalette::Highlight, overlayAccent());
    pop.setColor(QPalette::HighlightedText, QColor(0x14, 0x18, 0x1d));
    m_setPop->setPalette(pop);

    auto* outer = new QVBoxLayout(m_setPop);
    outer->setSizeConstraint(QLayout::SetNoConstraint);
    outer->setContentsMargins(0, 0, 0, 0);
    m_settingsScroll = new QScrollArea(m_setPop);
    m_settingsScroll->setObjectName(QStringLiteral("ssSettingsScroll"));
    m_settingsScroll->setWidgetResizable(true);
    m_settingsScroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_settingsScroll->setFrameShape(QFrame::NoFrame);
    m_settingsScroll->setPalette(pop);
    m_settingsBody = new QWidget(m_settingsScroll);
    m_settingsBody->setObjectName(QStringLiteral("ssSettingsBody"));
    m_settingsBody->setPalette(pop);
    m_settingsScroll->setWidget(m_settingsBody);
    outer->addWidget(m_settingsScroll);
    auto* lay = new QVBoxLayout(m_settingsBody);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(7);
    const auto section = [this, lay](const QString& t) {
        auto* l = new QLabel(t, m_setPop);
        l->setObjectName(QStringLiteral("ssSetPopSection"));
        lay->addWidget(l);
    };

    section(qtTrId("播放"));

    auto* intervalRow = new QHBoxLayout;
    intervalRow->addWidget(new QLabel(qtTrId("切换间隔"), m_setPop));
    m_intervalSlider = new JanusSlider(m_setPop);
    m_intervalSlider->setObjectName(QStringLiteral("ssIntervalSlider"));
    // 复核修正 H1:窗级样式表在场时调色板不向子树可靠传播——自绘件逐个
    // 直接上 HUD 调色板(paintEvent 读自身 palette)。
    m_intervalSlider->setPalette(pop);
    m_intervalSlider->setAccessibleName(qtTrId("切换间隔"));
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

    lay->addWidget(new QLabel(qtTrId("转场效果"), m_setPop));
    auto* transSeg = new SegmentedControl(m_setPop);
    transSeg->setObjectName(QStringLiteral("ssTransitionSeg"));
    // 段序沿用既有 kind 语义(0无/1淡入/2滑动/3缩放),不做持久值迁移;
    // 与设计稿段序差异属陈列顺序,不改语义。
    transSeg->setSegments({qtTrId("无"), qtTrId("淡入"),
                           qtTrId("滑动"), qtTrId("缩放")});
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

    auto* kbSwitch = switchRow(qtTrId("Ken Burns 运镜"),
                               qtTrId("缓慢平移与缩放"),
                               QStringLiteral("ssKenBurns"), m_kenBurns);
    connect(kbSwitch, &QCheckBox::toggled, this, [this](bool on) {
        m_kenBurns = on;
        update();
    });

    section(qtTrId("画面"));

    auto* orderRow = new QHBoxLayout;
    orderRow->addWidget(new QLabel(qtTrId("播放顺序"), m_setPop));
    orderRow->addStretch(1);
    m_orderSeg = new SegmentedControl(m_setPop);
    m_orderSeg->setObjectName(QStringLiteral("ssOrderSeg"));
    m_orderSeg->setSegments({qtTrId("顺序"), qtTrId("随机")});
    m_orderSeg->setCurrentIndex(m_shuffleBtn->isChecked() ? 1 : 0);
    connect(m_orderSeg, &SegmentedControl::currentIndexChanged, this,
            [this](int i) {
        m_shuffleBtn->setChecked(i == 1);   // 联动控制条随机钮 → applyShuffle
    });
    orderRow->addWidget(m_orderSeg);
    lay->addLayout(orderRow);

    // 循环/信息浮层镜像行(设计 .setpop 同列),与控制条按钮双向同步
    // (setChecked/setCurrentIndex 均值变才发信号,天然去环)。
    auto* loopSw = switchRow(qtTrId("循环播放"), QString(),
                             QStringLiteral("ssLoopSwitch"),
                             m_loopBtn->isChecked());
    connect(loopSw, &QCheckBox::toggled, this,
            [this](bool on) { m_loopBtn->setChecked(on); });
    connect(m_loopBtn, &QPushButton::toggled, loopSw,
            [loopSw](bool on) { loopSw->setChecked(on); });
    auto* infoSw = switchRow(qtTrId("显示信息浮层"), QString(),
                             QStringLiteral("ssInfoSwitch"),
                             m_infoBtn->isChecked());
    connect(infoSw, &QCheckBox::toggled, this,
            [this](bool on) { m_infoBtn->setChecked(on); });
    connect(m_infoBtn, &QPushButton::toggled, infoSw,
            [infoSw](bool on) { infoSw->setChecked(on); });

    section(qtTrId("背景音乐"));
    auto* musicEnabled = switchRow(qtTrId("启用背景音乐"), QString(),
        QStringLiteral("ssMusicEnabled"), m_music->enabled());
    connect(musicEnabled, &QCheckBox::toggled, m_music, &SlideshowMusicController::setEnabled);

    auto* musicHint = new QLabel(qtTrId("按列表顺序播放本地音乐，最多 64 首。"), m_settingsBody);
    musicHint->setObjectName(QStringLiteral("ssSetPopDesc"));
    musicHint->setWordWrap(true);
    lay->addWidget(musicHint);
    m_musicList = new QListWidget(m_settingsBody);
    m_musicList->setObjectName(QStringLiteral("ssMusicList"));
    m_musicList->setAccessibleName(qtTrId("音乐播放列表"));
    m_musicList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_musicList->setFixedHeight(qMax(96, fontMetrics().height() * 5 + 12));
    m_musicList->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    lay->addWidget(m_musicList);
    auto* musicActions = new QHBoxLayout;
    auto musicButton = [this, musicActions](const char* name, const QString& title) {
        auto* button = new QPushButton(title, m_settingsBody);
        button->setObjectName(QString::fromLatin1(name));
        button->setAccessibleName(title);
        musicActions->addWidget(button);
        return button;
    };
    m_musicAdd = musicButton("ssMusicAdd", qtTrId("添加音乐"));
    m_musicRemove = musicButton("ssMusicRemove", qtTrId("移除"));
    m_musicUp = musicButton("ssMusicUp", qtTrId("上移"));
    m_musicDown = musicButton("ssMusicDown", qtTrId("下移"));
    lay->addLayout(musicActions);
    m_musicCount = new QLabel(m_settingsBody);
    m_musicCount->setObjectName(QStringLiteral("ssMusicCount"));
    m_musicCount->setTextFormat(Qt::PlainText);
    lay->addWidget(m_musicCount);
    connect(m_musicAdd, &QPushButton::clicked, this, [this] {
        const QStringList selected = QFileDialog::getOpenFileNames(this, qtTrId("选择背景音乐"), QString(),
            qtTrId("音频文件 (*.mp3 *.wav *.flac *.ogg *.m4a *.aac *.opus *.wma *.aiff *.aif)"));
        if (!m_musicClosing) addMusicFiles(selected);
    });
    connect(m_musicRemove, &QPushButton::clicked, this, [this] {
        auto files = m_music->playlist();
        const int row = m_musicList->currentRow();
        if (row < 0 || row >= files.size()) return;
        files.removeAt(row); m_music->setPlaylist(files);
        m_musicList->setCurrentRow(qMin(row, int(files.size()) - 1));
    });
    connect(m_musicUp, &QPushButton::clicked, this, [this] { moveMusicSelection(-1); });
    connect(m_musicDown, &QPushButton::clicked, this, [this] { moveMusicSelection(1); });
    connect(m_musicList, &QListWidget::currentRowChanged, this, [this] { refreshMusicUi(); });

    auto* volumeRow = new QHBoxLayout;
    volumeRow->addWidget(new QLabel(qtTrId("音乐音量"), m_settingsBody));
    auto* volume = new JanusSlider(m_settingsBody);
    volume->setObjectName(QStringLiteral("ssMusicVolume"));
    volume->setAccessibleName(qtTrId("音乐音量"));
    volume->setPalette(pop); volume->setRange(0, 100); volume->setValue(m_music->volume());
    auto* volumeValue = new QLabel(QStringLiteral("%1%").arg(volume->value()), m_settingsBody);
    volumeValue->setObjectName(QStringLiteral("ssMusicVolumeValue"));
    volumeRow->addWidget(volume, 1); volumeRow->addWidget(volumeValue); lay->addLayout(volumeRow);
    connect(volume, &QSlider::valueChanged, this, [this, volumeValue](int value) {
        m_music->setVolume(value); volumeValue->setText(QStringLiteral("%1%").arg(value));
    });
    auto* muted = switchRow(qtTrId("音乐静音"), QString(),
        QStringLiteral("ssMusicMuted"), m_music->muted());
    connect(muted, &QCheckBox::toggled, m_music, &SlideshowMusicController::setMuted);
    auto* musicLoop = switchRow(qtTrId("循环音乐列表"), QString(),
        QStringLiteral("ssMusicLoop"), m_music->loop());
    connect(musicLoop, &QCheckBox::toggled, m_music, &SlideshowMusicController::setLoop);
    m_musicCurrent = new QLabel(m_settingsBody);
    m_musicCurrent->setObjectName(QStringLiteral("ssMusicCurrent"));
    m_musicCurrent->setTextFormat(Qt::PlainText); m_musicCurrent->setWordWrap(true);
    m_musicCurrent->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    lay->addWidget(m_musicCurrent);
    m_musicStatus = new QLabel(m_settingsBody);
    m_musicStatus->setObjectName(QStringLiteral("ssMusicStatus"));
    m_musicStatus->setTextFormat(Qt::PlainText); m_musicStatus->setWordWrap(true);
    m_musicStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    lay->addWidget(m_musicStatus);
    m_musicRetry = new QPushButton(qtTrId("重试音乐"), m_settingsBody);
    m_musicRetry->setObjectName(QStringLiteral("ssMusicRetry"));
    connect(m_musicRetry, &QPushButton::clicked, m_music, &SlideshowMusicController::retry);
    lay->addWidget(m_musicRetry);

    positionSettingsPopover();
    m_setPop->hide();
}

void SlideshowWindow::addMusicFiles(const QStringList& paths) {
    if (!m_music || m_musicClosing || paths.isEmpty()) return;
    QStringList files = m_music->playlist();
    files.append(paths);
    m_music->setPlaylist(files);
    if (m_musicList->currentRow() < 0 && m_musicList->count()) m_musicList->setCurrentRow(0);
}

void SlideshowWindow::moveMusicSelection(int delta) {
    if (!m_music || m_musicClosing) return;
    auto files = m_music->playlist();
    const int row = m_musicList->currentRow(), destination = row + delta;
    if (row < 0 || destination < 0 || destination >= files.size()) return;
    files.move(row, destination);
    m_music->setPlaylist(files);
    m_musicList->setCurrentRow(destination);
}

void SlideshowWindow::refreshMusicUi() {
    if (!m_music || !m_musicList) return;
    const auto files = m_music->playlist();
    QStringList shown;
    for (int i = 0; i < m_musicList->count(); ++i)
        shown.append(m_musicList->item(i)->data(Qt::UserRole).toString());
    if (shown != files) {
        const QString selected = m_musicList->currentItem()
            ? m_musicList->currentItem()->data(Qt::UserRole).toString() : QString();
        const QSignalBlocker blocker(m_musicList);
        m_musicList->clear();
        for (const auto& path : files) {
            auto* item = new QListWidgetItem(QFileInfo(path).fileName(), m_musicList);
            item->setData(Qt::UserRole, path);
            item->setToolTip(QStringLiteral("<qt>%1</qt>").arg(path.toHtmlEscaped()));
        }
        const int row = files.indexOf(selected);
        if (!files.isEmpty()) m_musicList->setCurrentRow(row >= 0 ? row : 0);
    }
    for (int i = 0; i < m_musicList->count(); ++i) {
        QFont font = m_musicList->font();
        font.setBold(i == m_music->currentIndex());
        m_musicList->item(i)->setFont(font);
    }
    const int row = m_musicList->currentRow();
    m_musicAdd->setEnabled(!m_musicClosing && files.size() < 64);
    m_musicRemove->setEnabled(!m_musicClosing && row >= 0);
    m_musicUp->setEnabled(!m_musicClosing && row > 0);
    m_musicDown->setEnabled(!m_musicClosing && row >= 0 && row + 1 < files.size());
    m_musicRetry->setEnabled(!m_musicClosing && !files.isEmpty());
    m_musicCount->setText(qtTrId("%1 / 64 首").arg(files.size()));
    m_musicCurrent->setText(m_music->currentPath().isEmpty() ? qtTrId("尚未播放音乐")
        : qtTrId("当前曲目：%1").arg(QFileInfo(m_music->currentPath()).fileName()));
    m_musicStatus->setText(m_music->statusText());
    positionSettingsPopover();
}

void SlideshowWindow::positionSettingsPopover() {
    if (!m_setPop || !m_settingsBody || !m_settingsScroll || !m_settingsBody->layout()) return;
    constexpr int margin = 12;
    const int availableW = qMax(1, width() - 2 * margin);
    const int desiredW = qMax(420, fontMetrics().averageCharWidth() * 48);
    const int popWidth = qMin(availableW, desiredW);
    m_settingsBody->layout()->activate();
    if (layout()) layout()->activate();
    const int contentH = m_settingsBody->sizeHint().height();
    const int bottom = qMin(height() - margin,
        m_controls ? m_controls->geometry().top() - margin : height() - margin);
    const int maxHeight = qMax(1, bottom - margin);
    m_setPop->resize(popWidth, qMin(qMax(1, contentH), maxHeight));
    m_setPop->move(qMax(margin, width() - m_setPop->width() - margin),
        qMax(margin, bottom - m_setPop->height()));
}

void SlideshowWindow::onIndexChanged(int index, const QString& path) {
    perf::setContext(this, base::perfNewContext());
    base::PerfScope scope("ui.slideshow.window_request", perf::context(this));
    m_requestedPath = path;
    if (m_errorCard) m_errorCard->hide();   // 换片即撤下上一张的失败卡
    m_nameLabel->setText(QFileInfo(path).fileName());
    refreshFavoriteButton();   // D9:★ 态随换片刷新
    updateInfoOverlay(QString());
    m_counterLabel->setText(QStringLiteral("%1 / %2")
                                .arg(index + 1).arg(m_ctrl->count()));
    refreshPlaybackUi();
    update();

    // The first request is made before showFullScreen(). Use the destination
    // screen until visible, then capture the physical viewport on the GUI thread.
    const QScreen* display = screen();
    const QSize logicalSize = !isVisible() && display ? display->geometry().size() : size();
    const qreal dpr = !isVisible() && display ? display->devicePixelRatio() : devicePixelRatioF();
    QSize targetSize(qMax(1, qRound(logicalSize.width() * dpr)),
                     qMax(1, qRound(logicalSize.height() * dpr)));
    m_loader->request(path, prefetchNeighbors(index), targetSize);
}

QStringList SlideshowWindow::prefetchNeighbors(int index) {
    const int step = index - m_prefetchIndex;
    if (m_ctrl->order() != SlideshowController::Order::Sequential
        || m_prefetchIndex < 0 || (step != 1 && step != -1)) {
        // Initial requests, repeated indices, jumps, wraparound and shuffle
        // provide no evidence of a continuing natural-index direction.
        m_prefetchDirection = 0;
        m_prefetchStreak = 0;
    } else if (step == m_prefetchDirection) {
        m_prefetchStreak = qMin(2, m_prefetchStreak + 1);
    } else {
        m_prefetchDirection = step;
        m_prefetchStreak = 1;
    }
    m_prefetchIndex = index;
    if (m_prefetchStreak == 2) {
        const int next = index + m_prefetchDirection;
        const int second = index + 2 * m_prefetchDirection;
        if (next >= 0 && next < m_paths.size() && second >= 0 && second < m_paths.size())
            return {m_paths.at(next), m_paths.at(second)};
    }
    // Keep the original startup/single-turn policy and its close behavior.
    // Selection alone changes; the loader still enforces its existing wanted,
    // active and cache limits, source versions and deferred dispatch.
    QStringList neighbors;
    if (index + 1 < m_paths.size()) neighbors.append(m_paths.at(index + 1));
    if (index > 0) neighbors.append(m_paths.at(index - 1));
    return neighbors;
}

void SlideshowWindow::applyDecodedSlide(const QString& path, const QImage& image, const QString& exifText) {
    if (path != m_requestedPath || image.isNull()) return;
    if (m_errorCard) m_errorCard->hide();
    perf::setContext(this, perf::context(m_loader));
    base::PerfScope scope("ui.slideshow.install", perf::context(this), image.sizeInBytes());
    if (m_displayedPath == path && m_current.cacheKey() == image.cacheKey()) {
        updateInfoOverlay(exifText);
        return;
    }
    if (m_displayedPath == path && !m_current.isNull()) {
        // A refreshed file/viewport can deliver a new frame for the same path.
        // Replace pixels without restarting the slide transition/progress.
        m_current = image;
        perf::counter(this, "perfImageHolderBytes", "ui.slideshow.window_unique_image_bytes",
            perf::uniqueImageBytes({&m_previous, &m_current}));
        updateInfoOverlay(exifText); update(); return;
    }
    // 双层交叉：真正解码完成后才替换；加载期间保留旧帧，避免黑屏。
    m_previous = m_current;
    m_current = image;
    m_displayedPath = path;
    if (perf::observing()) {
        setProperty("perfDisplayedPath", path);
        perf::counter(this, "perfImageHolderBytes", "ui.slideshow.window_unique_image_bytes",
            perf::uniqueImageBytes({&m_previous, &m_current}));
    }
    if (m_transitionKind != 0 && !m_previous.isNull()) {
        m_transition->stop();
        m_transition->start();
    } else {
        m_previous = QImage();
        perf::counter(this, "perfImageHolderBytes", "ui.slideshow.window_unique_image_bytes",
            perf::uniqueImageBytes({&m_previous, &m_current}));
    }
    updateInfoOverlay(exifText);
    update();
}

void SlideshowWindow::onSlideFailed(const QString& path) {
    if (path != m_requestedPath || !m_errorCard) return;
    // 不留上一张的画面冒充这一张:舞台清空,只显示失败卡。
    m_previous = QImage();
    m_current = QImage();
    m_displayedPath = path;
    m_transition->stop();
    m_errorSub->setText(qtTrId("%1 · 文件可能已损坏，或当前格式还没有对应的解码插件。")
                            .arg(QFileInfo(path).fileName()));
    updateInfoOverlay(qtTrId("无法读取"));
    refreshErrorCard();
    m_errorCard->adjustSize();
    m_errorCard->move((width() - m_errorCard->width()) / 2, qRound(height() * 0.42) - m_errorCard->height() / 2);
    m_errorCard->show();
    m_errorCard->raise();
    update();
}

void SlideshowWindow::refreshErrorCard() {
    if (!m_errorCard || !m_ctrl) return;
    const bool playing = m_ctrl->playing();
    QString text;
    if (playing) {
        const qint64 left = qint64(m_ctrl->intervalSec()) * 1000 - m_ctrl->slideElapsedMs();
        const int sec = qMax(1, int((left + 999) / 1000));
        text = qtTrId("%1 秒后跳到下一张 · 放映不会停").arg(sec);
    } else {
        text = qtTrId("放映已暂停");
    }
    if (m_errorCountdown->text() != text) m_errorCountdown->setText(text);
    m_errorPause->setText(playing ? qtTrId("暂停放映") : qtTrId("继续放映"));
}

void SlideshowWindow::updateInfoOverlay(const QString& text) {
    m_exifLabel->setText(text);
    m_exifLabel->setVisible(!text.isEmpty());
}

void SlideshowWindow::updateTimeLabel() {
    if (!m_timeLabel || !m_ctrl) return;
    const qint64 total = qint64(m_ctrl->intervalSec()) * 1000;
    const qint64 cur = qMin(m_ctrl->slideElapsedMs(), total);
    const QString text = QStringLiteral("%1 / %2").arg(mmss(cur), mmss(total));
    // The label is formatted to whole seconds; avoid relayout/repaint work
    // on the nine out of ten 100ms ticks whose displayed value is unchanged.
    if (m_timeLabel->text() != text) m_timeLabel->setText(text);
}

void SlideshowWindow::applyShuffle(bool on) {
    const auto order = on ? SlideshowController::Order::Shuffle
                          : SlideshowController::Order::Sequential;
    if (m_ctrl->order() != order) {
        // A mode may change twice without an indexChanged notification.
        // The next actual turn must start a fresh directional streak.
        m_prefetchIndex = m_ctrl->index();
        m_prefetchDirection = 0;
        m_prefetchStreak = 0;
    }
    m_ctrl->setOrder(order);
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
    s.musicFiles = m_music->playlist();
    s.musicEnabled = m_music->enabled();
    s.musicVolume = m_music->volume();
    s.musicMuted = m_music->muted();
    s.musicLoop = m_music->loop();
    return s;
}

// HUD 图标烙色:普通=浅灰(设计 .opt oklch(0.82)),勾选=青锚点(.opt.on
// var(--janus-cyan),恒定语义不随强调族)。深底 HUD 属固定暗色域,不随
// 主题模式切换。
void SlideshowWindow::setHudIcon(QPushButton* b, const QString& id,
                                 bool accent) {
    const int px = hudUnit(this);   // 设计 .i 18 @ fm≈18
    const QColor color = accent ? overlayAccent() : QColor(0xc9, 0xcd, 0xd4);
    b->setIcon(IconRepository::icon(id, color, px));
    b->setIconSize(QSize(px, px));
}

void SlideshowWindow::onPlayingChanged(bool on) {
    if (m_errorCard && m_errorCard->isVisible()) refreshErrorCard();
    if (m_music && !m_musicClosing) m_music->setPlaying(on && !m_paths.isEmpty());
    // 实心白播放键:深字图标(设计 .cbtn.play color #14181d),播放中显暂停。
    const int px = qRound(hudUnit(this) * 1.33);   // .play .i 24
    m_playBtn->setIcon(IconRepository::icon(
        on ? QStringLiteral("pause") : QStringLiteral("play"),
        QColor(0x14, 0x18, 0x1d), px));
    m_playBtn->setIconSize(QSize(px, px));
    // 复核修正 H2:读屏名随播放态(图标键无文本,名即语义)。
    m_playBtn->setAccessibleName(on ? qtTrId("暂停")
                                    : qtTrId("播放"));
    if (on) {
        m_frameTimer->start();
        if (m_idleTimer) m_idleTimer->start();
    } else {
        m_frameTimer->stop();
        showChrome();   // 暂停：保持可见
    }
}

void SlideshowWindow::showChrome() {
    if (m_hiddenTip) m_hiddenTip->hide();
    if (m_topBar) m_topBar->setVisible(m_showInfo);
    if (m_controls) m_controls->show();
    refreshPlaybackUi();
    unsetCursor();
    if (m_idleTimer && m_ctrl && m_ctrl->playing()) m_idleTimer->start();
}

void SlideshowWindow::hideChrome() {
    if (!m_ctrl || !m_ctrl->playing()) return;   // 仅播放中隐藏
    if (m_setPop && m_setPop->isVisible()) return; // Editing settings keeps controls reachable.
    if (m_topBar) m_topBar->hide();
    if (m_controls) m_controls->hide();
    if (m_setPop) m_setPop->hide();
    setCursor(Qt::BlankCursor);
    // 第一次自动收起时说一句怎么唤回(只一次,2.5 秒后自隐)。
    if (m_hiddenTip && !m_hiddenTipShown) {
        m_hiddenTipShown = true;
        m_hiddenTip->adjustSize();
        m_hiddenTip->move((width() - m_hiddenTip->width()) / 2,
                          height() - m_hiddenTip->height() - qRound(fontMetrics().height() * 1.6));
        m_hiddenTip->show();
        m_hiddenTip->raise();
        m_hiddenTipTimer->start();
    }
}

void SlideshowWindow::refreshPlaybackUi() {
    if (!m_ctrl) return;
    if (m_ticks) {
        const double frac = double(m_ctrl->slideElapsedMs())
            / qMax(1, m_ctrl->intervalSec() * 1000);
        m_ticks->setState(m_ctrl->count(), m_ctrl->playOrderPos(), frac);
    }
    updateTimeLabel();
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
    base::PerfScope scope("ui.slideshow.paint", perf::context(this));
    bool currentDrawn = false;
    const auto painted = qScopeGuard([this, &currentDrawn] {
        if (perf::observing() && currentDrawn
            && property("perfPaintedPath").toString() != m_displayedPath) {
            setProperty("perfPaintedPath", m_displayedPath);
            base::perfInstant("ui.slideshow.first_target_paint", perf::context(this));
        }
    });
    QPainter p(this);
    {
        base::PerfScope background("ui.slideshow.paint.background");
        p.fillRect(rect(), QColor(QString::fromUtf8(kDarkBg)));
    }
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
        base::PerfScope layer(&img == &m_current
            ? "ui.slideshow.paint.current_layer" : "ui.slideshow.paint.previous_layer");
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
        if (perf::observing() && &img == &m_current && target.intersects(QRectF(rect())))
            currentDrawn = true;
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
    base::PerfScope vignetteScope("ui.slideshow.paint.vignette");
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
    m_favBtn->setToolTip(on ? qtTrId("取消收藏 (F)")
                            : qtTrId("收藏 (F)"));
}

void SlideshowWindow::mouseMoveEvent(QMouseEvent* e) {
    showChrome();
    QWidget::mouseMoveEvent(e);
}

void SlideshowWindow::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    refreshHudMetrics();
    if (m_errorCard && m_errorCard->isVisible())
        m_errorCard->move((width() - m_errorCard->width()) / 2,
                          qRound(height() * 0.42) - m_errorCard->height() / 2);
}

void SlideshowWindow::closeEvent(QCloseEvent* e) {
    base::perfInstant("ui.slideshow.close_requested", perf::context(this));
    if (m_transition) m_transition->stop();
    m_current = {}; m_previous = {};
    m_requestedPath.clear(); m_displayedPath.clear();
    perf::counter(this, "perfImageHolderBytes", "ui.slideshow.window_unique_image_bytes", 0);
    m_loader->shutdown();
    m_musicClosing = true;
    if (m_music) m_music->shutdown(); // Must precede the deferred decode-drain close.
    if (m_frameTimer) m_frameTimer->stop();
    if (m_idleTimer) m_idleTimer->stop();
    if (m_ctrl) {
        m_ctrl->stop();
        if (!m_closingEmitted) {
            m_closingEmitted = true;
            emit closing(currentSettings());
        }
    }
    if (m_loader->busy()) {
        hide();
        e->ignore();
        return;
    }
    QWidget::closeEvent(e);
}

}  // namespace janus::ui
