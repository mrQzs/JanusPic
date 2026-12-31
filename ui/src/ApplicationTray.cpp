#include "janus/ui/ApplicationTray.h"
#include "janus/ui/MainWindow.h"
#include "ScreenshotHotkeyUtils.h"
#include "TrayController.h"
#include "TrayLifecycleCoordinator.h"
#include "UiShellBackend.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/GlobalHotkeyManager.h"
#include "janus/base/Logger.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/uikit/PinWindowManager.h"

#include <QApplication>
#include <QPointer>

namespace janus::ui {
namespace {
constexpr int kHotkeyToggleId     = 0x4A50;  // 'JP', application range < 0xC000
constexpr int kHotkeyScreenshotId = 0x4A51;  // 'JQ', zero-flash global capture hotkey
constexpr int kHotkeyUnlockPinsId = 0x4A52;  // 'JR', Ctrl+Alt+Shift+P click-through recovery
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

    void triggerInstantScreenshot() {
        if (!window) return;
        if (context.commands()
            && context.commands()->trigger(
                   QStringLiteral("com.janus.screenshot.capture-region-instant"))) {
            return;
        }
        window->leaveResidencyAndShow();
        if (context.commands()) {
            context.commands()->trigger(
                QStringLiteral("com.janus.screenshot.capture-region"));
        }
    }

    void publishScreenshotHotkeyStatus() const {
        auto* bus = context.eventBus();
        if (!bus) return;
        QVariantMap payload;
        payload.insert(QStringLiteral("enabled"), lastShotHotkeyEnabled);
        payload.insert(QStringLiteral("ok"), lastShotHotkeyOk);
        payload.insert(QStringLiteral("portableText"), lastShotHotkeyPortable);
        payload.insert(QStringLiteral("nativeText"), lastShotHotkeyNative);
        bus->publish(QStringLiteral("screenshot.hotkeyStatus"), payload);
    }

    QPointer<MainWindow> window;
    janus::core::ICoreContext& context;
    janus::base::IConfigStore* config;
    janus::core::RecentFiles recents;
    TrayController tray;
    janus::base::GlobalHotkeyManager hotkeys;
    janus::plugin::IEventBus::SubscriptionId suspendSub = 0;
    janus::plugin::IEventBus::SubscriptionId querySub   = 0;
    bool    shotHotkeySuspended    = false;
    bool    lastShotHotkeyEnabled  = true;
    bool    lastShotHotkeyOk       = true;
    QString lastShotHotkeyPortable = QStringLiteral("Ctrl+Shift+S");
    QString lastShotHotkeyNative   = QStringLiteral("Ctrl+Shift+S");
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
        d->triggerInstantScreenshot();
    });
    connect(&d->tray, &TrayController::screenshotLibraryRequested, this, [this] {
        if (!d->window) return;
        d->window->leaveResidencyAndShow();
        d->window->onScreenshotLibrary();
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
    connect(&d->tray, &TrayController::pinClipboardRequested, this, [this] {
        janus::uikit::PinWindowManager::instance().pinFromClipboard(d->config);
    });
    connect(&d->tray, &TrayController::unlockAllPinsRequested, this, [] {
        janus::uikit::PinWindowManager::instance().unlockAllClickThrough();
    });
    connect(&d->tray, &TrayController::closeAllPinsRequested, this, [] {
        janus::uikit::PinWindowManager::instance().closeAllPins();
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
        else if (id == kHotkeyScreenshotId)
            d->triggerInstantScreenshot();
        else if (id == kHotkeyUnlockPinsId)
            janus::uikit::PinWindowManager::instance().unlockAllClickThrough();
    });
    if (auto* bus = context.eventBus()) {
        QPointer<ApplicationTray> self(this);
        d->suspendSub = bus->subscribe(
            QStringLiteral("screenshot.hotkeySuspend"),
            [self](const QVariantMap& payload) {
                if (!self) return;
                const bool suspended = payload.value(QStringLiteral("suspended")).toBool();
                if (self->d->shotHotkeySuspended == suspended) return;
                self->d->shotHotkeySuspended = suspended;
                if (suspended) {
                    self->d->hotkeys.unregisterHotkey(kHotkeyScreenshotId);
                } else {
                    self->applyConfig();
                }
            });
        d->querySub = bus->subscribe(
            QStringLiteral("screenshot.hotkeyQueryStatus"),
            [self](const QVariantMap&) {
                if (!self) return;
                self->d->publishScreenshotHotkeyStatus();
            });
    }
    applyConfig();
}

ApplicationTray::~ApplicationTray() {
    if (auto* bus = d->context.eventBus()) {
        if (d->suspendSub != 0) bus->unsubscribe(d->suspendSub);
        if (d->querySub != 0)   bus->unsubscribe(d->querySub);
    }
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

    const bool shotHotkeyOn = d->setting("screenshot/globalHotkeyEnabled", true);
    const ScreenshotHotkeySpec spec = resolveConfiguredScreenshotHotkey(d->config);
    d->hotkeys.unregisterHotkey(kHotkeyScreenshotId);
    d->lastShotHotkeyEnabled  = shotHotkeyOn;
    d->lastShotHotkeyPortable = spec.portableText;
    d->lastShotHotkeyNative   = spec.nativeText;
    if (shotHotkeyOn && !d->shotHotkeySuspended) {
        const bool ok = d->hotkeys.registerHotkey(kHotkeyScreenshotId, spec.vk, spec.modifiers);
        d->lastShotHotkeyOk = ok;
        if (!ok && d->context.logger()) {
            d->context.logger()->warn(
                "janus.app",
                QStringLiteral("global screenshot hotkey %1 denied (in use)")
                    .arg(spec.portableText));
        }
    } else {
        d->lastShotHotkeyOk = true;
    }
    d->publishScreenshotHotkeyStatus();

    // F-C6 / FM-07: Always-armed global recovery shortcut Ctrl+Alt+Shift+P unlocks click-through pins.
    d->hotkeys.unregisterHotkey(kHotkeyUnlockPinsId);
    d->hotkeys.registerHotkey(
        kHotkeyUnlockPinsId,
        'P',
        janus::base::GlobalHotkeyManager::Control
            | janus::base::GlobalHotkeyManager::Alt
            | janus::base::GlobalHotkeyManager::Shift);
}

}  // namespace janus::ui
