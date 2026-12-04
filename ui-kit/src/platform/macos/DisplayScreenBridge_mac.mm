#include "UiKitPlatformBackend.h"

#include <QGuiApplication>
#include <QRect>
#include <QScreen>
#include <QString>

#include <AppKit/AppKit.h>
#include <CoreGraphics/CoreGraphics.h>

namespace janus::uikit::platform {

void populateScreenPlatformDescriptor(const QScreen* screen,
                                      janus::core::DisplayScreenDescriptor& outDesc) {
    if (!screen) return;
    const QByteArray utf8 = screen->name().toUtf8();
    outDesc.platformToken = utf8;

    if (QGuiApplication::platformName() != QLatin1String("cocoa"))
        return;

    CGDirectDisplayID resolvedId = 0;
    @autoreleasepool {
        const QString targetName = screen->name();
        for (NSScreen* ns in [NSScreen screens]) {
            NSString* locName = ns.localizedName;
            if (locName && QString::fromUtf8([locName UTF8String]) == targetName) {
                NSNumber* num = ns.deviceDescription[@"NSScreenNumber"];
                if (num) {
                    resolvedId = static_cast<CGDirectDisplayID>([num unsignedIntValue]);
                    break;
                }
            }
        }
        if (resolvedId == 0) {
            const QRect geom = screen->geometry();
            if (!geom.isEmpty()) {
                CGDirectDisplayID hits[4] = {};
                uint32_t count = 0;
                const CGPoint center = CGPointMake(geom.x() + geom.width() * 0.5,
                                                   geom.y() + geom.height() * 0.5);
                if (CGGetDisplaysWithPoint(center, 4, hits, &count) == kCGErrorSuccess && count > 0) {
                    resolvedId = hits[0];
                } else {
                    const CGRect rect = CGRectMake(geom.x(), geom.y(), geom.width(), geom.height());
                    if (CGGetDisplaysWithRect(rect, 4, hits, &count) == kCGErrorSuccess && count > 0)
                        resolvedId = hits[0];
                }
            }
        }
    }
    if (resolvedId != 0)
        outDesc.nativeDisplayHandle = static_cast<quintptr>(resolvedId);
}

}  // namespace janus::uikit::platform
