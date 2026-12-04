#import <AppKit/AppKit.h>

#include "MacHandleSupport.h"
#include "UiShellBackend.h"

namespace janus::ui::platform {
namespace {

class MacTrayHostAdapter final : public janus::spi::ITrayHostAdapter {
public:
    bool isTraySupported() const noexcept override { return true; }
    bool supportsAnchoredFlyout() const noexcept override { return true; }

    bool preparePopupActivation(const janus::spi::NativeWindowHandle& popupWindow) override {
        if (!isCocoaPlatformActive()) {
            return true;
        }
        @autoreleasepool {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
            if (NSWindow* win = nsWindowFromHandle(popupWindow)) {
                [win makeKeyAndOrderFront:nil];
            }
        }
        return true;
    }
};

}  // namespace

void setMacActivationPolicyAccessory(bool accessory) {
    if (!isCocoaPlatformActive()) {
        return;
    }
    @autoreleasepool {
        [NSApp setActivationPolicy:(accessory
            ? NSApplicationActivationPolicyAccessory
            : NSApplicationActivationPolicyRegular)];
    }
}

std::shared_ptr<janus::spi::ITrayHostAdapter> createDefaultTrayHostAdapter() {
    return std::make_shared<MacTrayHostAdapter>();
}

}  // namespace janus::ui::platform
