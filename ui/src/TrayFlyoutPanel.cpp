#include <QCoreApplication>
#include "TrayFlyoutPanel.h"
#include "janus/ui/IconRepository.h"
#include <QCursor>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#ifdef Q_OS_WIN

#include <windows.h>
#endif

#include <algorithm>
#include <cmath>
#include "janus/base/Logger.h"

namespace janus::ui {

namespace {
// HUD 配色(tokens.css --hud-*,跨主题恒定深底;FullScreenBar 同族)。
const QColor kHudBg(35, 39, 47, 242);          // 面板底(比工具条更实,242/255)
const QColor kHudHairline(255, 255, 255, 31);  // 白 12% 发丝
const QColor kHudText(249, 250, 251);          // 近白
const QColor kHudMuted(160, 167, 180);         // 次级文字
const QColor kSuccess(64, 192, 128);           // 状态绿点
constexpr int kMaxRecentRows  = 3;             // 设计稿最近区行数
constexpr int kAutoDismissMs  = 15000;         // grab 异常残留兜底(设计 T1)

// 最近项占位色块(设计稿 seed 渐变,零解码):按 seed 相位取双色。
QLinearGradient recentSwatch(int seed, const QRectF& r) {
    QLinearGradient g(r.topLeft(), r.bottomRight());
    g.setColorAt(0.0, QColor::fromHsv((190 + seed * 26) % 360, 120, 220));
    g.setColorAt(1.0, QColor::fromHsv((290 + seed * 10) % 360, 140, 190));
    return g;
}
}  // namespace

TrayFlyoutPanel::TrayFlyoutPanel(QWidget* parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint) {
    setObjectName(QStringLiteral("trayFlyoutPanel"));
    setAttribute(Qt::WA_TranslucentBackground);
    // 全局 QSS 会给 QWidget 涂 surface 底,盖住自绘半透明面板(FullScreenBar
    // 同教训);本子树清零,子件样式随后单独给。
    setStyleSheet(QStringLiteral(
        "#trayFlyoutPanel, #trayFlyoutPanel QWidget { background: transparent; "
        "color: rgb(249,250,251); }"));

    const int fh  = fontMetrics().height();
    const int pad = std::max(10, int(std::lround(fh * 0.8)));
    setFixedWidth(std::clamp(int(std::lround(fh * 19.5)), 280, 380));

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(pad, pad, pad, 0);
    lay->setSpacing(std::max(6, fh / 3));

    // ---- 头部:品牌环(paintEvent 画)留位 + 标题/状态行 ----
    auto* head = new QHBoxLayout();
    head->setSpacing(std::max(8, fh / 2));
    auto* brandSpacer = new QWidget(this);   // 品牌环画在此格(paintEvent)
    brandSpacer->setObjectName(QStringLiteral("flyBrandDot"));
    brandSpacer->setFixedSize(int(fh * 1.7), int(fh * 1.7));
    head->addWidget(brandSpacer);
    auto* headText = new QVBoxLayout();
    headText->setSpacing(1);
    auto* title = new QLabel(QStringLiteral("JanusPic"), this);
    title->setStyleSheet(QStringLiteral("font-weight:600;"));
    m_statusLine = new QLabel(this);
    m_statusLine->setObjectName(QStringLiteral("flyStatusLine"));
    m_statusLine->setStyleSheet(
        QStringLiteral("color:rgb(160,167,180); font-size:%1px;")
            .arg(std::max(9, fh * 3 / 5)));
    headText->addWidget(title);
    headText->addWidget(m_statusLine);
    head->addLayout(headText, 1);
    lay->addLayout(head);
    lay->addWidget([this]() {   // 发丝分隔
        auto* s = new QFrame(this);
        s->setFixedHeight(1);
        s->setStyleSheet(QStringLiteral("background:rgba(255,255,255,31);"));
        return s;
    }());

    // ---- 高频操作:打开图片 / 截图 / 剪贴板 ----
    auto* quick = new QHBoxLayout();
    quick->setSpacing(std::max(6, fh / 3));
    quick->addWidget(buildQuickButton(QStringLiteral("open"),
                                      qtTrId("打开图片"),
                                      QStringLiteral("flyOpenBtn")));
    quick->addWidget(buildQuickButton(QStringLiteral("camera"),
                                      qtTrId("截图"),
                                      QStringLiteral("flyScreenshotBtn")));
    quick->addWidget(buildQuickButton(QStringLiteral("clipboard"),
                                      qtTrId("剪贴板"),
                                      QStringLiteral("flyClipboardBtn")));
    lay->addLayout(quick);
    connect(findChild<QToolButton*>(QStringLiteral("flyOpenBtn")),
            &QToolButton::clicked, this, [this]() {
                hideSuppressed();
                emit openImageRequested();
            });
    connect(findChild<QToolButton*>(QStringLiteral("flyScreenshotBtn")),
            &QToolButton::clicked, this, [this]() {
                hideSuppressed();
                emit screenshotRequested();
            });
    connect(findChild<QToolButton*>(QStringLiteral("flyClipboardBtn")),
            &QToolButton::clicked, this, [this]() {
                hideSuppressed();
                emit clipboardOpenRequested();
            });

    // ---- 剪贴板轻量卡(hasImage 时;零像素读取,设计 T4) ----
    m_clipboardCard = new QFrame(this);
    m_clipboardCard->setObjectName(QStringLiteral("flyClipboardCard"));
    m_clipboardCard->setStyleSheet(QStringLiteral(
        "#flyClipboardCard { background: rgba(255,255,255,13); "
        "border: 1px solid rgba(255,255,255,31); border-radius: %1px; }")
        .arg(std::max(6, fh / 3)));
    {
        auto* row = new QHBoxLayout(m_clipboardCard);
        const int cardPad = std::max(8, fh / 2);
        row->setContentsMargins(cardPad, cardPad * 3 / 4, cardPad, cardPad * 3 / 4);
        row->setSpacing(cardPad);
        auto* icon = new QLabel(m_clipboardCard);
        icon->setPixmap(IconRepository::icon(QStringLiteral("clipboard"),
                                             kHudText, fh)
                            .pixmap(fh, fh));
        row->addWidget(icon);
        auto* text = new QLabel(qtTrId("剪贴板中有图片"), m_clipboardCard);
        row->addWidget(text, 1);
        auto* open = new QToolButton(m_clipboardCard);
        open->setObjectName(QStringLiteral("flyClipboardOpenBtn"));
        open->setText(qtTrId("打开"));
        open->setCursor(Qt::PointingHandCursor);
        open->setStyleSheet(QStringLiteral(
            "QToolButton { background: rgb(64,171,199); color: rgb(8,34,43); "
            "border: none; border-radius: %1px; padding: %2px %3px; "
            "font-weight: 600; }")
            .arg(std::max(4, fh / 4)).arg(std::max(3, fh / 5))
            .arg(std::max(8, fh / 2)));
        row->addWidget(open);
        connect(open, &QToolButton::clicked, this, [this]() {
            hideSuppressed();
            emit clipboardOpenRequested();
        });
    }
    m_clipboardCard->hide();
    lay->addWidget(m_clipboardCard);

    // ---- 最近打开 ----
    m_recentHeader = new QLabel(qtTrId("最近打开"), this);
    m_recentHeader->setObjectName(QStringLiteral("flyRecentHeader"));
    m_recentHeader->setStyleSheet(
        QStringLiteral("color:rgb(160,167,180); font-size:%1px; "
                       "font-weight:600; letter-spacing:1px;")
            .arg(std::max(8, fh * 3 / 5)));
    m_recentHeader->hide();
    lay->addWidget(m_recentHeader);
    m_recentHost = new QWidget(this);
    m_recentLay  = new QVBoxLayout(m_recentHost);
    m_recentLay->setContentsMargins(0, 0, 0, 0);
    m_recentLay->setSpacing(2);
    lay->addWidget(m_recentHost);

    // ---- 底栏:设置 | 退出 ----
    lay->addStretch(1);
    auto* footSep = new QFrame(this);
    footSep->setFixedHeight(1);
    footSep->setStyleSheet(QStringLiteral("background:rgba(255,255,255,31);"));
    lay->addWidget(footSep);
    auto* foot = new QHBoxLayout();
    foot->setContentsMargins(0, 0, 0, 0);
    foot->setSpacing(0);
    auto footBtn = [this, fh](const QString& iconId, const QString& text,
                              const QString& name) {
        auto* b = new QToolButton(this);
        b->setObjectName(name);
        b->setText(text);
        b->setIcon(IconRepository::icon(iconId, kHudMuted,
                                        std::max(12, fh * 4 / 5)));
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setCursor(Qt::PointingHandCursor);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setStyleSheet(QStringLiteral(
            "QToolButton { border:none; color:rgb(160,167,180); padding:%1px; }"
            "QToolButton:hover { background:rgba(255,255,255,20); "
            "color:rgb(249,250,251); }").arg(std::max(6, fh / 2)));
        return b;
    };
    auto* settingsBtn = footBtn(QStringLiteral("settings"),
                                qtTrId("设置"),
                                QStringLiteral("flySettingsBtn"));
    auto* quitBtn = footBtn(QStringLiteral("power"), qtTrId("退出"),
                            QStringLiteral("flyQuitBtn"));
    foot->addWidget(settingsBtn);
    foot->addWidget(quitBtn);
    lay->addLayout(foot);
    connect(settingsBtn, &QToolButton::clicked, this, [this]() {
        hideSuppressed();
        emit settingsRequested();
    });
    connect(quitBtn, &QToolButton::clicked, this, [this]() {
        hideSuppressed();
        emit quitRequested();
    });

    m_autoDismiss = new QTimer(this);
    m_autoDismiss->setSingleShot(true);
    m_autoDismiss->setInterval(kAutoDismissMs);
    connect(m_autoDismiss, &QTimer::timeout, this,
            &TrayFlyoutPanel::hideSuppressed);

    // latch 过期兜底:可重启成员定时器(复核修正片2低:每置一次 latch 就
    // 起一个不可取消的 singleShot,旧回调会在 2s 后误清新一轮 latch)。
    m_latchExpire = new QTimer(this);
    m_latchExpire->setSingleShot(true);
    m_latchExpire->setInterval(2000);
    connect(m_latchExpire, &QTimer::timeout, this,
            [this]() { m_toggleLatch = false; });
}

QSize TrayFlyoutPanel::boundedPanelSize(const QSize& want, const QSize& avail) {
    return QSize(std::min(want.width(), avail.width()),
                 std::min(want.height(), avail.height()));
}

QPoint TrayFlyoutPanel::clampedPopupPosition(const QRect& avail,
                                             const QRect& tray,
                                             const QSize& panel) {
    const int gap = 8;
    // 任务栏方位 = trayRect 中心距可用区四边最近者;面板贴向对侧内部。
    const QPoint c = tray.center();
    const int dBottom = avail.bottom() - c.y();
    const int dTop    = c.y() - avail.top();
    const int dRight  = avail.right() - c.x();
    const int dLeft   = c.x() - avail.left();
    const int dMin    = std::min({dBottom, dTop, dRight, dLeft});
    QPoint pos;
    if (dMin == dBottom) {        // 任务栏在底(典型)
        pos = QPoint(tray.right() - panel.width(),
                     tray.top() - gap - panel.height());
    } else if (dMin == dTop) {    // 任务栏在顶
        pos = QPoint(tray.right() - panel.width(), tray.bottom() + gap);
    } else if (dMin == dRight) {  // 任务栏在右
        pos = QPoint(tray.left() - gap - panel.width(),
                     tray.bottom() - panel.height());
    } else {                      // 任务栏在左
        pos = QPoint(tray.right() + gap, tray.bottom() - panel.height());
    }
    // 手写夹取:面板≥可用区时 hi<lo,std::clamp 是 UB——min 后 max,
    // 倒置时贴左/上边,良性(复核修正片2中3)。
    const int hiX = avail.right() - panel.width() + 1;
    const int hiY = avail.bottom() - panel.height() + 1;
    pos.setX(std::max(avail.left(), std::min(pos.x(), hiX)));
    pos.setY(std::max(avail.top(), std::min(pos.y(), hiY)));
    return pos;
}

QWidget* TrayFlyoutPanel::buildQuickButton(const QString& iconId,
                                           const QString& text,
                                           const QString& name) {
    const int fh = fontMetrics().height();
    auto* b = new QToolButton(this);
    b->setObjectName(name);
    b->setText(text);
    b->setIcon(IconRepository::icon(iconId, QColor(64, 171, 199),
                                    std::max(14, fh)));
    b->setIconSize(QSize(std::max(14, fh), std::max(14, fh)));
    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    b->setCursor(Qt::PointingHandCursor);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    b->setStyleSheet(QStringLiteral(
        "QToolButton { border:1px solid rgba(255,255,255,31); "
        "background:rgba(255,255,255,13); border-radius:%1px; "
        "padding:%2px 4px; color:rgb(249,250,251); }"
        "QToolButton:hover { background:rgba(255,255,255,31); }")
        .arg(std::max(6, fh / 3)).arg(std::max(6, fh / 2)));
    return b;
}

void TrayFlyoutPanel::setRecents(const QVector<RecentItem>& items) {
    m_recents = items.mid(0, kMaxRecentRows);
    rebuildRecents();
}

void TrayFlyoutPanel::rebuildRecents() {
    // 清旧行(delete 立即,行数小无闪烁顾虑;objectName 索引稳定)。
    const auto old = m_recentHost->findChildren<QToolButton*>();
    for (auto* b : old) delete b;
    m_recentHeader->setVisible(!m_recents.isEmpty());
    const int fh = fontMetrics().height();
    for (int i = 0; i < m_recents.size(); ++i) {
        const RecentItem& it = m_recents.at(i);
        auto* row = new QToolButton(m_recentHost);
        row->setObjectName(QStringLiteral("flyRecentRow%1").arg(i));
        // 双行文本(标题+副文)以富文本近似:QToolButton 单行——用两行拼
        // \n + 左对齐样式;色块经样式表画不了渐变,置图标为程序化色块。
        row->setText(it.title + QLatin1Char('\n') + it.subtitle);
        QPixmap swatch(int(fh * 2.1), int(fh * 1.6));
        swatch.fill(Qt::transparent);
        {
            QPainter p(&swatch);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF r(0, 0, swatch.width(), swatch.height());
            QPainterPath path;
            path.addRoundedRect(r, 3, 3);
            p.fillPath(path, recentSwatch(it.seed, r));
        }
        row->setIcon(QIcon(swatch));
        row->setIconSize(swatch.size());
        row->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        row->setCursor(Qt::PointingHandCursor);
        row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        row->setStyleSheet(QStringLiteral(
            "QToolButton { border:none; text-align:left; padding:%1px; "
            "border-radius:%2px; color:rgb(249,250,251); }"
            "QToolButton:hover { background:rgba(255,255,255,26); }")
            .arg(std::max(4, fh / 4)).arg(std::max(4, fh / 4)));
        const QString path = it.path;
        connect(row, &QToolButton::clicked, this, [this, path]() {
            hideSuppressed();
            emit recentActivated(path);
        });
        m_recentLay->addWidget(row);
    }
    m_recentHost->setVisible(!m_recents.isEmpty());
}

void TrayFlyoutPanel::setClipboardAvailable(bool hasImage) {
    m_clipboardCard->setVisible(hasImage);
}

void TrayFlyoutPanel::setStatusLine(const QString& text) {
    m_statusLine->setText(text);
}

void TrayFlyoutPanel::popupAt(const QRect& trayIconGeometry) {
    // 目标屏回退链(设计 T8):trayRect 屏 → 鼠标屏 → 主屏 → 不弹。
    QScreen* screen = nullptr;
    if (trayIconGeometry.isValid() && !trayIconGeometry.isEmpty())
        screen = QGuiApplication::screenAt(trayIconGeometry.center());
    if (!screen) screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (!screen) {
        janus::base::Logger::instance().warn(
            "janus.ui.tray", QStringLiteral("flyout: no screen, not showing"));
        return;
    }
    adjustSize();
    const QRect avail = screen->availableGeometry();
    // 高缩放/小屏:面板可能大于可用区——尺寸先钳(内容裁切为取舍,不引
    // 滚动区,极端场景保「不越界不 UB」),位置经纯函数夹取(片2中3)。
    const QSize sz = boundedPanelSize(size(), avail.size());
    if (sz != size()) setFixedSize(sz);   // 覆盖构造 fixedWidth,极端场景定格
    // geometry 无效(offscreen/部分壳环境)回退鼠标锚点小矩形——latch 因果
    // 判定(hideEvent 的 contains(QCursor))也以此为准,存**实际使用**矩形。
    const QRect tray  = trayIconGeometry.isValid() && !trayIconGeometry.isEmpty()
        ? trayIconGeometry
        : QRect(QCursor::pos() - QPoint(8, 8), QSize(16, 16));
    m_lastTrayRect = tray;
    move(clampedPopupPosition(avail, tray, sz));

    m_toggleLatch = false;   // 新一轮弹出:旧因果作废
    m_latchExpire->stop();
#ifdef Q_OS_WIN
    // 前台授权必须先于 show:Popup 的键鼠 grab 在 show(openPopup)时建立,
    // 后台窗口 grab 不完整且事后 SFW 不会重试 grab(片2中1)。托盘点击
    // 线程通常持有授权;失败仅日志,依赖 15s 收起+托盘 toggle 双兜底。
    createWinId();
    if (!::SetForegroundWindow(reinterpret_cast<HWND>(winId()))) {
        janus::base::Logger::instance().info(
            "janus.ui.tray",
            QStringLiteral("flyout: SetForegroundWindow denied; relying on "
                           "auto-dismiss fallback"));
    }
#endif
    show();
    activateWindow();
    raise();
}

bool TrayFlyoutPanel::consumeTrayToggleLatch() {
    const bool v = m_toggleLatch;
    m_toggleLatch = false;
    m_latchExpire->stop();
    return v;
}

void TrayFlyoutPanel::setAutoDismissForTest(int ms) {
    m_autoDismiss->setInterval(std::max(1, ms));
}

void TrayFlyoutPanel::dismiss() { hideSuppressed(); }

void TrayFlyoutPanel::hideSuppressed() {
    m_suppressLatch = true;
    hide();
    m_suppressLatch = false;
}

void TrayFlyoutPanel::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {   // Popup 键盘 grab:Esc 显式收起
        hideSuppressed();
        e->accept();
        return;
    }
    QWidget::keyPressEvent(e);
}

void TrayFlyoutPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    m_autoDismiss->start();
}

void TrayFlyoutPanel::enterEvent(QEnterEvent* e) {
    QWidget::enterEvent(e);
    m_autoDismiss->start();   // 交互中重置兜底窗
}

void TrayFlyoutPanel::hideEvent(QHideEvent* e) {
    m_autoDismiss->stop();
    // 因果 latch(设计 T1/三审中1):非程序化隐藏(=Qt Popup 点外自动关)
    // 且指针落在最近一次托盘矩形内 → 这次隐藏正是「点托盘想关」;随后到达
    // 的 activated(Trigger) 消费之,不重弹。Esc/动作/超时都走 suppress。
    if (!m_suppressLatch && m_lastTrayRect.isValid()
        && m_lastTrayRect.contains(QCursor::pos())) {
        m_toggleLatch = true;
        m_latchExpire->start();   // Trigger 丢失防吞兜底(可重启,不误清后轮)
    }
    QWidget::hideEvent(e);
}

void TrayFlyoutPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal radius = std::max(8, fontMetrics().height() / 2 + 4);
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
                        radius, radius);
    p.fillPath(path, kHudBg);
    p.setPen(QPen(kHudHairline, 1));
    p.drawPath(path);

    // 品牌 Logo + 状态绿点(设计稿头部),画进 flyBrandDot 预留格。金属版 Logo
    // (与标题栏徽标、应用图标同源,产品决定 2026-10-22),不再自绘双色环。
    if (auto* dot = findChild<QWidget*>(QStringLiteral("flyBrandDot"))) {
        const QRectF r = QRectF(dot->geometry()).adjusted(2, 2, -2, -2);
        const qreal dpr = devicePixelRatioF();
        const QSize px = (r.size() * dpr).toSize();
        if (m_brandLogo.isNull() || m_brandLogo.devicePixelRatio() != dpr
            || m_brandLogo.width() != px.width()) {
            const QPixmap source(QStringLiteral(":/janus/brand/logo-metal.png"));
            if (!source.isNull()) {
                m_brandLogo = source.scaled(px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                m_brandLogo.setDevicePixelRatio(dpr);
            }
        }
        if (!m_brandLogo.isNull()) {
            const QSizeF logical = QSizeF(m_brandLogo.size()) / dpr;
            p.drawPixmap(QPointF(r.center().x() - logical.width() / 2.0,
                                 r.center().y() - logical.height() / 2.0), m_brandLogo);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(kSuccess);
        const qreal d = r.width() * 0.28;
        p.drawEllipse(QRectF(r.right() - d * 0.7, r.top() - d * 0.1, d, d));
    }
}

}  // namespace janus::ui
