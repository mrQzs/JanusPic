#include <QCoreApplication>
#include "TrayController.h"
#include "TrayFlyoutPanel.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/RecentFiles.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/PinWindowManager.h"
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QPalette>
#include <QSystemTrayIcon>
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"
namespace janus::ui {
using namespace janus::uikit;
namespace {
constexpr const char* kClipboardCardKey = "ui/tray/clipboardCard"; constexpr const char* kBalloonShownKey  = "ui/tray/balloonShown";
constexpr const char* kScreenshotCommand = "com.janus.screenshot.capture-region";
bool defaultTraySupported();
bool waylandTrayFallbackNeeded(const QSystemTrayIcon* tray);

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
    return when.isEmpty() ? ext : when;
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
        m_probe = &defaultTraySupported;

    m_tray = new QSystemTrayIcon(this);
    // 图标与任务栏同源:main.cpp 已 setWindowIcon(多尺寸 ICO 在 app 资源,
    // ui 库经 windowIcon 取,不直连 app qrc)。
    QIcon trayIcon = QApplication::windowIcon();
#ifdef Q_OS_MACOS
    trayIcon.setIsMask(true);
#endif
    m_tray->setIcon(trayIcon);
    setResident(false);   // 初始 tooltip

    // ---- 右键菜单(原生 QMenu;B11-03:带图标,打开主窗口为默认项加粗,截图带当前快捷键) ----
    m_menu = new QMenu();
    auto* openMain = m_menu->addAction(qtTrId("打开主窗口"));
    openMain->setProperty("trayIcon", QStringLiteral("image"));
    m_menu->setDefaultAction(openMain);
    connect(openMain, &QAction::triggered, this,
            &TrayController::openMainRequested);
    auto* openImage = m_menu->addAction(qtTrId("打开图片…"));
    openImage->setProperty("trayIcon", QStringLiteral("open"));
    connect(openImage, &QAction::triggered, this,
            &TrayController::openImageRequested);
    m_screenshotAct = m_menu->addAction(qtTrId("截图"));
    m_screenshotAct->setProperty("trayIcon", QStringLiteral("screenshot"));
    connect(m_screenshotAct, &QAction::triggered, this,
            &TrayController::screenshotRequested);
    auto* shotLibAct = m_menu->addAction(qtTrId("截屏专栏…"));
    shotLibAct->setProperty("trayIcon", QStringLiteral("collection"));
    connect(shotLibAct, &QAction::triggered, this,
            &TrayController::screenshotLibraryRequested);
    auto* openClip = m_menu->addAction(qtTrId("打开剪贴板图片"));
    openClip->setProperty("trayIcon", QStringLiteral("clipboard"));
    connect(openClip, &QAction::triggered, this,
            &TrayController::clipboardOpenRequested);
    m_pinMenu = m_menu->addMenu(qtTrId("贴图管理"));
    m_pinMenu->menuAction()->setProperty("trayIcon", QStringLiteral("pin"));
    connect(m_pinMenu, &QMenu::aboutToShow, this,
            &TrayController::rebuildPinMenu);
    m_recentMenu = m_menu->addMenu(qtTrId("最近打开"));
    m_recentMenu->menuAction()->setProperty("trayIcon", QStringLiteral("clock"));
    connect(m_recentMenu, &QMenu::aboutToShow, this,
            &TrayController::rebuildRecentMenu);
    m_menu->addSeparator();
    auto* settings = m_menu->addAction(qtTrId("设置…"));
    settings->setProperty("trayIcon", QStringLiteral("settings"));
    connect(settings, &QAction::triggered, this,
            &TrayController::settingsRequested);
    m_menu->addSeparator();
    auto* quit = m_menu->addAction(qtTrId("退出 JanusPic"));
    quit->setProperty("trayIcon", QStringLiteral("power"));
    connect(quit, &QAction::triggered, this, &TrayController::quitRequested);
    connect(m_menu, &QMenu::aboutToShow, this, &TrayController::refreshMenuChrome);
    m_tray->setContextMenu(m_menu);
    // 首次驻留通知点开 → 托盘设置(系统通知带不了按钮,点通知本身就是「托盘设置」)。
    connect(m_tray, &QSystemTrayIcon::messageClicked, this,
            &TrayController::settingsRequested);

    connect(m_tray, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason r) { onActivated(r); });
}

TrayFlyoutPanel* TrayController::ensureFlyout() {
    if (m_flyout) return m_flyout;
    // 左键 flyout 按需懒建，不在主程序启动热路径提前构建顶层弹窗与 SVG/QSS。
    m_flyout = new TrayFlyoutPanel();
    connect(m_flyout, &TrayFlyoutPanel::openImageRequested, this,
            &TrayController::openImageRequested);
    connect(m_flyout, &TrayFlyoutPanel::screenshotRequested, this,
            &TrayController::screenshotRequested);
    connect(m_flyout, &TrayFlyoutPanel::screenshotLibraryRequested, this,
            &TrayController::screenshotLibraryRequested);
    connect(m_flyout, &TrayFlyoutPanel::clipboardOpenRequested, this,
            &TrayController::clipboardOpenRequested);
    connect(m_flyout, &TrayFlyoutPanel::clipboardAnnotateRequested, this,
            &TrayController::clipboardAnnotateRequested);
    connect(m_flyout, &TrayFlyoutPanel::clipboardSaveAsRequested, this,
            &TrayController::clipboardSaveAsRequested);
    connect(m_flyout, &TrayFlyoutPanel::recentActivated, this,
            &TrayController::recentActivated);
    connect(m_flyout, &TrayFlyoutPanel::settingsRequested, this,
            &TrayController::settingsRequested);
    connect(m_flyout, &TrayFlyoutPanel::quitRequested, this,
            &TrayController::quitRequested);
    return m_flyout;
}

TrayController::~TrayController() {
    delete m_flyout;   // 无父顶层窗,显式释放
    delete m_menu;     // setContextMenu 不接管所有权
}

bool TrayController::isAvailable() const { return m_probe(); }

void TrayController::setShortcutProvider(ShortcutProvider provider) {
    m_shortcuts = std::move(provider);
    if (m_menu && m_menu->isVisible()) refreshMenuChrome();
}

void TrayController::refreshMenuChrome() {
    const janus::plugin::ThemeMode mode = janus::plugin::themeMode();
    const QColor ink = janus::uikit::tokenColor(janus::plugin::ThemeToken::TextMuted, mode);
    for (QAction* a : m_menu->actions()) {
        const QString icon = a->property("trayIcon").toString();
        if (!icon.isEmpty()) a->setIcon(IconRepository::icon(icon, ink, 16));
    }
    // 菜单项「\t」后的文字落在快捷键列;只显示,不在托盘菜单上注册快捷键。
    const QString keys = m_shortcuts ? m_shortcuts(QLatin1String(kScreenshotCommand)) : QString();
    m_screenshotAct->setText(keys.isEmpty() ? qtTrId("截图")
                                            : qtTrId("截图") + QLatin1Char('\t') + keys);
}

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
        if (m_flyout && m_flyout->isVisible()) {          // offscreen/未自关:显式收
            m_flyout->dismiss();
            return;
        }
        if (m_flyout && m_flyout->consumeTrayToggleLatch())   // 点托盘刚把它关了:toggle-off
            return;
        popupFlyout();
        return;
    case QSystemTrayIcon::DoubleClick:
        if (m_flyout) m_flyout->dismiss();
        emit openMainRequested();
        return;
    case QSystemTrayIcon::Context:
        // 复核修正(片3低1):右键也会先把 flyout 点隐并置 latch(hideEvent
        // 分不出键别)——消费丢弃,否则 2s 内下一次左键被误吞。菜单本身由
        // QSystemTrayIcon 原生接管。
        if (m_flyout) m_flyout->consumeTrayToggleLatch();
        return;
    default:
        return;
    }
}

void TrayController::popupFlyout() {
    if (waylandTrayFallbackNeeded(m_tray)) { emit openMainRequested(); return; }
    TrayFlyoutPanel* flyout = ensureFlyout();
    flyout->setStatusLine(statusText());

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
    flyout->setRecents(items);

    // 剪贴板 formats 轻探(hasImage 只查格式列表,零像素读取,设计 T4);
    // 设置关则连探测都不做。
    bool clipImage = false;
    if (m_config && m_config->get(QLatin1String(kClipboardCardKey), true).toBool()
        && (!QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive) || QGuiApplication::focusWindow())) {
        const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
        clipImage = mime && mime->hasImage();
    }
    flyout->setClipboardAvailable(clipImage);

    flyout->popupAt(m_tray->geometry());
}

void TrayController::rebuildPinMenu() {
    if (!m_pinMenu) return;
    m_pinMenu->clear();

    auto* pinClipAct = m_pinMenu->addAction(qtTrId("剪贴板贴图") + QStringLiteral("\tF3"));
    connect(pinClipAct, &QAction::triggered, this, &TrayController::pinClipboardRequested);

    const int activePins = PinWindowManager::instance().pinCount();
    const int clickThroughPins = PinWindowManager::instance().clickThroughPinCount();

    m_pinMenu->addSeparator();
    const QString unlockLabel = clickThroughPins > 0
        ? qtTrId("解除全部穿透（%1）").arg(clickThroughPins)
        : qtTrId("解除全部穿透");
    auto* unlockAct = m_pinMenu->addAction(unlockLabel + QStringLiteral("\tCtrl+Alt+Shift+P"));
    unlockAct->setEnabled(clickThroughPins > 0);
    connect(unlockAct, &QAction::triggered, this, &TrayController::unlockAllPinsRequested);

    auto* closeAllAct = m_pinMenu->addAction(
        activePins > 0
            ? qtTrId("关闭全部贴图（%1）").arg(activePins)
            : qtTrId("关闭全部贴图"));
    closeAllAct->setEnabled(activePins > 0);
    connect(closeAllAct, &QAction::triggered, this, &TrayController::closeAllPinsRequested);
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

namespace {
bool defaultTraySupported() {
    const auto adapter = platform::resolveShellService<janus::spi::ITrayHostAdapter>(
        &UiShellRegistry::trayHostAdapter, &UiShellRegistry::setTrayHostAdapter,
        &platform::createDefaultTrayHostAdapter);
    return adapter ? adapter->isTraySupported() : QSystemTrayIcon::isSystemTrayAvailable();
}
bool waylandTrayFallbackNeeded(const QSystemTrayIcon* tray) {
    const auto trayAdapter = platform::resolveShellService<janus::spi::ITrayHostAdapter>(
        &UiShellRegistry::trayHostAdapter, &UiShellRegistry::setTrayHostAdapter,
        &platform::createDefaultTrayHostAdapter);
    return trayAdapter && !trayAdapter->supportsAnchoredFlyout()
        && (!tray || tray->geometry().isNull() || tray->geometry().isEmpty());
}
}  // namespace

}  // namespace janus::ui
