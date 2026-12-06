#include "UiShellBackend.h"

#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QString>
#include <QUrl>
#include <QVersionNumber>

namespace janus::ui::platform {
namespace {

bool isHeadlessSession() {
    if (!QGuiApplication::instance()) return true;
    const QString p = QGuiApplication::platformName().trimmed().toLower();
    return p == QLatin1String("offscreen") || p == QLatin1String("minimal");
}

class LinuxAppUpdateService final : public janus::spi::IAppUpdateService {
public:
    bool supportsInAppSignatureVerification() const noexcept override {
        return false;
    }

    UpdateVerifyResult verifyPackageSignature(std::string_view /*packagePath*/,
                                              std::string_view /*expectedPublisher*/) override {
        UpdateVerifyResult res;
        res.status = UpdateVerifyResult::Status::Unsupported;
        return res;
    }

    UpdateVerifyResult verifyPackageVersion(std::string_view packagePath,
                                            std::string_view expectedVersion) override {
        UpdateVerifyResult res;
        const QString qpath = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));
        const QFileInfo fi(qpath);
        if (!fi.isFile()) {
            res.status = UpdateVerifyResult::Status::VersionReadFailed;
            return res;
        }

        QString actual;
        if (qpath.endsWith(QStringLiteral(".deb"), Qt::CaseInsensitive)) {
            const QString dpkgDeb = QStandardPaths::findExecutable(QStringLiteral("dpkg-deb"));
            if (!dpkgDeb.isEmpty()) {
                QProcess proc;
                proc.start(dpkgDeb, {QStringLiteral("--field"), fi.absoluteFilePath(), QStringLiteral("Version")});
                if (proc.waitForFinished(2000) && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0) {
                    actual = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
                    // Strip epoch or Debian revision (e.g. "2.0.0-1" -> "2.0.0")
                    if (actual.contains(QLatin1Char(':'))) actual = actual.section(QLatin1Char(':'), 1);
                    if (actual.contains(QLatin1Char('-'))) actual = actual.section(QLatin1Char('-'), 0, 0);
                }
            }
        }
        if (actual.isEmpty()) {
            static const QRegularExpression kVerRe(
                QStringLiteral("^JanusPic[-_]([0-9]+(?:\\.[0-9]+){1,3}).*\\.(?:deb|AppImage|tar\\.gz)$"),
                QRegularExpression::CaseInsensitiveOption);
            const auto m = kVerRe.match(fi.fileName());
            if (m.hasMatch()) actual = m.captured(1);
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
        const QFileInfo fi(qpath);
        if (!fi.isFile() || isHeadlessSession()) {
            return false;
        }
        return QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()));
    }
};

}  // namespace

std::shared_ptr<janus::spi::IAppUpdateService> createDefaultAppUpdateService() {
    return std::make_shared<LinuxAppUpdateService>();
}

}  // namespace janus::ui::platform
