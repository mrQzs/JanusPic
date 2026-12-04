#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "MacHandleSupport.h"
#include "UiShellBackend.h"

#include <QFileInfo>
#include <QString>

namespace janus::ui::platform {
namespace {

class MacShareService final : public janus::spi::IShareService {
public:
    bool isSupported() const noexcept override {
        return true;
    }

    Status shareFiles(const janus::spi::NativeWindowHandle& owner,
                      const std::vector<std::string>& filePaths,
                      int32_t& outNativeError,
                      std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();

        if (filePaths.empty()) {
            outDetail = "missing";
            return Status::FileMissing;
        }
        QStringList validPaths;
        for (const std::string& fp : filePaths) {
            const QFileInfo fi(QString::fromUtf8(fp.data(), qsizetype(fp.size())));
            if (!fi.isFile()) {
                outDetail = "missing";
                return Status::FileMissing;
            }
            validPaths.append(fi.absoluteFilePath());
        }

        NSView* view = nsViewFromHandle(owner);
        if (!view) {
            outDetail = isCocoaPlatformActive() ? "invalid_owner" : "offscreen";
            return Status::InvalidOwner;
        }

        @autoreleasepool {
            NSMutableArray* items = [NSMutableArray arrayWithCapacity:NSUInteger(validPaths.size())];
            for (const QString& p : validPaths) {
                NSURL* url = [NSURL fileURLWithPath:p.toNSString()];
                if (url) [items addObject:url];
            }
            if ([items count] == 0) {
                outDetail = "missing";
                return Status::FileMissing;
            }
            NSSharingServicePicker* picker = [[NSSharingServicePicker alloc] initWithItems:items];
            [picker showRelativeToRect:[view bounds]
                                ofView:view
                         preferredEdge:NSRectEdgeMinY];
            [picker release];
        }
        return Status::Ok;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IShareService> createDefaultShareService() {
    return std::make_shared<MacShareService>();
}

}  // namespace janus::ui::platform
