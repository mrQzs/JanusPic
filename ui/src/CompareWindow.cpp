#include "CompareWindow.h"

#include "CompareController.h"
#include "ThumbnailModel.h"
#include "janus/core/IImageSource.h"

#include <QButtonGroup>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr const char* kBg = "#0b0d12";
constexpr const char* kPaneBg = "#05070a";
constexpr const char* kAccent = "#1ca2c3";
constexpr int kGap = 10;
constexpr int kDecodeBudgetKb = 512 * 1024;   // 全分辨率解码缓存上限 ~512MB
}

CompareWindow::CompareWindow(janus::core::IImageSourceRegistry* sources,
                             const QStringList& paths, int startIndex, QWidget* parent)
    : QWidget(parent, Qt::Window), m_sources(sources) {
    setObjectName(QStringLiteral("compareWindow"));
    setFocusPolicy(Qt::StrongFocus);
    resize(1100, 720);
    setStyleSheet(QStringLiteral(
        "#compareWindow{background:%1;}"
        "#cmpTop{background:rgba(18,20,26,170);border-radius:10px;}"
        "#cmpTop QPushButton{color:#e8eaee;background:transparent;border:0;border-radius:7px;padding:6px 12px;font-size:14px;}"
        "#cmpTop QPushButton:hover{background:rgba(255,255,255,28);}"
        "#cmpTop QPushButton:checked{color:%2;}"
        "#cmpZoom{color:#f3f5f7;font-family:'JetBrains Mono','Consolas',monospace;font-size:14px;min-width:48px;}"
        "#compareStrip{background:rgba(10,12,16,200);border:0;}")
        .arg(QString::fromUtf8(kBg), QString::fromUtf8(kAccent)));

    m_ctrl = new CompareController(this);
    m_decoded.setMaxCost(kDecodeBudgetKb);

    // 顶栏：2/4 联段选 + 缩放
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("cmpTop"));
    auto* th = new QHBoxLayout(m_topBar);
    th->setContentsMargins(14, 8, 14, 8);
    auto* twoBtn  = new QPushButton(QStringLiteral("2 联"), m_topBar);
    auto* fourBtn = new QPushButton(QStringLiteral("4 联"), m_topBar);
    twoBtn->setObjectName(QStringLiteral("cmpTwoBtn"));
    fourBtn->setObjectName(QStringLiteral("cmpFourBtn"));
    twoBtn->setCheckable(true); fourBtn->setCheckable(true); twoBtn->setChecked(true);
    auto* modeGroup = new QButtonGroup(this);   // 互斥：点击不取消当前模式
    modeGroup->setExclusive(true);
    modeGroup->addButton(twoBtn);
    modeGroup->addButton(fourBtn);
    auto* minus = new QPushButton(QStringLiteral("−"), m_topBar);
    m_zoomLabel = new QLabel(m_topBar);
    m_zoomLabel->setObjectName(QStringLiteral("cmpZoom"));
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    auto* plus = new QPushButton(QStringLiteral("+"), m_topBar);
    auto* closeBtn = new QPushButton(QStringLiteral("✕"), m_topBar);
    th->addWidget(twoBtn); th->addWidget(fourBtn);
    th->addStretch(1);
    th->addWidget(minus); th->addWidget(m_zoomLabel); th->addWidget(plus);
    th->addSpacing(10); th->addWidget(closeBtn);

    // 胶片条（复用主窗缩略图模型）
    m_stripModel = new ThumbnailModel(m_sources, this);
    m_stripModel->setPaths(paths);
    m_strip = new QListView(this);
    m_strip->setObjectName(QStringLiteral("compareStrip"));
    m_strip->setModel(m_stripModel);
    m_strip->setViewMode(QListView::IconMode);
    m_strip->setFlow(QListView::LeftToRight);
    m_strip->setWrapping(false);
    m_strip->setMovement(QListView::Static);
    m_strip->setFixedHeight(112);
    m_strip->setIconSize(QSize(96, 96));
    m_strip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(kGap, kGap, kGap, kGap);
    auto* trow = new QHBoxLayout;
    trow->addWidget(m_topBar); trow->addStretch(1);
    root->addLayout(trow);
    root->addStretch(1);          // 画布区（paintEvent 绘制）
    root->addWidget(m_strip);

    connect(twoBtn,  &QPushButton::clicked, this, [this] { m_ctrl->setMode(CompareMode::Two); });
    connect(fourBtn, &QPushButton::clicked, this, [this] { m_ctrl->setMode(CompareMode::Four); });
    connect(minus, &QPushButton::clicked, this, [this] { m_ctrl->setZoom(m_ctrl->zoom() - 25); });
    connect(plus,  &QPushButton::clicked, this, [this] { m_ctrl->setZoom(m_ctrl->zoom() + 25); });
    connect(closeBtn, &QPushButton::clicked, this, [this] { close(); });
    connect(m_strip, &QListView::clicked, this, [this](const QModelIndex& idx) {
        if (idx.isValid()) m_ctrl->loadIntoActivePane(idx.row());
    });
    connect(m_ctrl, &CompareController::changed, this, [this, twoBtn, fourBtn] {
        const bool four = m_ctrl->mode() == CompareMode::Four;   // 键鼠统一：模式按钮跟随 controller
        twoBtn->setChecked(!four);
        fourBtn->setChecked(four);
        updateZoomLabel();
        update();
    });

    m_ctrl->start(paths, startIndex);
    updateZoomLabel();
}

QImage CompareWindow::decodeCandidate(int candidateIndex) {
    if (const QImage* cached = m_decoded.object(candidateIndex))
        return *cached;
    QImage img;
    if (m_sources && candidateIndex >= 0) {
        const QString path = m_stripModel->pathAt(candidateIndex);
        if (!path.isEmpty()) {
            auto stream = m_sources->open(path);
            if (stream) img = stream->readFrame(0);
        }
    }
    const int costKb = qMax(1, int(img.sizeInBytes() / 1024));
    m_decoded.insert(candidateIndex, new QImage(img), costKb);   // 有界 LRU，防会话内累积
    return img;
}

QRect CompareWindow::canvasRect() const {
    const int top = m_topBar ? m_topBar->geometry().bottom() + kGap : kGap;
    const int bottom = m_strip ? m_strip->geometry().top() - kGap : height() - kGap;
    return QRect(kGap, top, width() - 2 * kGap, bottom - top);
}

void CompareWindow::updateZoomLabel() {
    if (m_zoomLabel) m_zoomLabel->setText(QStringLiteral("%1%").arg(m_ctrl->zoom()));
}

void CompareWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(QString::fromUtf8(kBg)));
    const QRect canvas = canvasRect();
    if (canvas.width() <= 0 || canvas.height() <= 0) return;
    const auto rects = computeCompareRects(canvas.size(), m_ctrl->paneCount(), kGap);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double f = m_ctrl->zoom() / 100.0;
    for (int i = 0; i < rects.size(); ++i) {
        const QRect pane = rects[i].translated(canvas.topLeft());
        p.fillRect(pane, QColor(QString::fromUtf8(kPaneBg)));
        const int cand = m_ctrl->candidateAt(i);
        const QImage img = (cand >= 0) ? decodeCandidate(cand) : QImage();
        if (!img.isNull()) {
            QSize fit = img.size();
            fit.scale(pane.size(), Qt::KeepAspectRatio);
            const QSize scaled(int(fit.width() * f), int(fit.height() * f));
            QRect target(QPoint(0, 0), scaled);
            target.moveCenter(pane.center());
            p.save();
            p.setClipRect(pane);          // 缩放 >100% 时裁掉溢出，避免盖住相邻窗格
            p.drawImage(target, img);
            p.restore();
        }
        const QString name = QFileInfo(m_ctrl->pathForPane(i)).fileName();
        if (!name.isEmpty()) {
            p.setPen(QColor("#e8eaee"));
            p.drawText(pane.adjusted(10, 8, -10, -10), Qt::AlignTop | Qt::AlignLeft, name);
        }
        if (i == m_ctrl->activePane()) {
            p.setPen(QPen(QColor(QString::fromUtf8(kAccent)), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(pane.adjusted(1, 1, -1, -1));
        }
    }
}

void CompareWindow::mousePressEvent(QMouseEvent* e) {
    const QRect canvas = canvasRect();
    const auto rects = computeCompareRects(canvas.size(), m_ctrl->paneCount(), kGap);
    for (int i = 0; i < rects.size(); ++i) {
        if (rects[i].translated(canvas.topLeft()).contains(e->pos())) {
            m_ctrl->setActivePane(i);
            break;
        }
    }
    QWidget::mousePressEvent(e);
}

void CompareWindow::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_1: m_ctrl->setMode(CompareMode::Two);  e->accept(); return;
        case Qt::Key_2: m_ctrl->setMode(CompareMode::Four); e->accept(); return;
        case Qt::Key_Left:
        case Qt::Key_Right: m_ctrl->cycleActivePane();      e->accept(); return;
        case Qt::Key_Escape: close();                       e->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

}  // namespace janus::ui
