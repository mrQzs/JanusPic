#import <AppKit/AppKit.h>

#include "MacHandleSupport.h"
#include "UiShellBackend.h"
#include "janus/base/ConfigStore.h"

#include <QApplication>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QWidget>
#include <QWindow>
#include <QtGlobal>

#include <cmath>

namespace janus::ui::platform {
namespace {

// Fused title-bar band height (matches m_macTitleBar in MainWindowMenus.cpp).
constexpr CGFloat kFusedTitleBarHeight = 38.0;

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

QWidget* topLevelWidgetFor(QWindow* qwin) {
    if (!qwin || !QApplication::instance()) {
        return nullptr;
    }
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (w && w->windowHandle() == qwin) {
            return w;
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

// Vertically center the traffic lights inside the fused title-bar band. AppKit
// pins the buttons to the top-left on resize, so a one-shot offset survives
// later window resizes.
void centerTrafficLights(NSWindow* nswin) {
    const NSWindowButton buttons[] = {
        NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton};
    for (NSWindowButton kind : buttons) {
        NSButton* btn = [nswin standardWindowButton:kind];
        if (!btn || btn.hidden) continue;
        NSView* superView = btn.superview;
        if (!superView) continue;
        const CGFloat superH = superView.bounds.size.height;
        CGRect f = btn.frame;
        const CGFloat targetCenterY = superH - kFusedTitleBarHeight * 0.5;
        const CGFloat newY = targetCenterY - f.size.height * 0.5;
        if (std::abs(f.origin.y - newY) > 0.5) {
            f.origin.y = newY;
            btn.frame = f;
        }
    }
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
                QWidget* widget = topLevelWidgetFor(qwin);
                if (widget && !widget->isVisible()) {
                    // Widget-level mutation keeps QWidget's cached windowFlags in
                    // sync with QWindow (raw QWindow::setFlags desyncs them and a
                    // later QWidget flag change would wipe the hints). Safe only
                    // before show: setWindowFlags on a visible widget hides it.
                    widget->setWindowFlags(desired);
                    nswin = nsWindowFromHandle(
                        janus::spi::NativeWindowHandle{
                            janus::spi::NativeWindowHandle::Kind::MacOsNSWindow,
                            static_cast<uint64_t>(widget->winId())});
                    if (!nswin) {
                        return false;
                    }
                } else if (!widget) {
                    qwin->setFlags(desired);
                }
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
            centerTrafficLights(nswin);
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
            switch (event.type) {
            case NSEventTypeLeftMouseDown:
            case NSEventTypeLeftMouseDragged:
                [nswin performWindowDragWithEvent:event];
                return true;
            default:
                // Synthetic Qt Test events / timer-driven calls have no matching
                // NSEvent; let the caller fall back to coordinate-delta dragging.
                return false;
            }
        }
    }

    bool performWindowZoom(const janus::spi::NativeWindowHandle& window) override {
        NSWindow* nswin = nsWindowFromHandle(window);
        if (!nswin) {
            return false;
        }
        @autoreleasepool {
            [nswin performZoom:nil];
        }
        return true;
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
