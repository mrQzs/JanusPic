#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <CoreServices/CoreServices.h>
#import <Foundation/Foundation.h>

#include "UiShellBackend.h"

#include <QByteArray>
#include <QFileInfo>
#include <QHash>
#include <QString>

namespace janus::ui::platform {
namespace {

QString normalizedExt(std::string_view extension) {
    QString ext = QString::fromUtf8(extension.data(), qsizetype(extension.size())).trimmed().toLower();
    while (ext.startsWith(QLatin1Char('.'))) {
        ext.remove(0, 1);
    }
    return ext;
}

QString utiForExtension(const QString& ext) {
    if (ext.isEmpty()) return {};
    static const QHash<QString, QString> kKnownUti = {
        {QStringLiteral("jpg"),  QStringLiteral("public.jpeg")},
        {QStringLiteral("jpeg"), QStringLiteral("public.jpeg")},
        {QStringLiteral("png"),  QStringLiteral("public.png")},
        {QStringLiteral("gif"),  QStringLiteral("com.compuserve.gif")},
        {QStringLiteral("bmp"),  QStringLiteral("com.microsoft.bmp")},
        {QStringLiteral("webp"), QStringLiteral("org.webmproject.webp")},
        {QStringLiteral("tif"),  QStringLiteral("public.tiff")},
        {QStringLiteral("tiff"), QStringLiteral("public.tiff")},
        {QStringLiteral("heic"), QStringLiteral("public.heic")},
        {QStringLiteral("heif"), QStringLiteral("public.heif")},
        {QStringLiteral("avif"), QStringLiteral("public.avif")},
        {QStringLiteral("jxl"),  QStringLiteral("org.jxl.jxl")},
        {QStringLiteral("svg"),  QStringLiteral("public.svg-image")},
        {QStringLiteral("svgz"), QStringLiteral("public.svg-image")},
        {QStringLiteral("ico"),  QStringLiteral("com.microsoft.ico")},
        {QStringLiteral("exr"),  QStringLiteral("com.ilm.openexr-image")},
        {QStringLiteral("arw"),  QStringLiteral("com.sony.arw-raw-image")},
        {QStringLiteral("cr2"),  QStringLiteral("com.canon.cr2-raw-image")},
        {QStringLiteral("dng"),  QStringLiteral("com.adobe.raw-image")},
        {QStringLiteral("nef"),  QStringLiteral("com.nikon.raw-image")},
    };
    if (auto it = kKnownUti.constFind(ext); it != kKnownUti.constEnd()) {
        return *it;
    }

    @autoreleasepool {
        NSString* nsExt = ext.toNSString();
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        CFStringRef utiRef = UTTypeCreatePreferredIdentifierForTag(
            kUTTagClassFilenameExtension, (CFStringRef)nsExt, nullptr);
#pragma clang diagnostic pop
        if (!utiRef) return {};
        NSString* nsUti = (NSString*)utiRef;
        QString out = QString::fromNSString(nsUti);
        CFRelease(utiRef);
        return out;
    }
}

QString currentBundleIdentifier() {
    @autoreleasepool {
        NSString* bid = [[NSBundle mainBundle] bundleIdentifier];
        if (bid && [bid length] > 0) {
            return QString::fromNSString(bid);
        }
    }
    return {};
}

QString defaultHandlerBundleIdForUti(const QString& uti) {
    if (uti.isEmpty()) return {};
    @autoreleasepool {
        NSString* nsUti = uti.toNSString();
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        CFStringRef handlerRef = LSCopyDefaultRoleHandlerForContentType(
            (CFStringRef)nsUti, kLSRolesViewer);
        if (!handlerRef) {
            handlerRef = LSCopyDefaultRoleHandlerForContentType(
                (CFStringRef)nsUti, kLSRolesAll);
        }
#pragma clang diagnostic pop
        if (!handlerRef) return {};
        QString bid = QString::fromNSString((NSString*)handlerRef);
        CFRelease(handlerRef);
        return bid;
    }
}

class MacFileAssociationService final : public janus::spi::IFileAssociationService {
public:
    bool canMutateAtRuntime() const noexcept override {
        return true;
    }

    std::string queryDefaultAppName(std::string_view extension) const override {
        const QString ext = normalizedExt(extension);
        const QString uti = utiForExtension(ext);
        if (uti.isEmpty()) return {};

        const QString bundleId = defaultHandlerBundleIdForUti(uti);
        if (bundleId.isEmpty()) return {};

        @autoreleasepool {
            NSURL* appUrl = [[NSWorkspace sharedWorkspace]
                URLForApplicationWithBundleIdentifier:bundleId.toNSString()];
            if (appUrl && [appUrl path]) {
                QString name = QString::fromNSString(
                    [[NSFileManager defaultManager] displayNameAtPath:[appUrl path]]);
                if (name.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)) {
                    name.chop(4);
                }
                if (!name.isEmpty()) {
                    const QByteArray u = name.toUtf8();
                    return std::string(u.constData(), size_t(u.size()));
                }
            }
        }
        const QByteArray fallback = bundleId.toUtf8();
        return std::string(fallback.constData(), size_t(fallback.size()));
    }

    bool isRegisteredDefault(std::string_view extension) const override {
        const QString ext = normalizedExt(extension);
        const QString uti = utiForExtension(ext);
        if (uti.isEmpty()) return false;
        const QString handler = defaultHandlerBundleIdForUti(uti);
        if (handler.isEmpty()) return false;
        const QString ours = currentBundleIdentifier();
        if (!ours.isEmpty() && handler.compare(ours, Qt::CaseInsensitive) == 0) {
            return true;
        }
        return handler.compare(QStringLiteral("com.janus.JanusPic"), Qt::CaseInsensitive) == 0;
    }

    bool registerExtensions(std::string_view /*progId*/,
                            std::string_view /*typeDisplayName*/,
                            std::string_view /*appDescription*/,
                            const std::vector<std::string>& selectedExtensions,
                            const std::vector<std::string>& /*allExtensions*/,
                            std::string_view /*exePath*/,
                            std::string_view /*scopeRoot*/) override {
        if (selectedExtensions.empty()) return false;
        const QString bundleId = currentBundleIdentifier();
        if (bundleId.isEmpty()) {
            return false;
        }
        bool anySuccess = false;
        @autoreleasepool {
            CFStringRef cfBid = (CFStringRef)bundleId.toNSString();
            for (const std::string& rawExt : selectedExtensions) {
                const QString uti = utiForExtension(normalizedExt(rawExt));
                if (uti.isEmpty()) continue;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                const OSStatus st = LSSetDefaultRoleHandlerForContentType(
                    (CFStringRef)uti.toNSString(), kLSRolesViewer, cfBid);
#pragma clang diagnostic pop
                if (st == noErr) {
                    anySuccess = true;
                }
            }
        }
        return anySuccess;
    }

    bool unregisterAll(std::string_view /*progId*/,
                       const std::vector<std::string>& /*allExtensions*/,
                       std::string_view /*scopeRoot*/) override {
        return false;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IFileAssociationService> createDefaultFileAssociationService() {
    return std::make_shared<MacFileAssociationService>();
}

}  // namespace janus::ui::platform
