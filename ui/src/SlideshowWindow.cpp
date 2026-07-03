#include "SlideshowWindow.h"

#include "janus/ui/IconRepository.h"
#include "SlideshowController.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageMetadata.h"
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
      m_transitionKind(settings.transition),
      m_kenBurns(settings.kenBurns),
      m_showInfo(settings.showInfo) {
    setObjectName(QStringLiteral("slideshowWindow"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet(QStringLiteral(
        "#slideshowWindow{background:%1;}"
        "#ssTopBar,#ssControls,#ssSetPop{background:rgba(18,20,26,176);border-radius:12px;}"
        "#ssName{color:#f3f5f7;font-size:20px;font-weight:600;}"
        "#ssExif{color:#aeb6c2;font-family:'JetBrains Mono','Consolas','Noto Sans SC',monospace;font-size:13px;}"
        "#ssCounter{color:#dbe0e6;font-family:'JetBrains Mono','Consolas','Noto Sans SC',monospace;font-size:15px;}"
        "#ssTime{color:#dbe0e6;font-family:'JetBrains Mono','Consolas',monospace;font-size:13px;}"
        "#ssSetPop QLabel{color:#e8eaee;}"
        "#ssControls QPushButton,#ssSetPop QPushButton{color:#e8eaee;background:transparent;"
        "border:0;border-radius:8px;padding:8px 12px;font-size:16px;}"
        "#ssControls QPushButton:hover,#ssSetPop QPushButton:hover{background:rgba(255,255,255,28);}"
        "#ssControls QPushButton:checked,#ssSetPop QPushButton:checked{color:#1ca2c3;}"
        "#ssPlay{font-size:22px;min-width:52px;min-height:52px;border-radius:26px;"
        "background:rgba(255,255,255,26);}")
        .arg(QString::fromUtf8(kDarkBg)));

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

    auto* ch = new QHBoxLayout;
    ch->setSpacing(6);
    auto* prev = new QPushButton(QStringLiteral("⏮"), m_controls);
    prev->setObjectName(QStringLiteral("ssPrev"));
    m_playBtn = new QPushButton(QStringLiteral("⏸"), m_controls);
    m_playBtn->setObjectName(QStringLiteral("ssPlay"));
    auto* next = new QPushButton(QStringLiteral("⏭"), m_controls);
    next->setObjectName(QStringLiteral("ssNext"));
    m_loopBtn = new QPushButton(QStringLiteral("循环"), m_controls);
    m_loopBtn->setObjectName(QStringLiteral("ssLoop"));
    m_loopBtn->setCheckable(true);
    m_loopBtn->setChecked(m_ctrl->loop());
    m_loopBtn->setToolTip(QStringLiteral("循环播放"));
    m_shuffleBtn = new QPushButton(QStringLiteral("随机"), m_controls);
    m_shuffleBtn->setObjectName(QStringLiteral("ssShuffle"));
    m_shuffleBtn->setCheckable(true);
    // 持久化 shuffle 读入后 UI 同步(connect 前设置,避免重复 applyShuffle)。
    m_shuffleBtn->setChecked(m_ctrl->order() == SlideshowController::Order::Shuffle);
    m_shuffleBtn->setToolTip(QStringLiteral("随机顺序"));
    m_infoBtn = new QPushButton(QStringLiteral("信息"), m_controls);
    m_infoBtn->setObjectName(QStringLiteral("ssInfo"));
    m_infoBtn->setCheckable(true);
    m_infoBtn->setChecked(m_showInfo);
    m_infoBtn->setToolTip(QStringLiteral("显示信息浮层"));
    auto* setBtn = new QPushButton(QStringLiteral("设置"), m_controls);
    setBtn->setObjectName(QStringLiteral("ssSettings"));
    setBtn->setToolTip(QStringLiteral("放映设置"));
    auto* closeBtn = new QPushButton(QStringLiteral("✕"), m_controls);
    closeBtn->setObjectName(QStringLiteral("ssClose"));
    closeBtn->setToolTip(QStringLiteral("退出放映"));
    ch->addWidget(prev);
    ch->addWidget(m_playBtn);
    ch->addWidget(next);
    ch->addSpacing(12);
    ch->addWidget(m_loopBtn);
    ch->addWidget(m_shuffleBtn);
    ch->addWidget(m_infoBtn);
    ch->addSpacing(12);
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
    // 放映设置浮层（设计 .setpop）：切换间隔 / 转场效果 / Ken Burns /
    // 播放顺序 / 循环 / 信息浮层。背景音乐依赖 Qt Multimedia，记遗留。
    m_setPop = new QFrame(this);
    m_setPop->setObjectName(QStringLiteral("ssSetPop"));
    auto* lay = new QVBoxLayout(m_setPop);
    lay->setContentsMargins(16, 12, 16, 12);

    auto* head = new QLabel(QStringLiteral("放映设置"), m_setPop);
    QFont hf = head->font();
    hf.setBold(true);
    head->setFont(hf);
    lay->addWidget(head);

    auto* intervalRow = new QHBoxLayout;
    intervalRow->addWidget(new QLabel(QStringLiteral("切换间隔"), m_setPop));
    m_intervalSlider = new QSlider(Qt::Horizontal, m_setPop);
    m_intervalSlider->setObjectName(QStringLiteral("ssIntervalSlider"));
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
    auto* transRow = new QHBoxLayout;
    const QStringList kTrans{QStringLiteral("无"), QStringLiteral("淡入"),
                             QStringLiteral("滑动"), QStringLiteral("缩放")};
    for (int i = 0; i < kTrans.size(); ++i) {
        auto* seg = new QPushButton(kTrans[i], m_setPop);
        seg->setObjectName(QStringLiteral("ssTransition%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == m_transitionKind);
        connect(seg, &QPushButton::clicked, this, [this, i] {
            m_transitionKind = i;
            const auto segs = m_setPop->findChildren<QPushButton*>();
            for (QPushButton* b : segs) {
                if (b->objectName().startsWith(QStringLiteral("ssTransition")))
                    b->setChecked(b->objectName()
                                  == QStringLiteral("ssTransition%1").arg(i));
            }
        });
        transRow->addWidget(seg);
    }
    lay->addLayout(transRow);

    auto* kbBtn = new QPushButton(QStringLiteral("Ken Burns 运镜"), m_setPop);
    kbBtn->setObjectName(QStringLiteral("ssKenBurns"));
    kbBtn->setCheckable(true);
    kbBtn->setChecked(m_kenBurns);
    connect(kbBtn, &QPushButton::toggled, this, [this](bool on) {
        m_kenBurns = on;
        update();
    });
    lay->addWidget(kbBtn);

    auto* orderRow = new QHBoxLayout;
    orderRow->addWidget(new QLabel(QStringLiteral("播放顺序"), m_setPop));
    auto* seqBtn = new QPushButton(QStringLiteral("顺序"), m_setPop);
    seqBtn->setObjectName(QStringLiteral("ssOrderSeq"));
    seqBtn->setCheckable(true);
    seqBtn->setChecked(!m_shuffleBtn->isChecked());
    auto* shBtn = new QPushButton(QStringLiteral("随机"), m_setPop);
    shBtn->setObjectName(QStringLiteral("ssOrderShuffle"));
    shBtn->setCheckable(true);
    shBtn->setChecked(m_shuffleBtn->isChecked());
    connect(seqBtn, &QPushButton::clicked, this, [this, seqBtn, shBtn] {
        seqBtn->setChecked(true);
        shBtn->setChecked(false);
        m_shuffleBtn->setChecked(false);   // 联动控制条随机钮 → applyShuffle
    });
    connect(shBtn, &QPushButton::clicked, this, [this, seqBtn, shBtn] {
        seqBtn->setChecked(false);
        shBtn->setChecked(true);
        m_shuffleBtn->setChecked(true);
    });
    orderRow->addWidget(seqBtn);
    orderRow->addWidget(shBtn);
    lay->addLayout(orderRow);

    m_setPop->adjustSize();
    m_setPop->hide();
}

QImage SlideshowWindow::decode(const QString& path) const {
    if (!m_sources) return {};
    auto stream = m_sources->open(path);
    return stream ? stream->readFrame(0) : QImage();
}

void SlideshowWindow::onIndexChanged(int index, const QString& path) {
    // 双层交叉：上一帧留在 previous 层随动画淡出。
    m_previous = m_current;
    m_current = decode(path);
    if (m_transitionKind != 0 && !m_previous.isNull()) {
        m_transition->stop();
        m_transition->start();
    } else {
        m_previous = QImage();
    }
    m_nameLabel->setText(QFileInfo(path).fileName());
    refreshFavoriteButton();   // D9:★ 态随换片刷新
    updateInfoOverlay(path);
    m_counterLabel->setText(QStringLiteral("%1 / %2")
                                .arg(index + 1).arg(m_ctrl->count()));
    if (m_ticks)
        m_ticks->setState(m_ctrl->count(), m_ctrl->playOrderPos(), 0.0);
    updateTimeLabel();
    update();
}

void SlideshowWindow::updateInfoOverlay(const QString& path) {
    // EXIF 行：快门 · 光圈 · ISO · 相机型号（无 EXIF 留空）。
    const auto meta = janus::core::readImageMetadata(path);
    QStringList parts;
    if (!meta.exposureTime.isEmpty()) parts << meta.exposureTime;
    if (!meta.fNumber.isEmpty())      parts << meta.fNumber;
    if (!meta.isoSpeed.isEmpty())     parts << QStringLiteral("ISO ") + meta.isoSpeed;
    if (!meta.cameraModel.isEmpty())  parts << meta.cameraModel;
    m_exifLabel->setText(parts.join(QStringLiteral(" · ")));
    m_exifLabel->setVisible(!parts.isEmpty());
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
    // 设置浮层顺序段联动。
    if (m_setPop) {
        if (auto* seq = m_setPop->findChild<QPushButton*>(QStringLiteral("ssOrderSeq")))
            seq->setChecked(!on);
        if (auto* sh = m_setPop->findChild<QPushButton*>(QStringLiteral("ssOrderShuffle")))
            sh->setChecked(on);
    }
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

void SlideshowWindow::onPlayingChanged(bool on) {
    m_playBtn->setText(on ? QStringLiteral("⏸") : QStringLiteral("▶"));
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
    if (m_ctrl) {
        m_ctrl->stop();
        emit closing(currentSettings());
    }
    QWidget::closeEvent(e);
}

}  // namespace janus::ui
