#include "SlideshowWindow.h"

#include "SlideshowController.h"
#include "janus/core/IImageSource.h"

#include <QCloseEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr const char* kDarkBg = "#05070a";
}

SlideshowWindow::SlideshowWindow(janus::core::IImageSourceRegistry* sources,
                                 const QStringList& paths, int startIndex,
                                 int intervalSec, bool loop, QWidget* parent)
    : QWidget(parent, Qt::Window), m_sources(sources) {
    setObjectName(QStringLiteral("slideshowWindow"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet(QStringLiteral(
        "#slideshowWindow{background:%1;}"
        "#ssTopBar,#ssControls{background:rgba(18,20,26,160);border-radius:12px;}"
        "#ssName{color:#f3f5f7;font-size:20px;font-weight:600;}"
        "#ssCounter{color:#dbe0e6;font-family:'JetBrains Mono','Consolas','Noto Sans SC','Microsoft YaHei',monospace;font-size:15px;}"
        "#ssInterval{color:#f3f5f7;font-family:'JetBrains Mono','Consolas','Noto Sans SC','Microsoft YaHei',monospace;font-size:14px;min-width:54px;}"
        "#ssControls QPushButton{color:#e8eaee;background:transparent;border:0;border-radius:8px;"
        "padding:8px 12px;font-size:16px;}"
        "#ssControls QPushButton:hover{background:rgba(255,255,255,28);}"
        "#ssControls QPushButton:checked{color:#1ca2c3;}")
        .arg(QString::fromUtf8(kDarkBg)));

    m_ctrl = new SlideshowController(this);
    m_ctrl->setIntervalSec(intervalSec);
    m_ctrl->setLoop(loop);

    // 顶部信息浮层
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("ssTopBar"));
    auto* th = new QHBoxLayout(m_topBar);
    th->setContentsMargins(18, 10, 18, 10);
    m_nameLabel = new QLabel(m_topBar);
    m_nameLabel->setObjectName(QStringLiteral("ssName"));
    m_counterLabel = new QLabel(m_topBar);
    m_counterLabel->setObjectName(QStringLiteral("ssCounter"));
    th->addWidget(m_nameLabel);
    th->addStretch(1);
    th->addWidget(m_counterLabel);

    // 底部控制条
    m_controls = new QWidget(this);
    m_controls->setObjectName(QStringLiteral("ssControls"));
    auto* ch = new QHBoxLayout(m_controls);
    ch->setContentsMargins(14, 8, 14, 8);
    ch->setSpacing(6);
    auto* prev = new QPushButton(QStringLiteral("⏮"), m_controls);
    m_playBtn  = new QPushButton(QStringLiteral("⏸"), m_controls);
    auto* next = new QPushButton(QStringLiteral("⏭"), m_controls);
    auto* minus = new QPushButton(QStringLiteral("−"), m_controls);
    m_intervalLabel = new QLabel(m_controls);
    m_intervalLabel->setObjectName(QStringLiteral("ssInterval"));
    m_intervalLabel->setAlignment(Qt::AlignCenter);
    auto* plus = new QPushButton(QStringLiteral("+"), m_controls);
    m_loopBtn = new QPushButton(QStringLiteral("循环"), m_controls);
    m_loopBtn->setCheckable(true);
    m_loopBtn->setChecked(loop);
    auto* closeBtn = new QPushButton(QStringLiteral("✕"), m_controls);
    ch->addWidget(prev);
    ch->addWidget(m_playBtn);
    ch->addWidget(next);
    ch->addSpacing(10);
    ch->addWidget(minus);
    ch->addWidget(m_intervalLabel);
    ch->addWidget(plus);
    ch->addSpacing(10);
    ch->addWidget(m_loopBtn);
    ch->addWidget(closeBtn);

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
    connect(minus, &QPushButton::clicked, this, [this] {
        m_ctrl->setIntervalSec(m_ctrl->intervalSec() - 1); updateIntervalLabel(); showChrome();
    });
    connect(plus, &QPushButton::clicked, this, [this] {
        m_ctrl->setIntervalSec(m_ctrl->intervalSec() + 1); updateIntervalLabel(); showChrome();
    });
    connect(m_loopBtn, &QPushButton::toggled, this, [this](bool on) { m_ctrl->setLoop(on); showChrome(); });
    connect(closeBtn, &QPushButton::clicked, this, [this] { close(); });

    connect(m_ctrl, &SlideshowController::indexChanged, this, &SlideshowWindow::onIndexChanged);
    connect(m_ctrl, &SlideshowController::playingChanged, this, &SlideshowWindow::onPlayingChanged);
    connect(m_ctrl, &SlideshowController::finished, this, [this] {
        showChrome();
        if (m_idleTimer) m_idleTimer->stop();   // 末张：控制条常显
    });

    m_idleTimer = new QTimer(this);
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(3000);
    connect(m_idleTimer, &QTimer::timeout, this, &SlideshowWindow::hideChrome);

    updateIntervalLabel();
    m_ctrl->start(paths, startIndex);   // 触发首帧 indexChanged
    onPlayingChanged(m_ctrl->playing());
    showChrome();
}

QImage SlideshowWindow::decode(const QString& path) const {
    if (!m_sources) return {};
    auto stream = m_sources->open(path);
    return stream ? stream->readFrame(0) : QImage();
}

void SlideshowWindow::onIndexChanged(int index, const QString& path) {
    m_current = decode(path);
    m_nameLabel->setText(QFileInfo(path).fileName());
    m_counterLabel->setText(QStringLiteral("%1/%2").arg(index + 1).arg(m_ctrl->count()));
    update();
}

void SlideshowWindow::onPlayingChanged(bool on) {
    m_playBtn->setText(on ? QStringLiteral("⏸") : QStringLiteral("▶"));
    if (on && m_idleTimer) m_idleTimer->start();
    else showChrome();   // 暂停：保持可见
}

void SlideshowWindow::updateIntervalLabel() {
    if (m_intervalLabel) m_intervalLabel->setText(QStringLiteral("%1s").arg(m_ctrl->intervalSec()));
}

void SlideshowWindow::showChrome() {
    if (m_topBar) m_topBar->show();
    if (m_controls) m_controls->show();
    unsetCursor();
    if (m_idleTimer && m_ctrl && m_ctrl->playing()) m_idleTimer->start();
}

void SlideshowWindow::hideChrome() {
    if (!m_ctrl || !m_ctrl->playing()) return;   // 仅播放中隐藏
    if (m_topBar) m_topBar->hide();
    if (m_controls) m_controls->hide();
    setCursor(Qt::BlankCursor);
}

void SlideshowWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(QString::fromUtf8(kDarkBg)));
    if (m_current.isNull()) return;
    QSize sz = m_current.size();
    sz.scale(size(), Qt::KeepAspectRatio);
    QRect target(QPoint(0, 0), sz);
    target.moveCenter(rect().center());
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(target, m_current);
}

void SlideshowWindow::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_Space:  m_ctrl->togglePlay(); showChrome(); e->accept(); return;
        case Qt::Key_Left:   m_ctrl->previous();   showChrome(); e->accept(); return;
        case Qt::Key_Right:  m_ctrl->next();       showChrome(); e->accept(); return;
        case Qt::Key_Escape: close();              e->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

void SlideshowWindow::mouseMoveEvent(QMouseEvent* e) {
    showChrome();
    QWidget::mouseMoveEvent(e);
}

void SlideshowWindow::closeEvent(QCloseEvent* e) {
    if (m_ctrl) {
        m_ctrl->stop();
        emit closing(m_ctrl->intervalSec(), m_ctrl->loop());
    }
    QWidget::closeEvent(e);
}

}  // namespace janus::ui
