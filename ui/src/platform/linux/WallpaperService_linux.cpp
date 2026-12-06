#include "UiShellBackend.h"

#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QUrl>

#ifdef JANUS_HAS_QT_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#endif

namespace janus::ui::platform {
namespace {

bool isHeadlessSession() {
    if (!QGuiApplication::instance()) return true;
    const QString p = QGuiApplication::platformName().trimmed().toLower();
    return p == QLatin1String("offscreen") || p == QLatin1String("minimal");
}

QString gnomePictureOptions(janus::spi::IWallpaperService::FitStyle fit) {
    switch (fit) {
    case janus::spi::IWallpaperService::FitStyle::Fit:     return QStringLiteral("scaled");
    case janus::spi::IWallpaperService::FitStyle::Stretch: return QStringLiteral("stretched");
    case janus::spi::IWallpaperService::FitStyle::Tile:    return QStringLiteral("wallpaper");
    case janus::spi::IWallpaperService::FitStyle::Center:  return QStringLiteral("centered");
    case janus::spi::IWallpaperService::FitStyle::Fill:
    default:                                               return QStringLiteral("zoom");
    }
}

bool runTool(const QString& program, const QStringList& args, int32_t& outErr, std::string& outDetail) {
    QProcess proc;
    proc.start(program, args);
    if (!proc.waitForFinished(3000)) {
        outErr = -1;
        outDetail = "timeout";
        return false;
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        outErr = proc.exitCode();
        const QByteArray errUtf8 = proc.readAllStandardError().trimmed();
        outDetail.assign(errUtf8.constData(), size_t(errUtf8.size()));
        return false;
    }
    return true;
}

class LinuxWallpaperService final : public janus::spi::IWallpaperService {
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
        if (isHeadlessSession()) {
            outDetail = "offscreen";
            return Status::NotSupported;
        }

        const QString absPath = fi.absoluteFilePath();
        const QString fileUri = QUrl::fromLocalFile(absPath).toString(QUrl::FullyEncoded);
        const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();

        if (desktop.contains(QLatin1String("gnome"))
            || desktop.contains(QLatin1String("ubuntu"))
            || desktop.contains(QLatin1String("unity"))
            || desktop.contains(QLatin1String("budgie"))) {
            const QString gsettings = QStandardPaths::findExecutable(QStringLiteral("gsettings"));
            if (gsettings.isEmpty()) {
                outDetail = "gsettings_missing";
                return Status::NotSupported;
            }
            if (!runTool(gsettings,
                         {QStringLiteral("set"), QStringLiteral("org.gnome.desktop.background"),
                          QStringLiteral("picture-uri"), fileUri},
                         outNativeError, outDetail)) {
                return Status::SystemRejected;
            }
            (void)runTool(gsettings,
                          {QStringLiteral("set"), QStringLiteral("org.gnome.desktop.background"),
                           QStringLiteral("picture-uri-dark"), fileUri},
                          outNativeError, outDetail);
            (void)runTool(gsettings,
                          {QStringLiteral("set"), QStringLiteral("org.gnome.desktop.background"),
                           QStringLiteral("picture-options"), gnomePictureOptions(fit)},
                          outNativeError, outDetail);
            return Status::Ok;
        }

        if (desktop.contains(QLatin1String("cinnamon"))) {
            const QString gsettings = QStandardPaths::findExecutable(QStringLiteral("gsettings"));
            if (!gsettings.isEmpty()) {
                if (!runTool(gsettings,
                             {QStringLiteral("set"), QStringLiteral("org.cinnamon.desktop.background"),
                              QStringLiteral("picture-uri"), fileUri},
                             outNativeError, outDetail)) {
                    return Status::SystemRejected;
                }
                return Status::Ok;
            }
        }

        if (desktop.contains(QLatin1String("kde")) || desktop.contains(QLatin1String("plasma"))) {
            const QString plasmaTool = QStandardPaths::findExecutable(
                QStringLiteral("plasma-apply-wallpaperimage"));
            if (!plasmaTool.isEmpty()) {
                return runTool(plasmaTool, {absPath}, outNativeError, outDetail)
                    ? Status::Ok : Status::SystemRejected;
            }
#ifdef JANUS_HAS_QT_DBUS
            if (!qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
                QDBusConnection bus = QDBusConnection::sessionBus();
                if (bus.isConnected()) {
                    QString escaped = absPath;
                    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
                    escaped.replace(QLatin1Char('\''), QStringLiteral("\\'"));
                    const QString script = QStringLiteral(
                        "var ds = desktops();"
                        "for (var i = 0; i < ds.length; i++) {"
                        "  var d = ds[i];"
                        "  d.wallpaperPlugin = 'org.kde.image';"
                        "  d.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];"
                        "  d.writeConfig('Image', 'file://%1');"
                        "}").arg(escaped);
                    QDBusMessage msg = QDBusMessage::createMethodCall(
                        QStringLiteral("org.kde.plasmashell"),
                        QStringLiteral("/PlasmaShell"),
                        QStringLiteral("org.kde.PlasmaShell"),
                        QStringLiteral("evaluateScript"));
                    msg << script;
                    const QDBusMessage reply = bus.call(msg, QDBus::Block, 3000);
                    if (reply.type() != QDBusMessage::ErrorMessage) {
                        return Status::Ok;
                    }
                    outNativeError = -1;
                    outDetail = reply.errorMessage().toUtf8().toStdString();
                    return Status::SystemRejected;
                }
            }
#endif
            outDetail = "kde_wallpaper_unavailable";
            return Status::NotSupported;
        }

        if (desktop.contains(QLatin1String("xfce"))) {
            const QString xfconf = QStandardPaths::findExecutable(QStringLiteral("xfconf-query"));
            if (!xfconf.isEmpty()) {
                QProcess listProc;
                listProc.start(xfconf, {QStringLiteral("-c"), QStringLiteral("xfce4-desktop"), QStringLiteral("-l")});
                if (listProc.waitForFinished(2000) && listProc.exitCode() == 0) {
                    const QStringList props = QString::fromUtf8(listProc.readAllStandardOutput())
                        .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                    bool applied = false;
                    for (const QString& prop : props) {
                        if (prop.endsWith(QLatin1String("/last-image"))) {
                            if (runTool(xfconf,
                                        {QStringLiteral("-c"), QStringLiteral("xfce4-desktop"),
                                         QStringLiteral("-p"), prop.trimmed(),
                                         QStringLiteral("-s"), absPath},
                                        outNativeError, outDetail)) {
                                applied = true;
                            }
                        }
                    }
                    if (applied) return Status::Ok;
                }
            }
        }

        outDetail = "unsupported_desktop";
        return Status::NotSupported;
    }

    bool supportsLockScreen() const noexcept override {
        return false;
    }

    Status setLockScreenWallpaper(std::string_view /*imagePath*/,
                                  int32_t& outNativeError,
                                  std::string& outDetail) override {
        outNativeError = 0;
        outDetail = "unsupported_on_linux";
        return Status::NotSupported;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IWallpaperService> createDefaultWallpaperService() {
    return std::make_shared<LinuxWallpaperService>();
}

}  // namespace janus::ui::platform
