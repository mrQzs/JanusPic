#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include "MacHandleSupport.h"
#include "UiShellBackend.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QString>
#include <QVersionNumber>

namespace janus::ui::platform {
namespace {

class MacAppUpdateService final : public janus::spi::IAppUpdateService {
public:
    bool supportsInAppSignatureVerification() const noexcept override {
        return true;
    }

    UpdateVerifyResult verifyPackageSignature(std::string_view packagePath,
                                              std::string_view expectedPublisher) override {
        UpdateVerifyResult res;
        const QString qpath = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));
        if (!QFileInfo::exists(qpath)) {
            res.status = UpdateVerifyResult::Status::TrustFailed;
            return res;
        }

        @autoreleasepool {
            NSURL* url = [NSURL fileURLWithPath:qpath.toNSString()];
            if (!url) {
                res.status = UpdateVerifyResult::Status::TrustFailed;
                return res;
            }
            SecStaticCodeRef code = nullptr;
            OSStatus st = SecStaticCodeCreateWithPath((CFURLRef)url, kSecCSDefaultFlags, &code);
            if (st != errSecSuccess || !code) {
                res.status = UpdateVerifyResult::Status::TrustFailed;
                res.trustErrorCode = uint32_t(st);
                return res;
            }

            st = SecStaticCodeCheckValidity(code, kSecCSCheckAllArchitectures, nullptr);
            if (st != errSecSuccess) {
                CFRelease(code);
                res.status = UpdateVerifyResult::Status::TrustFailed;
                res.trustErrorCode = uint32_t(st);
                return res;
            }

            QString publisher;
            CFDictionaryRef info = nullptr;
            if (SecCodeCopySigningInformation(code, kSecCSSigningInformation, &info) == errSecSuccess && info) {
                NSDictionary* dict = (NSDictionary*)info;
                NSArray* certs = dict[(NSString*)kSecCodeInfoCertificates];
                if ([certs isKindOfClass:[NSArray class]] && [certs count] > 0) {
                    SecCertificateRef leaf = (SecCertificateRef)[certs firstObject];
                    CFStringRef cn = nullptr;
                    if (leaf && SecCertificateCopyCommonName(leaf, &cn) == errSecSuccess && cn) {
                        publisher = QString::fromNSString((NSString*)cn).trimmed();
                        CFRelease(cn);
                    }
                }
                CFRelease(info);
            }
            CFRelease(code);

            const QByteArray pubUtf8 = publisher.toUtf8();
            res.actualPublisher.assign(pubUtf8.constData(), size_t(pubUtf8.size()));
            const QString expected = QString::fromUtf8(expectedPublisher.data(), qsizetype(expectedPublisher.size())).trimmed();
            if (!expected.isEmpty() && publisher != expected) {
                res.status = UpdateVerifyResult::Status::PublisherMismatch;
                return res;
            }
            res.status = UpdateVerifyResult::Status::Ok;
        }
        return res;
    }

    UpdateVerifyResult verifyPackageVersion(std::string_view packagePath,
                                            std::string_view expectedVersion) override {
        UpdateVerifyResult res;
        const QString qpath = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));
        const QFileInfo fi(qpath);
        if (!fi.exists()) {
            res.status = UpdateVerifyResult::Status::VersionReadFailed;
            return res;
        }

        QString actual;
        static const QRegularExpression kVerRe(
            QStringLiteral("^JanusPic-([0-9]+(?:\\.[0-9]+){1,3})-.*\\.(?:dmg|pkg|zip)$"),
            QRegularExpression::CaseInsensitiveOption);
        const auto m = kVerRe.match(fi.fileName());
        if (m.hasMatch()) {
            actual = m.captured(1);
        } else if (fi.isDir() && fi.fileName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)) {
            @autoreleasepool {
                NSBundle* b = [NSBundle bundleWithPath:fi.absoluteFilePath().toNSString()];
                NSString* v = [b objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
                if (v) actual = QString::fromNSString(v).trimmed();
            }
        }
        if (actual.isEmpty()) {
            res.status = UpdateVerifyResult::Status::VersionReadFailed;
            return res;
        }

        const QByteArray verUtf8 = actual.toUtf8();
        res.actualVersion.assign(verUtf8.constData(), size_t(verUtf8.size()));
        const QString expected = QString::fromUtf8(expectedVersion.data(), qsizetype(expectedVersion.size())).trimmed();
        if (QVersionNumber::fromString(actual) != QVersionNumber::fromString(expected)) {
            res.status = UpdateVerifyResult::Status::VersionMismatch;
            return res;
        }
        res.status = UpdateVerifyResult::Status::Ok;
        return res;
    }

    bool launchInstaller(std::string_view packagePath,
                         const std::vector<std::string>& /*args*/) override {
        const QString qpath = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));
        if (!QFileInfo::exists(qpath) || !isCocoaPlatformActive()) {
            return false;
        }
        @autoreleasepool {
            NSURL* url = [NSURL fileURLWithPath:qpath.toNSString()];
            return url && [[NSWorkspace sharedWorkspace] openURL:url];
        }
    }
};

}  // namespace

std::shared_ptr<janus::spi::IAppUpdateService> createDefaultAppUpdateService() {
    return std::make_shared<MacAppUpdateService>();
}

}  // namespace janus::ui::platform
