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

struct DesktopEntryInfo {
    QString execLine;
    bool hidden = false;
    bool gnomeDisabled = false;
};

DesktopEntryInfo readDesktopEntry(const QString& desktopPath) {
    DesktopEntryInfo info;
    QFile file(desktopPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return info;
    bool inDesktopEntry = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            inDesktopEntry = (line == QLatin1String("[Desktop Entry]"));
            continue;
        }
        if (!inDesktopEntry) continue;
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0) continue;
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        if (key == QLatin1String("Exec")) {
            info.execLine = val;
        } else if (key == QLatin1String("Hidden")) {
            info.hidden = (val.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0);
        } else if (key == QLatin1String("X-GNOME-Autostart-enabled")) {
            info.gnomeDisabled = (val.compare(QLatin1String("false"), Qt::CaseInsensitive) == 0);
        }
    }
    return info;
}

class LinuxAutostartService final : public janus::spi::IAutostartService {
public:
    Status status(std::string_view appId, std::string_view executablePath) const override {
        const QString path = desktopFilePath(appId);
        if (!QFileInfo::exists(path)) return Status::Absent;
        const DesktopEntryInfo info = readDesktopEntry(path);
        if (info.hidden || info.gnomeDisabled) {
            return Status::StaleOrForeign;
        }
        const QString exe = QString::fromUtf8(executablePath.data(), qsizetype(executablePath.size()));
        return AutostartManager::commandsEquivalent(info.execLine, AutostartManager::buildCommand(exe))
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
           << "Hidden=false\n"
           << "X-GNOME-Autostart-enabled=true\n";
        ts.flush();
        if (!out.commit()) return false;
        const DesktopEntryInfo info = readDesktopEntry(path);
        return !info.hidden && !info.gnomeDisabled
            && AutostartManager::commandsEquivalent(info.execLine, cmd);
    }

    bool clearStaleEntry(std::string_view appId) override {
        const QString path = desktopFilePath(appId);
        if (!QFileInfo::exists(path)) return true;
        return QFile::remove(path) && !QFileInfo::exists(path);
    }

    std::string registeredCommand(std::string_view appId) const override {
        return readDesktopEntry(desktopFilePath(appId)).execLine.toUtf8().toStdString();
    }
};

}  // namespace

std::shared_ptr<janus::spi::IAutostartService> createDefaultAutostartService() {
    return std::make_shared<LinuxAutostartService>();
}

}  // namespace janus::base::platform
