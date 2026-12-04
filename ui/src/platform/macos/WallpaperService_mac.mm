#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "MacHandleSupport.h"
#include "UiShellBackend.h"

#include <QFileInfo>
#include <QString>

namespace janus::ui::platform {
namespace {

class MacWallpaperService final : public janus::spi::IWallpaperService {
public:
    Status setDesktopWallpaper(std::string_view imagePath,
                               FitStyle fit,
                               int32_t& outNativeError,
                               std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();

        const QString qpath = QString::fromUtf8(imagePath.data(), qsizetype(imagePath.size()));
        const QFileInfo fi(qpath);
        if (qpath.isEmpty() || !fi.isFile()) {
            outDetail = "missing";
            return Status::FileMissing;
        }
        if (!isCocoaPlatformActive()) {
            outDetail = "offscreen";
            return Status::SystemRejected;
        }

        @autoreleasepool {
            NSScreen* screen = [NSScreen mainScreen];
            if (!screen) {
                NSArray<NSScreen*>* screens = [NSScreen screens];
                if ([screens count] > 0) screen = [screens firstObject];
            }
            if (!screen) {
                outDetail = "no_screen";
                return Status::SystemRejected;
            }
            NSURL* url = [NSURL fileURLWithPath:fi.absoluteFilePath().toNSString()];
            if (!url) {
                outDetail = "invalid_url";
                return Status::Failed;
            }

            NSImageScaling scaling = NSImageScaleProportionallyUpOrDown;
            BOOL allowClipping = YES;
            switch (fit) {
            case FitStyle::Fit:
                scaling = NSImageScaleProportionallyUpOrDown;
                allowClipping = NO;
                break;
            case FitStyle::Stretch:
                scaling = NSImageScaleAxesIndependently;
                allowClipping = YES;
                break;
            case FitStyle::Center:
            case FitStyle::Tile:
                scaling = NSImageScaleNone;
                allowClipping = NO;
                break;
            case FitStyle::Fill:
            default:
                scaling = NSImageScaleProportionallyUpOrDown;
                allowClipping = YES;
                break;
            }

            NSDictionary* opts = @{
                NSWorkspaceDesktopImageScalingKey : @(scaling),
                NSWorkspaceDesktopImageAllowClippingKey : @(allowClipping),
            };
            NSError* err = nil;
            const BOOL ok = [[NSWorkspace sharedWorkspace]
                setDesktopImageURL:url forScreen:screen options:opts error:&err];
            if (!ok) {
                outNativeError = err ? static_cast<int32_t>([err code]) : -1;
                if (err && [err localizedDescription]) {
                    const QByteArray u = QString::fromNSString([err localizedDescription]).toUtf8();
                    outDetail.assign(u.constData(), size_t(u.size()));
                }
                return Status::SystemRejected;
            }
        }
        return Status::Ok;
    }

    bool supportsLockScreen() const noexcept override {
        return false;
    }

    Status setLockScreenWallpaper(std::string_view /*imagePath*/,
                                  int32_t& outNativeError,
                                  std::string& outDetail) override {
        outNativeError = 0;
        outDetail = "unsupported_on_macos";
        return Status::NotSupported;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IWallpaperService> createDefaultWallpaperService() {
    return std::make_shared<MacWallpaperService>();
}

}  // namespace janus::ui::platform
