#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include "MacHandleSupport.h"
#include "UiShellBackend.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>
#include <QVersionNumber>

namespace janus::ui::platform {
namespace {

constexpr auto kOfficialAppleTeamId = "BD39TQXG8W";
constexpr auto kOfficialBundleId    = "com.janus.JanusPic";

QString resolveAppBundleForPath(const QString& rawPath) {
    QFileInfo fi(QDir::cleanPath(rawPath));
    if (fi.isDir() && fi.fileName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive))
        return fi.absoluteFilePath();
    QDir d = fi.isDir() ? QDir(fi.absoluteFilePath()) : fi.dir();
    for (int depth = 0; depth < 4; ++depth) {
        if (d.dirName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)
            && QFileInfo::exists(d.filePath(QStringLiteral("Contents/Info.plist")))) {
            return d.absolutePath();
        }
        if (!d.cdUp()) break;
    }
    return {};
}

class MacAppUpdateService final : public janus::spi::IAppUpdateService {
public:
    bool supportsInAppSignatureVerification() const noexcept override {
        return true;
    }

    UpdateVerifyResult verifyPackageSignature(std::string_view packagePath,
                                              std::string_view expectedPublisher) override {
        UpdateVerifyResult res;
        const QString rawPath = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));
        const QString bundlePath = resolveAppBundleForPath(rawPath);
        const QString qpath = bundlePath.isEmpty() ? rawPath : bundlePath;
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

            const SecCSFlags checkFlags = static_cast<SecCSFlags>(
                kSecCSCheckAllArchitectures | kSecCSCheckNestedCode);
            st = SecStaticCodeCheckValidity(code, checkFlags, nullptr);
            if (st != errSecSuccess) {
                CFRelease(code);
                res.status = UpdateVerifyResult::Status::TrustFailed;
                res.trustErrorCode = uint32_t(st);
                return res;
            }

            QString publisher;
            QString teamId;
            QString signedIdentifier;
            CFDictionaryRef info = nullptr;
            if (SecCodeCopySigningInformation(code, kSecCSSigningInformation, &info) == errSecSuccess && info) {
                NSDictionary* dict = (NSDictionary*)info;
                NSString* nsTeam = dict[(NSString*)kSecCodeInfoTeamIdentifier];
                if ([nsTeam isKindOfClass:[NSString class]])
                    teamId = QString::fromNSString(nsTeam).trimmed();
                NSString* nsId = dict[(NSString*)kSecCodeInfoIdentifier];
                if ([nsId isKindOfClass:[NSString class]])
                    signedIdentifier = QString::fromNSString(nsId).trimmed();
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

            // Ad-hoc signatures have no TeamIdentifier or certificate CN; reject fail-closed.
            if (teamId.isEmpty() && publisher.isEmpty()) {
                res.status = UpdateVerifyResult::Status::TrustFailed;
                return res;
            }
            if (!bundlePath.isEmpty()
                && !signedIdentifier.isEmpty()
                && signedIdentifier != QLatin1String(kOfficialBundleId)) {
                res.status = UpdateVerifyResult::Status::PublisherMismatch;
                return res;
            }

            const QString actualIdentity = !publisher.isEmpty() ? publisher : teamId;
            const QByteArray pubUtf8 = actualIdentity.toUtf8();
            res.actualPublisher.assign(pubUtf8.constData(), size_t(pubUtf8.size()));

            const QString expected =
                QString::fromUtf8(expectedPublisher.data(), qsizetype(expectedPublisher.size())).trimmed();
            if (!expected.isEmpty()) {
                const bool defaultProductAlias =
                    expected.compare(QLatin1String("JanusPic"), Qt::CaseInsensitive) == 0;
                const bool match = defaultProductAlias
                    ? (teamId == QLatin1String(kOfficialAppleTeamId))
                    : (publisher == expected || teamId == expected);
                if (!match) {
                    res.status = UpdateVerifyResult::Status::PublisherMismatch;
                    return res;
                }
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
        } else {
            const QString bundlePath = resolveAppBundleForPath(fi.absoluteFilePath());
            if (!bundlePath.isEmpty()) {
                const QString plistPath = QDir(bundlePath).filePath(QStringLiteral("Contents/Info.plist"));
                @autoreleasepool {
                    NSDictionary* plist = [NSDictionary dictionaryWithContentsOfFile:plistPath.toNSString()];
                    if ([plist isKindOfClass:[NSDictionary class]]) {
                        NSString* bid = plist[@"CFBundleIdentifier"];
                        if ([bid isKindOfClass:[NSString class]]
                            && QString::fromNSString(bid).trimmed() != QLatin1String(kOfficialBundleId)) {
                            res.status = UpdateVerifyResult::Status::VersionReadFailed;
                            return res;
                        }
                        NSString* v = plist[@"CFBundleShortVersionString"];
                        if ([v isKindOfClass:[NSString class]])
                            actual = QString::fromNSString(v).trimmed();
                    }
                }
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
