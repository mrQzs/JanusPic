#include "UiShellBackend.h"

#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

#ifdef JANUS_HAS_QT_DBUS
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#endif

#include <fcntl.h>
#include <unistd.h>

namespace janus::ui::platform {
namespace {

bool isHeadlessQpa() {
    if (!QGuiApplication::instance()) return true;
    const QString p = QGuiApplication::platformName().trimmed().toLower();
    return p == QLatin1String("offscreen") || p == QLatin1String("minimal");
}

QString formatPortalParentWindow(const janus::spi::NativeWindowHandle& owner) {
    if (owner.handle == 0) return {};
    if (owner.kind == janus::spi::NativeWindowHandle::Kind::X11Window) {
        return QStringLiteral("x11:%1").arg(owner.handle, 0, 16);
    }
    return {};
}

class LinuxHostShellService final : public janus::spi::IHostShellService {
public:
    janus::spi::ShellActionResult revealInFileManager(std::string_view filePath) override {
        janus::spi::ShellActionResult out;
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        const QFileInfo fi(qpath);
        if (qpath.isEmpty() || !fi.isFile()) {
            out.detail = "missing";
            return out;
        }
        const QString absPath = fi.absoluteFilePath();
        const QString fileUri = QUrl::fromLocalFile(absPath).toString(QUrl::FullyEncoded);

#ifdef JANUS_HAS_QT_DBUS
        if (!qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
            QDBusConnection bus = QDBusConnection::sessionBus();
            if (bus.isConnected()) {
                QDBusMessage msg = QDBusMessage::createMethodCall(
                    QStringLiteral("org.freedesktop.FileManager1"),
                    QStringLiteral("/org/freedesktop/FileManager1"),
                    QStringLiteral("org.freedesktop.FileManager1"),
                    QStringLiteral("ShowItems"));
                msg << QStringList{fileUri} << QString();
                const QDBusMessage reply = bus.call(msg, QDBus::Block, 2000);
                if (reply.type() != QDBusMessage::ErrorMessage) {
                    out.ok = true;
                    out.detail = "dbus:FileManager1";
                    return out;
                }
            }
        }
#endif
        if (isHeadlessQpa()) {
            out.detail = "dbus_unavailable";
            return out;
        }
        out.ok = QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absolutePath()));
        if (!out.ok) out.detail = "unsupported";
        return out;
    }

    janus::spi::ShellActionResult showOpenWithDialog(const janus::spi::NativeWindowHandle& owner,
                                                     std::string_view filePath) override {
        janus::spi::ShellActionResult out;
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        const QFileInfo fi(qpath);
        if (qpath.isEmpty() || !fi.isFile()) {
            out.detail = "missing";
            return out;
        }
        const QString absPath = fi.absoluteFilePath();

#ifdef JANUS_HAS_QT_DBUS
        if (!qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
            QDBusConnection bus = QDBusConnection::sessionBus();
            if (bus.isConnected()) {
                auto* busIface = bus.interface();
                if (busIface && busIface->isServiceRegistered(QStringLiteral("org.freedesktop.portal.Desktop"))) {
                    const QByteArray native = QFile::encodeName(absPath);
                    const int fd = ::open(native.constData(), O_RDONLY | O_CLOEXEC);
                    if (fd >= 0) {
                        QDBusUnixFileDescriptor dbusFd;
                        dbusFd.setFileDescriptor(fd);
                        ::close(fd);

                        QVariantMap opts;
                        opts.insert(QStringLiteral("ask"), true);
                        QDBusMessage msg = QDBusMessage::createMethodCall(
                            QStringLiteral("org.freedesktop.portal.Desktop"),
                            QStringLiteral("/org/freedesktop/portal/desktop"),
                            QStringLiteral("org.freedesktop.portal.OpenURI"),
                            QStringLiteral("OpenFile"));
                        msg << formatPortalParentWindow(owner)
                            << QVariant::fromValue(dbusFd)
                            << opts;
                        const QDBusMessage reply = bus.call(msg, QDBus::Block, 2000);
                        if (reply.type() != QDBusMessage::ErrorMessage) {
                            out.ok = true;
                            out.detail = "portal:OpenURI";
                            return out;
                        }
                    }
                }
            }
        }
#else
        Q_UNUSED(owner);
#endif
        if (isHeadlessQpa()) {
            out.detail = "offscreen";
            return out;
        }
        out.ok = QDesktopServices::openUrl(QUrl::fromLocalFile(absPath));
        if (!out.ok) out.detail = "unsupported";
        return out;
    }

    bool openDefaultAppsSettings(std::string_view fallbackUri) override {
        if (isHeadlessQpa()) return false;
        const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
        if (desktop.contains(QLatin1String("gnome")) || desktop.contains(QLatin1String("ubuntu"))) {
            const QString gcc = QStandardPaths::findExecutable(QStringLiteral("gnome-control-center"));
            if (!gcc.isEmpty() && QProcess::startDetached(gcc, {QStringLiteral("default-applications")})) {
                return true;
            }
        }
        if (desktop.contains(QLatin1String("kde")) || desktop.contains(QLatin1String("plasma"))) {
            const QString kcm = QStandardPaths::findExecutable(QStringLiteral("systemsettings"));
            if (!kcm.isEmpty() && QProcess::startDetached(kcm, {QStringLiteral("kcm_componentchooser")})) {
                return true;
            }
        }
        if (!fallbackUri.empty()) {
            return openExternalUri(fallbackUri);
        }
        return false;
    }

    bool openExternalUri(std::string_view uri) override {
        const QString quri = QString::fromUtf8(uri.data(), qsizetype(uri.size())).trimmed();
        if (quri.isEmpty()) return false;
        if (isHeadlessQpa()) return false;
        return QDesktopServices::openUrl(QUrl::fromUserInput(quri));
    }

    bool isInstallerManaged(std::string_view appDirUtf8) const override {
        const QString dir = QString::fromUtf8(appDirUtf8.data(), qsizetype(appDirUtf8.size())).trimmed();
        return dir.startsWith(QLatin1String("/usr/bin"))
            || dir.startsWith(QLatin1String("/usr/lib"))
            || dir.startsWith(QLatin1String("/opt/januspic"))
            || dir.startsWith(QLatin1String("/app/bin"));
    }
};

}  // namespace

std::shared_ptr<janus::spi::IHostShellService> createDefaultHostShellService() {
    return std::make_shared<LinuxHostShellService>();
}

}  // namespace janus::ui::platform
