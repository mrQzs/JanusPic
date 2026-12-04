#include "janus/ui/ApplicationTray.h"
#include "janus/ui/MainWindow.h"
#include "TrayController.h"
#include "TrayLifecycleCoordinator.h"
#include "UiShellBackend.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/GlobalHotkeyManager.h"
#include "janus/base/Logger.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/CommandRegistry.h"

#include <QApplication>
#include <QPointer>

namespace janus::ui {
namespace {
constexpr int kHotkeyToggleId = 0x4A50;  // 'JP', application range < 0xC000
}

class ApplicationTray::Private final {
public:
    Private(MainWindow& mainWindow, janus::core::ICoreContext& coreContext)
        : window(&mainWindow), context(coreContext), config(context.config()),
          recents(config), tray(config, &recents) {}

    bool setting(const char* key, bool fallback) const {
        return config ? config->get(QString::fromLatin1(key), fallback).toBool()
                      : fallback;
    }

    QPointer<MainWindow> window;
    janus::core::ICoreContext& context;
    janus::base::IConfigStore* config;
    janus::core::RecentFiles recents;
    TrayController tray;
    janus::base::GlobalHotkeyManager hotkeys;
};

ApplicationTray::ApplicationTray(MainWindow& window,
                                 janus::core::ICoreContext& context,
                                 QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(window, context)) {
    window.setTrayAvailabilityProbe([this] { return isAvailable(); });

    // Every tray action restores the window and its work budget first; quitting
    // deliberately goes straight to requestQuit without flashing the window.
    connect(&d->tray, &TrayController::openMainRequested, this, [this] {
        if (d->window) d->window->leaveResidencyAndShow();
    });
    connect(&d->tray, &TrayController::openImageRequested, this, [this] {
        if (!d->window) return;
        d->window->leaveResidencyAndShow();
        d->window->onActionOpen();
    });
    connect(&d->tray, &TrayController::screenshotRequested, this, [this] {
        if (!d->window) return;
        // Capture must observe a visible owner so its restoration is visible.
        d->window->leaveResidencyAndShow();
        if (d->context.commands())
            d->context.commands()->trigger(
                QStringLiteral("com.janus.screenshot.capture-region"));
    });
    connect(&d->tray, &TrayController::clipboardOpenRequested, this, [this] {
        if (!d->window) return;
        d->window->leaveResidencyAndShow();
        d->window->onPasteClipboard();
    });
    // B11-03 剪贴板卡「标注 / 另存为…」:主窗口把剪贴板位图打开后再接着做。
    connect(&d->tray, &TrayController::clipboardAnnotateRequested, this, [this] {
        if (!d->window) return;
        d->window->leaveResidencyAndShow();
        d->window->openClipboardImageThen(QStringLiteral("annotate"));
    });
    connect(&d->tray, &TrayController::clipboardSaveAsRequested, this, [this] {
        if (!d->window) return;
        d->window->leaveResidencyAndShow();
        d->window->openClipboardImageThen(QStringLiteral("saveAs"));
    });
    d->tray.setShortcutProvider([this](const QString& commandId) {
        return d->window ? d->window->commandShortcutText(commandId) : QString();
    });
    connect(&d->tray, &TrayController::recentActivated, this,
            [this](const QString& path) {
        if (!d->window) return;
        d->window->leaveResidencyAndShow();
        d->window->openImage(path);
    });
    connect(&d->tray, &TrayController::settingsRequested, this, [this] {
        if (!d->window) return;
        d->window->leaveResidencyAndShow();
        d->window->openSettingsPage(qtTrId("托盘与后台"));
    });
    connect(&d->tray, &TrayController::quitRequested, this, [this] {
        if (d->window) d->window->requestQuit();
    });
    connect(&window, &MainWindow::residencyChanged, this, [this](bool resident) {
        const QPointer<ApplicationTray> guard(this);
        if (resident) emit residencyEntered();
        if (!guard) return;
        d->tray.setResident(resident);
        if (!d->setting("ui/tray/alwaysShowIcon", true))
            d->tray.setIconVisible(resident);
        if (resident) d->tray.showFirstResidencyBalloonOnce();
        platform::setMacActivationPolicyAccessory(resident && d->setting("ui/tray/closeToTray", false));
    });
    connect(&window, &MainWindow::trayConfigChanged,
            this, &ApplicationTray::applyConfig);
    connect(&d->hotkeys, &janus::base::GlobalHotkeyManager::hotkeyPressed,
            this, [this](int id) {
        if (id == kHotkeyToggleId && d->window)
            d->window->toggleMainWindowVisibility();
    });
    applyConfig();
}

ApplicationTray::~ApplicationTray() {
    // MainWindow may outlive this integration; leave no callback into it.
    if (d->window) d->window->setTrayAvailabilityProbe({});
}

bool ApplicationTray::isAvailable() const {
    return d->tray.isAvailable();
}

void ApplicationTray::applyConfig() {
    const bool closeToTray = d->setting("ui/tray/closeToTray", false);
    const bool alwaysShow = d->setting("ui/tray/alwaysShowIcon", true);
    const bool hotkeyOn = d->setting("ui/tray/hotkeyEnabled", false);
    QApplication::setQuitOnLastWindowClosed(
        !TrayLifecycleCoordinator::effectiveResidencyCapable(
            closeToTray, isAvailable()));
    const bool resident = d->window && d->window->isResident();
    d->tray.setIconVisible(alwaysShow || resident);
    platform::setMacActivationPolicyAccessory(resident && closeToTray);
    d->hotkeys.unregisterHotkey(kHotkeyToggleId);
    if (hotkeyOn) {
        const bool ok = d->hotkeys.registerHotkey(
            kHotkeyToggleId, 'J', janus::base::GlobalHotkeyManager::Control
                                     | janus::base::GlobalHotkeyManager::Alt);
        if (!ok && d->context.logger())
            d->context.logger()->warn(
                "janus.app", QStringLiteral("global hotkey Ctrl+Alt+J denied "
                                            "(in use); tray toggle disabled"));
    }
}

}  // namespace janus::ui
