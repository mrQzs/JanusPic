#include "BasePlatformHooks.h"
#include "janus/base/AutostartManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>

namespace janus::base::platform {
namespace {

QString desktopFilePath(std::string_view appId) {
    QString configRoot = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (configRoot.trimmed().isEmpty()) {
        configRoot = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    }
    if (configRoot.trimmed().isEmpty()) {
        configRoot = QDir::home().filePath(QStringLiteral(".config"));
    }
    const QString id = QString::fromUtf8(appId.data(), qsizetype(appId.size()));
    return QDir(configRoot).filePath(QStringLiteral("autostart/%1.desktop").arg(id));
}

QString readExecLine(const QString& desktopPath) {
    QFile file(desktopPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith(QLatin1String("Exec="))) {
            return line.mid(5).trimmed();
        }
    }
    return {};
}

class LinuxAutostartService final : public janus::spi::IAutostartService {
public:
    Status status(std::string_view appId, std::string_view executablePath) const override {
        const QString path = desktopFilePath(appId);
        if (!QFileInfo::exists(path)) return Status::Absent;
        const QString execLine = readExecLine(path);
        const QString exe = QString::fromUtf8(executablePath.data(), qsizetype(executablePath.size()));
        return AutostartManager::commandsEquivalent(execLine, AutostartManager::buildCommand(exe))
            ? Status::EnabledHere
            : Status::StaleOrForeign;
    }

    bool setEnabled(std::string_view appId, std::string_view executablePath, bool on) override {
        const QString path = desktopFilePath(appId);
        if (!on) {
            if (!QFileInfo::exists(path)) return true;
            return QFile::remove(path) && !QFileInfo::exists(path);
        }
        const QFileInfo fi(path);
        if (!QDir().mkpath(fi.absolutePath())) return false;
        const QString id = QString::fromUtf8(appId.data(), qsizetype(appId.size()));
        const QString exe = QString::fromUtf8(executablePath.data(), qsizetype(executablePath.size()));
        const QString cmd = AutostartManager::buildCommand(exe);
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
        QTextStream ts(&out);
        ts << "[Desktop Entry]\n"
           << "Type=Application\n"
           << "Version=1.0\n"
           << "Name=" << id << "\n"
           << "Exec=" << cmd << "\n"
           << "Terminal=false\n"
           << "X-GNOME-Autostart-enabled=true\n";
        ts.flush();
        if (!out.commit()) return false;
        return AutostartManager::commandsEquivalent(readExecLine(path), cmd);
    }

    bool clearStaleEntry(std::string_view appId) override {
        const QString path = desktopFilePath(appId);
        if (!QFileInfo::exists(path)) return true;
        return QFile::remove(path) && !QFileInfo::exists(path);
    }

    std::string registeredCommand(std::string_view appId) const override {
        return readExecLine(desktopFilePath(appId)).toUtf8().toStdString();
    }
};

}  // namespace

std::shared_ptr<janus::spi::IAutostartService> createDefaultAutostartService() {
    return std::make_shared<LinuxAutostartService>();
}

}  // namespace janus::base::platform
