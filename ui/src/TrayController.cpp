#include <QCoreApplication>
#include "TrayController.h"
#include "TrayFlyoutPanel.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/RecentFiles.h"
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QSystemTrayIcon>

namespace janus::ui {

namespace {
constexpr const char* kClipboardCardKey = "ui/tray/clipboardCard";
constexpr const char* kBalloonShownKey  = "ui/tray/balloonShown";

// 最近项副文:「JPG · 今天 09:41」风格(轻量,不探盘)。
QString recentSubtitle(const janus::core::RecentEntry& e) {
    const QString ext = QFileInfo(e.path).suffix().toUpper();
    QString when;
    if (e.lastOpened.isValid()) {
        const QDate d = e.lastOpened.date();
        const QDate today = QDate::currentDate();
        if (d == today)
            when = qtTrId("今天 ")
                + e.lastOpened.time().toString(QStringLiteral("HH:mm"));
        else if (d == today.addDays(-1))
            when = qtTrId("昨天");
        else
            when = QLocale::system().toString(d, QLocale::ShortFormat);
    }
    if (ext.isEmpty()) return when;
    return when.isEmpty() ? ext : ext + QStringLiteral(" · ") + when;
}
}  // namespace

TrayController::TrayController(janus::base::IConfigStore* config,
                               janus::core::RecentFiles* recents,
                               AvailabilityProbe probe, QObject* parent)
    : QObject(parent),
      m_config(config),
      m_recents(recents),
      m_probe(std::move(probe)) {
    if (!m_probe)
        m_probe = []() { return QSystemTrayIcon::isSystemTrayAvailable(); };

    m_tray = new QSystemTrayIcon(this);
    // 图标与任务栏同源:main.cpp 已 setWindowIcon(多尺寸 ICO 在 app 资源,
    // ui 库经 windowIcon 取,不直连 app qrc)。
    m_tray->setIcon(QApplication::windowIcon());
    setResident(false);   // 初始 tooltip

    // ---- 右键菜单(原生 QMenu;项文案对齐设计稿) ----
    m_menu = new QMenu();
    auto* openMain = m_menu->addAction(qtTrId("打开主窗口"));
    connect(openMain, &QAction::triggered, this,
            &TrayController::openMainRequested);
    auto* openImage = m_menu->addAction(qtTrId("打开图片…"));
    connect(openImage, &QAction::triggered, this,
            &TrayController::openImageRequested);
    auto* screenshot = m_menu->addAction(qtTrId("截图"));
    connect(screenshot, &QAction::triggered, this,
            &TrayController::screenshotRequested);
    auto* openClip = m_menu->addAction(qtTrId("打开剪贴板图片"));
    connect(openClip, &QAction::triggered, this,
            &TrayController::clipboardOpenRequested);
    m_menu->addSeparator();
    m_recentMenu = m_menu->addMenu(qtTrId("最近打开"));
    connect(m_recentMenu, &QMenu::aboutToShow, this,
            &TrayController::rebuildRecentMenu);
    auto* settings = m_menu->addAction(qtTrId("设置…"));
    connect(settings, &QAction::triggered, this,
            &TrayController::settingsRequested);
    m_menu->addSeparator();
    auto* quit = m_menu->addAction(qtTrId("退出 JanusPic"));
    connect(quit, &QAction::triggered, this, &TrayController::quitRequested);
    m_tray->setContextMenu(m_menu);

    // ---- 左键 flyout(信号原样转发;面板动作前已自 dismiss) ----
    m_flyout = new TrayFlyoutPanel();
    connect(m_flyout, &TrayFlyoutPanel::openImageRequested, this,
            &TrayController::openImageRequested);
    connect(m_flyout, &TrayFlyoutPanel::screenshotRequested, this,
            &TrayController::screenshotRequested);
    connect(m_flyout, &TrayFlyoutPanel::clipboardOpenRequested, this,
            &TrayController::clipboardOpenRequested);
    connect(m_flyout, &TrayFlyoutPanel::recentActivated, this,
            &TrayController::recentActivated);
    connect(m_flyout, &TrayFlyoutPanel::settingsRequested, this,
            &TrayController::settingsRequested);
    connect(m_flyout, &TrayFlyoutPanel::quitRequested, this,
            &TrayController::quitRequested);

    connect(m_tray, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason r) { onActivated(r); });
}

TrayController::~TrayController() {
    delete m_flyout;   // 无父顶层窗,显式释放
    delete m_menu;     // setContextMenu 不接管所有权
}

bool TrayController::isAvailable() const { return m_probe(); }

void TrayController::setIconVisible(bool visible) {
    m_iconVisible = visible;
    m_tray->setVisible(visible);
}

void TrayController::setResident(bool resident) {
    m_resident = resident;
    m_tray->setToolTip(resident
        ? qtTrId("JanusPic — 后台运行中")
        : QStringLiteral("JanusPic"));
}

QString TrayController::statusText() const {
    const QString ver = QCoreApplication::applicationVersion();
    const QString state = m_resident ? qtTrId("后台运行中")
                                     : qtTrId("运行中");
    return ver.isEmpty() ? state : state + QStringLiteral(" · ") + ver;
}

void TrayController::showFirstResidencyBalloonOnce() {
    if (!m_config) return;
    if (m_config->get(QLatin1String(kBalloonShownKey), false).toBool()) return;
    m_config->set(QLatin1String(kBalloonShownKey), true);
    m_config->sync();
    // 系统通知助手可能压制,不补偿(设计 §6-10);仅首次一条。
    m_tray->showMessage(
        qtTrId("JanusPic 仍在后台运行"),
        qtTrId("窗口已最小化到托盘。点击托盘图标随时唤出。"),
        QSystemTrayIcon::Information, 5000);
}

void TrayController::onActivated(int reason) {
    switch (reason) {
    case QSystemTrayIcon::Trigger:
        if (m_flyout->isVisible()) {          // offscreen/未自关:显式收
            m_flyout->dismiss();
            return;
        }
        if (m_flyout->consumeTrayToggleLatch())   // 点托盘刚把它关了:toggle-off
            return;
        popupFlyout();
        return;
    case QSystemTrayIcon::DoubleClick:
        m_flyout->dismiss();
        emit openMainRequested();
        return;
    case QSystemTrayIcon::Context:
        // 复核修正(片3低1):右键也会先把 flyout 点隐并置 latch(hideEvent
        // 分不出键别)——消费丢弃,否则 2s 内下一次左键被误吞。菜单本身由
        // QSystemTrayIcon 原生接管。
        m_flyout->consumeTrayToggleLatch();
        return;
    default:
        return;
    }
}

void TrayController::popupFlyout() {
    // 弹出现装配(设计:不缓存、不常驻监听)。
    m_flyout->setStatusLine(statusText());

    QVector<TrayFlyoutPanel::RecentItem> items;
    if (m_recents) {
        const auto entries = m_recents->entries();
        int seed = 0;
        for (const auto& e : entries) {
            items.append({e.path, QFileInfo(e.path).fileName(),
                          recentSubtitle(e), seed++});
            if (items.size() >= 3) break;
        }
    }
    m_flyout->setRecents(items);

    // 剪贴板 formats 轻探(hasImage 只查格式列表,零像素读取,设计 T4);
    // 设置关则连探测都不做。
    bool clipImage = false;
    if (m_config
        && m_config->get(QLatin1String(kClipboardCardKey), true).toBool()) {
        const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
        clipImage = mime && mime->hasImage();
    }
    m_flyout->setClipboardAvailable(clipImage);

    m_flyout->popupAt(m_tray->geometry());
}

void TrayController::rebuildRecentMenu() {
    m_recentMenu->clear();
    if (!m_recents) return;
    const auto entries = m_recents->entries();
    if (entries.isEmpty()) {
        auto* none = m_recentMenu->addAction(qtTrId("(无)"));
        none->setEnabled(false);
        return;
    }
    for (const auto& e : entries) {
        auto* act = m_recentMenu->addAction(QFileInfo(e.path).fileName());
        const QString path = e.path;
        connect(act, &QAction::triggered, this,
                [this, path]() { emit recentActivated(path); });
    }
}

}  // namespace janus::ui
