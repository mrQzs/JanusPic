#include "CorePlatformBackend.h"

#include <QString>

#include <AppKit/AppKit.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>

namespace janus::core::platform {
namespace {

class MacMonitorColorProfileProvider final : public janus::spi::IMonitorColorProfileProvider {
public:
    janus::spi::MonitorIccResult queryProfile(std::string_view screenId) const override {
        janus::spi::MonitorQuery q;
        q.screenId = screenId;
        return queryProfileForScreen(q);
    }

    janus::spi::MonitorIccResult queryProfileForScreen(const janus::spi::MonitorQuery& q) const override {
        janus::spi::MonitorIccResult result;
        const QString screenName = QString::fromUtf8(q.screenId.data(), qsizetype(q.screenId.size())).trimmed();
        const QString tokenName = QString::fromUtf8(q.platformToken.data(), qsizetype(q.platformToken.size())).trimmed();
        result.screenId = screenName.toUtf8().toStdString();

        CGDirectDisplayID displayId = static_cast<CGDirectDisplayID>(q.nativeDisplayHandle);
        if (displayId == 0 && (!screenName.isEmpty() || !tokenName.isEmpty())) {
            @autoreleasepool {
                const QString lookup = !screenName.isEmpty() ? screenName : tokenName;
                for (NSScreen* ns in [NSScreen screens]) {
                    NSString* locName = ns.localizedName;
                    if (locName && QString::fromUtf8([locName UTF8String]) == lookup) {
                        NSNumber* num = ns.deviceDescription[@"NSScreenNumber"];
                        if (num) {
                            displayId = static_cast<CGDirectDisplayID>([num unsignedIntValue]);
                            break;
                        }
                    }
                }
            }
        }
        if (displayId == 0)
            return result;

        CGColorSpaceRef cs = CGDisplayCopyColorSpace(displayId);
        if (!cs)
            return result;

        if (CFStringRef csName = CGColorSpaceCopyName(cs)) {
            result.description = QString::fromCFString(csName).trimmed().toUtf8().toStdString();
            CFRelease(csName);
        }

        if (CFDataRef iccData = CGColorSpaceCopyICCData(cs)) {
            constexpr CFIndex kMaxIccBytes = 16 * 1024 * 1024;
            const CFIndex len = CFDataGetLength(iccData);
            if (len > 0 && len <= kMaxIccBytes) {
                const UInt8* ptr = CFDataGetBytePtr(iccData);
                if (ptr) {
                    result.iccBytes.assign(ptr, ptr + len);
                    result.customIcc = true;
                }
            }
            CFRelease(iccData);
        }

        CFRelease(cs);
        return result;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IMonitorColorProfileProvider> createDefaultMonitorColorProfileProvider() {
    return std::make_shared<MacMonitorColorProfileProvider>();
}

}  // namespace janus::core::platform
