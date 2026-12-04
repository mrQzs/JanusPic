#import <AppKit/AppKit.h>

#include "MacHandleSupport.h"
#include "UiShellBackend.h"
#include "janus/base/ConfigStore.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QWindow>
#include <QtGlobal>

namespace janus::ui::platform {
namespace {

QWindow* findTopLevelQWindow(const janus::spi::NativeWindowHandle& handle,
                             NSWindow* targetNsWin) {
    if (!QGuiApplication::instance()) {
        return nullptr;
    }
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        if (!w || !w->handle()) {
            continue;
        }
        if (handle.handle != 0 && w->winId() == static_cast<WId>(handle.handle)) {
            return w;
        }
        if (targetNsWin) {
            const auto candidate = janus::spi::NativeWindowHandle{
                janus::spi::NativeWindowHandle::Kind::MacOsNSWindow,
                static_cast<uint64_t>(w->winId())};
            if (nsWindowFromHandle(candidate) == targetNsWin) {
                return w;
            }
        }
    }
    return nullptr;
}

bool readFusionEnabled() {
    if (qEnvironmentVariableIsSet("JANUS_MAC_NATIVE_TITLEBAR_FUSION")) {
        return qEnvironmentVariableIntValue("JANUS_MAC_NATIVE_TITLEBAR_FUSION") != 0;
    }
    if (!QCoreApplication::instance()) {
        return true;
    }
    janus::base::ConfigStore cfg(QStringLiteral("JanusPic"), QStringLiteral("JanusPic"));
    return cfg.get(QStringLiteral("ui/macos/nativeTitleBarFusion"), true).toBool();
}

class MacWindowChromeBridge final : public janus::spi::IWindowChromeBridge {
public:
    bool usesCustomFramelessChrome() const noexcept override {
        return readFusionEnabled();
    }

    bool usesNativeTrafficLights() const noexcept override {
        return readFusionEnabled();
    }

    bool applyFramelessChrome(const janus::spi::NativeWindowHandle& window,
                              bool darkTheme) override {
        if (!readFusionEnabled()) {
            return false;
        }
        NSWindow* nswin = nsWindowFromHandle(window);
        if (!nswin) {
            return false;
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        if (QWindow* qwin = findTopLevelQWindow(window, nswin)) {
            const Qt::WindowFlags desired = qwin->flags()
                | Qt::ExpandedClientAreaHint
                | Qt::NoTitleBarBackgroundHint;
            if (qwin->flags() != desired) {
                qwin->setFlags(desired);
            }
        }
#endif
        @autoreleasepool {
            NSWindowStyleMask mask = [nswin styleMask];
            mask |= NSWindowStyleMaskFullSizeContentView;
            [nswin setStyleMask:mask];
            [nswin setTitlebarAppearsTransparent:YES];
            [nswin setTitleVisibility:NSWindowTitleHidden];
            [nswin setMovableByWindowBackground:NO];
            NSAppearanceName appearanceName = darkTheme
                ? NSAppearanceNameDarkAqua
                : NSAppearanceNameAqua;
            [nswin setAppearance:[NSAppearance appearanceNamed:appearanceName]];
        }
        return true;
    }

    bool beginSystemMove(const janus::spi::NativeWindowHandle& window) override {
        NSWindow* nswin = nsWindowFromHandle(window);
        if (!nswin) {
            return false;
        }
        @autoreleasepool {
            NSEvent* event = [NSApp currentEvent];
            if (!event) return false;
            [nswin performWindowDragWithEvent:event];
            return true;
        }
    }

    bool beginSystemResize(const janus::spi::NativeWindowHandle& /*window*/,
                           uint32_t /*edgeMask*/) override {
        return false;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IWindowChromeBridge> createDefaultWindowChromeBridge() {
    return std::make_shared<MacWindowChromeBridge>();
}

}  // namespace janus::ui::platform
