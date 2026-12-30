#include <QCoreApplication>
#include "TrayFlyoutPanel.h"
#include "BrandBadge.h"
#include "MetalBar.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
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

#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"
//
//

#include <algorithm>
#include <cmath>
#include "janus/base/Logger.h"

namespace janus::ui {
using namespace janus::uikit;

namespace {
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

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
    // 圆角表面与金属头自绘(paintEvent);子件配色全在全局 QSS 的 #trayFlyoutPanel 段,随主题
    // 重生成。不设本地样式表:本地表的同名属性会压过全局表,子件就跟不上主题。

    const int fh = fontMetrics().height();
    setFixedWidth(std::clamp(int(std::lround(fh * 21.0)), 300, 400));

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    // ---- 头部:金属品牌栏上的徽标 + 名称 / 状态行 ----
    m_header = new QWidget(this);
    m_header->setObjectName(QStringLiteral("flyHeader"));
    m_header->setFixedHeight(std::max(44, fh * 5 / 2));
    auto* head = new QHBoxLayout(m_header);
    head->setContentsMargins(12, 0, 8, 0);
    head->setSpacing(10);
    m_badge = new QLabel(m_header);
    m_badge->setObjectName(QStringLiteral("flyBrandDot"));
    m_badge->setFixedSize(26, 26);
    head->addWidget(m_badge);
    auto* headText = new QVBoxLayout();
    headText->setSpacing(0);
    auto* title = new QLabel(QStringLiteral("JanusPic"), m_header);
    title->setObjectName(QStringLiteral("flyTitle"));
    m_statusLine = new QLabel(m_header);
    m_statusLine->setObjectName(QStringLiteral("flyStatusLine"));
    headText->addStretch(1);
    headText->addWidget(title);
    headText->addWidget(m_statusLine);
    headText->addStretch(1);
    head->addLayout(headText, 1);
    lay->addWidget(m_header);

    auto* body = new QVBoxLayout();
    body->setContentsMargins(12, 12, 12, 12);
    body->setSpacing(12);
    lay->addLayout(body);

    // ---- 高频操作:打开图片 / 截图(主操作) / 剪贴板 ----
    auto* quick = new QHBoxLayout();
    quick->setSpacing(8);
    quick->addWidget(buildQuickButton(QStringLiteral("open"), qtTrId("打开图片"),
                                      QStringLiteral("flyOpenBtn"), false));
    quick->addWidget(buildQuickButton(QStringLiteral("screenshot"), qtTrId("截图"),
                                      QStringLiteral("flyScreenshotBtn"), true));
    quick->addWidget(buildQuickButton(QStringLiteral("clipboard"), qtTrId("剪贴板"),
                                      QStringLiteral("flyClipboardBtn"), false));
    body->addLayout(quick);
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

    // ---- 剪贴板卡(hasImage 时)。只查格式、不读像素(设计 T4):缩略图位是占位块,
    //      不显示尺寸 ----
    m_clipboardCard = new QFrame(this);
    m_clipboardCard->setObjectName(QStringLiteral("flyClipboardCard"));
    {
        auto* row = new QHBoxLayout(m_clipboardCard);
        row->setContentsMargins(10, 10, 10, 10);
        row->setSpacing(12);
        m_clipThumb = new QLabel(m_clipboardCard);
        m_clipThumb->setObjectName(QStringLiteral("flyClipThumb"));
        m_clipThumb->setFixedSize(84, 56);
        row->addWidget(m_clipThumb, 0, Qt::AlignVCenter);
        auto* col = new QVBoxLayout();
        col->setSpacing(8);
        auto* text = new QLabel(qtTrId("剪贴板中有图片"), m_clipboardCard);
        text->setObjectName(QStringLiteral("flyClipTitle"));
        col->addStretch(1);
        col->addWidget(text);
        auto* acts = new QHBoxLayout();
        acts->setSpacing(6);
        const auto chip = [this](const QString& label, const char* name, bool primary) {
            auto* b = new QToolButton(m_clipboardCard);
            b->setObjectName(QLatin1String(name));
            b->setText(label);
            b->setProperty("flyChip", true);
            if (primary) b->setProperty("flyPrimary", true);
            b->setCursor(Qt::PointingHandCursor);
            return b;
        };
        auto* open = chip(qtTrId("打开"), "flyClipboardOpenBtn", true);
        auto* annotate = chip(qtTrId("标注"), "flyClipboardAnnotateBtn", false);
        auto* saveAs = chip(qtTrId("另存为…"), "flyClipboardSaveBtn", false);
        acts->addWidget(open);
        acts->addWidget(annotate);
        acts->addWidget(saveAs);
        acts->addStretch(1);
        col->addLayout(acts);
        col->addStretch(1);
        row->addLayout(col, 1);
        connect(open, &QToolButton::clicked, this, [this]() {
            hideSuppressed();
            emit clipboardOpenRequested();
        });
        connect(annotate, &QToolButton::clicked, this, [this]() {
            hideSuppressed();
            emit clipboardAnnotateRequested();
        });
        connect(saveAs, &QToolButton::clicked, this, [this]() {
            hideSuppressed();
            emit clipboardSaveAsRequested();
        });
    }
    m_clipboardCard->hide();
    body->addWidget(m_clipboardCard);

    // ---- 最近打开 ----
    auto* recent = new QVBoxLayout();
    recent->setSpacing(4);
    m_recentHeader = new QLabel(qtTrId("最近打开"), this);
    m_recentHeader->setObjectName(QStringLiteral("flyRecentHeader"));
    m_recentHeader->setContentsMargins(4, 0, 4, 0);
    m_recentHeader->hide();
    recent->addWidget(m_recentHeader);
    m_recentHost = new QWidget(this);
    m_recentLay  = new QVBoxLayout(m_recentHost);
    m_recentLay->setContentsMargins(0, 0, 0, 0);
    m_recentLay->setSpacing(0);
    recent->addWidget(m_recentHost);
    body->addLayout(recent);
    body->addStretch(1);

    // ---- 底栏:设置 | 退出 ----
    auto* footRule = new QFrame(this);
    footRule->setProperty("flyRule", true);
    footRule->setFixedHeight(1);
    lay->addWidget(footRule);
    auto* footer = new QWidget(this);
    footer->setObjectName(QStringLiteral("flyFooter"));
    footer->setFixedHeight(40);
    auto* foot = new QHBoxLayout(footer);
    foot->setContentsMargins(12, 0, 12, 0);
    foot->setSpacing(8);
    const auto footBtn = [footer](const QString& text, const char* name) {
        auto* b = new QToolButton(footer);
        b->setObjectName(QLatin1String(name));
        b->setText(text);
        b->setProperty("flyFoot", true);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    auto* shotLibBtn = footBtn(qtTrId("截屏专栏"), "flyScreenshotLibBtn");
    auto* footSep0 = new QFrame(footer);
    footSep0->setProperty("flyRule", true);
    footSep0->setFixedSize(1, 14);
    auto* settingsBtn = footBtn(qtTrId("设置"), "flySettingsBtn");
    auto* quitBtn = footBtn(qtTrId("退出"), "flyQuitBtn");
    auto* footSep = new QFrame(footer);
    footSep->setProperty("flyRule", true);
    footSep->setFixedSize(1, 14);
    foot->addWidget(shotLibBtn);
    foot->addWidget(footSep0);
    foot->addWidget(settingsBtn);
    foot->addWidget(footSep);
    foot->addWidget(quitBtn);
    foot->addStretch(1);
    lay->addWidget(footer);
    connect(shotLibBtn, &QToolButton::clicked, this, [this]() {
        hideSuppressed();
        emit screenshotLibraryRequested();
    });
    connect(settingsBtn, &QToolButton::clicked, this, [this]() {
        hideSuppressed();
        emit settingsRequested();
    });
    connect(quitBtn, &QToolButton::clicked, this, [this]() {
        hideSuppressed();
        emit quitRequested();
    });

    refreshTheme();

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
                                           const QString& name, bool primary) {
    auto* b = new QToolButton(this);
    b->setObjectName(name);
    b->setText(text);
    b->setProperty("flyTile", true);
    if (primary) b->setProperty("flyPrimary", true);
    b->setProperty("flyIcon", iconId);   // refreshTheme 按主题着色
    b->setIconSize(QSize(20, 20));
    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    b->setCursor(Qt::PointingHandCursor);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    b->setFixedHeight(72);
    return b;
}

void TrayFlyoutPanel::refreshTheme() {
    // 主题看应用调色板(ThemeService 设的):面板自己的调色板会被 QSS 的透明底改写成透明,
    // 拿它判断深浅会把绿白误判成红黑。
    const ThemeMode mode = janus::plugin::themeMode();
    const bool dark = mode == ThemeMode::Dark;
    const qreal dpr = devicePixelRatioF();
    if (m_themeKnown && dark == m_dark && qFuzzyCompare(dpr, m_themeDpr)) return;
    m_themeKnown = true;
    m_dark = dark;
    m_themeDpr = dpr;
    const auto bar = janus::uikit::metalBarPalette(janus::uikit::MetalBar::Title, mode);
    m_badge->setPixmap(BrandBadge::composeBadge(m_badge->width(), dpr, bar.badge, bar.badgeRing));
    const QColor ink = janus::uikit::tokenColor(ThemeToken::Text, mode);
    const QColor accentInk = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, mode);
    for (auto* b : findChildren<QToolButton*>()) {
        const QString icon = b->property("flyIcon").toString();
        if (!icon.isEmpty())
            b->setIcon(IconRepository::icon(icon, b->property("flyPrimary").toBool() ? accentInk : ink, 20));
    }
    // 剪贴板占位块:中性竖向渐变 + 居中剪贴板图标(不是缩略图,不读像素)。
    {
        const QSize logical = m_clipThumb->size();
        QPixmap pm(logical * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r(QPointF(0, 0), QSizeF(logical));
        QLinearGradient g(r.topLeft(), r.bottomLeft());
        g.setColorAt(0.0, janus::uikit::tokenColor(ThemeToken::SurfaceHover, mode));
        g.setColorAt(1.0, janus::uikit::tokenColor(ThemeToken::HairlineStrong, mode));
        QPainterPath path;
        path.addRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        p.fillPath(path, g);
        p.setPen(QPen(janus::uikit::tokenColor(ThemeToken::Hairline, mode), 1));
        p.drawPath(path);
        const QPixmap icon = IconRepository::pixmap(QStringLiteral("clipboard"),
            janus::uikit::tokenColor(ThemeToken::TextFaint, mode), 20, dpr);
        p.drawPixmap(QPointF((logical.width() - 20) / 2.0, (logical.height() - 20) / 2.0), icon);
    }
    m_headerCache = QPixmap();
    update();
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
    const qreal dpr = devicePixelRatioF();
    for (int i = 0; i < m_recents.size(); ++i) {
        const RecentItem& it = m_recents.at(i);
        // 一行:28px 占位色块 · 文件名(等宽,中间省略) · 右侧时间。按钮文字就是文件名,
        // 时间是行内右对齐的子标签。
        auto* row = new QToolButton(m_recentHost);
        row->setObjectName(QStringLiteral("flyRecentRow%1").arg(i));
        row->setProperty("flyRecent", true);
        row->setFixedHeight(40);
        row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        row->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        row->setCursor(Qt::PointingHandCursor);
        QPixmap swatch(QSize(28, 28) * dpr);
        swatch.setDevicePixelRatio(dpr);
        swatch.fill(Qt::transparent);
        {
            QPainter p(&swatch);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF r(0, 0, 28, 28);
            QPainterPath path;
            path.addRoundedRect(r, 4, 4);
            p.fillPath(path, recentSwatch(it.seed, r));
        }
        row->setIcon(QIcon(swatch));
        row->setIconSize(QSize(28, 28));
        auto* when = new QLabel(it.subtitle, row);
        when->setProperty("flyRecentWhen", true);
        auto* rowLay = new QHBoxLayout(row);
        rowLay->setContentsMargins(0, 0, 6, 0);
        rowLay->addStretch(1);
        rowLay->addWidget(when);
        row->ensurePolished();
        when->ensurePolished();
        const int room = width() - 24 - 12 - 28 - 10 - when->sizeHint().width() - 12;
        row->setText(row->fontMetrics().elidedText(it.title, Qt::ElideMiddle, std::max(48, room)));
        row->setToolTip(it.path);
        row->setAccessibleName(it.subtitle.isEmpty() ? it.title
                                                     : it.title + QStringLiteral(" · ") + it.subtitle);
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
    const auto trayAdapter = platform::resolveShellService<janus::spi::ITrayHostAdapter>(
        &UiShellRegistry::trayHostAdapter, &UiShellRegistry::setTrayHostAdapter,
        &platform::createDefaultTrayHostAdapter);
    if (trayAdapter && !trayAdapter->supportsAnchoredFlyout()
        && (trayIconGeometry.isNull() || trayIconGeometry.isEmpty())) {
        janus::base::Logger::instance().info(
            "janus.ui.tray",
            QStringLiteral("flyout: anchored flyout unsupported with empty tray geometry"));
        return;
    }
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
    refreshTheme();   // 面板常驻复用:换过主题或屏幕 DPR 后,弹出前重着色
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
    if (const auto trayAdapter = platform::resolveShellService<janus::spi::ITrayHostAdapter>(
            &UiShellRegistry::trayHostAdapter, &UiShellRegistry::setTrayHostAdapter,
            &platform::createDefaultTrayHostAdapter)) {
        createWinId();
        const auto handle = platform::makeNativeWindowHandle(winId());
        if (!trayAdapter->preparePopupActivation(handle)) {
            janus::base::Logger::instance().info(
                "janus.ui.tray",
                QStringLiteral("flyout: SetForegroundWindow denied; relying on auto-dismiss fallback"));
        }
    }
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
    const ThemeMode mode = m_dark ? ThemeMode::Dark : ThemeMode::Light;
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    p.fillPath(path, janus::uikit::tokenColor(ThemeToken::Surface, mode));

    // 金属头:底色按「尺寸 × DPR × 主题」缓存成位图,常态重绘只是一次 drawPixmap;
    // 裁进面板圆角,不装 MetalBarDecor(Popup 没有失焦叠层与投影的落点)。
    const QRect header = m_header->geometry();
    const qreal dpr = devicePixelRatioF();
    const QSize px = (QSizeF(header.size()) * dpr).toSize();
    if (m_headerCache.isNull() || m_headerCache.size() != px) {
        m_headerCache = QPixmap(px);
        m_headerCache.setDevicePixelRatio(dpr);
        m_headerCache.fill(Qt::transparent);
        QPainter hp(&m_headerCache);
        hp.setRenderHint(QPainter::Antialiasing);
        paintMetalBar(hp, QRectF(QPointF(0, 0), QSizeF(header.size())),
                      janus::uikit::metalBarPalette(janus::uikit::MetalBar::Title, mode),
                      MetalEdge::Bottom);
    }
    p.save();
    p.setClipPath(path);
    p.drawPixmap(header.topLeft(), m_headerCache);
    p.restore();

    p.setPen(QPen(janus::uikit::tokenColor(ThemeToken::Hairline, mode), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

}  // namespace janus::ui
