#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "MacHandleSupport.h"
#include "UiShellBackend.h"

#include <QDesktopServices>
#include <QFileInfo>
#include <QString>
#include <QUrl>

namespace janus::ui::platform {
namespace {

class MacHostShellService final : public janus::spi::IHostShellService {
public:
    janus::spi::ShellActionResult revealInFileManager(std::string_view filePath) override {
        janus::spi::ShellActionResult out;
        const QFileInfo fi(QString::fromUtf8(filePath.data(), qsizetype(filePath.size())));
        if (!fi.isFile()) {
            out.detail = "missing";
            return out;
        }
        if (!isCocoaPlatformActive()) {
            out.detail = "offscreen";
            return out;
        }
        @autoreleasepool {
            NSURL* url = [NSURL fileURLWithPath:fi.absoluteFilePath().toNSString()];
            if (!url) {
                out.detail = "invalid_url";
                return out;
            }
            [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[ url ]];
            out.ok = true;
        }
        return out;
    }

    janus::spi::ShellActionResult showOpenWithDialog(const janus::spi::NativeWindowHandle& owner,
                                                     std::string_view filePath) override {
        janus::spi::ShellActionResult out;
        const QFileInfo fi(QString::fromUtf8(filePath.data(), qsizetype(filePath.size())));
        if (!fi.isFile()) {
            out.detail = "missing";
            return out;
        }
        if (!isCocoaPlatformActive()) {
            out.detail = "offscreen";
            return out;
        }
        @autoreleasepool {
            NSURL* fileUrl = [NSURL fileURLWithPath:fi.absoluteFilePath().toNSString()];
            if (!fileUrl) {
                out.detail = "invalid_url";
                return out;
            }
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            [panel setCanChooseFiles:YES];
            [panel setCanChooseDirectories:NO];
            [panel setAllowsMultipleSelection:NO];
            [panel setDirectoryURL:[NSURL fileURLWithPath:@"/Applications"]];
            (void)owner;
            const NSModalResponse resp = [panel runModal];
            if (resp == NSModalResponseOK && [panel URL]) {
                NSWorkspaceOpenConfiguration* cfg = [NSWorkspaceOpenConfiguration configuration];
                [[NSWorkspace sharedWorkspace] openURLs:@[ fileUrl ]
                                   withApplicationAtURL:[panel URL]
                                          configuration:cfg
                                      completionHandler:nil];
                out.ok = true;
            } else {
                out.detail = "cancelled";
            }
        }
        return out;
    }

    bool openDefaultAppsSettings(std::string_view fallbackUri) override {
        if (!isCocoaPlatformActive()) {
            return false;
        }
        if (!fallbackUri.empty()) {
            return openExternalUri(fallbackUri);
        }
        return openExternalUri("x-apple.systempreferences:com.apple.preference.security");
    }

    bool openExternalUri(std::string_view uri) override {
        const QString quri = QString::fromUtf8(uri.data(), qsizetype(uri.size())).trimmed();
        if (quri.isEmpty()) return false;
        if (!isCocoaPlatformActive()) {
            return false;
        }
        @autoreleasepool {
            NSURL* nsUrl = [NSURL URLWithString:quri.toNSString()];
            if (nsUrl && [[NSWorkspace sharedWorkspace] openURL:nsUrl]) {
                return true;
            }
        }
        return QDesktopServices::openUrl(QUrl::fromUserInput(quri));
    }

    bool isInstallerManaged(std::string_view appDirUtf8) const override {
        const QString dir = QString::fromUtf8(appDirUtf8.data(), qsizetype(appDirUtf8.size()));
        return dir.contains(QStringLiteral("/Applications/")) && dir.contains(QStringLiteral(".app/"));
    }
};

}  // namespace

std::shared_ptr<janus::spi::IHostShellService> createDefaultHostShellService() {
    return std::make_shared<MacHostShellService>();
}

}  // namespace janus::ui::platform
