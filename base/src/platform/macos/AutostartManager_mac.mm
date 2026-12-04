#import <Foundation/Foundation.h>

#include "BasePlatformHooks.h"
#include "janus/base/AutostartManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <unistd.h>

namespace janus::base::platform {
namespace {

QString plistPathFor(std::string_view appId) {
    QString home = QDir::homePath();
    if (home.isEmpty()) home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    const QString id = QString::fromUtf8(appId.data(), qsizetype(appId.size()));
    return QDir(home).filePath(QStringLiteral("Library/LaunchAgents/com.janus.%1.plist").arg(id));
}

QString readPlistCommand(const QString& path) {
    if (!QFileInfo::exists(path)) return {};
    @autoreleasepool {
        NSString* nsPath = [NSString stringWithUTF8String:path.toUtf8().constData()];
        NSDictionary* dict = [NSDictionary dictionaryWithContentsOfFile:nsPath];
        if (![dict isKindOfClass:[NSDictionary class]]) return {};
        NSArray* args = dict[@"ProgramArguments"];
        if (![args isKindOfClass:[NSArray class]] || [args count] == 0) return {};
        QStringList parts;
        for (id item in args) {
            if ([item isKindOfClass:[NSString class]]) {
                parts << QString::fromUtf8([(NSString*)item UTF8String]);
            }
        }
        if (parts.isEmpty()) return {};
        QString cmd = QLatin1Char('"') + parts.first() + QLatin1Char('"');
        for (qsizetype i = 1; i < parts.size(); ++i) {
            cmd += QLatin1Char(' ') + parts.at(i);
        }
        return cmd;
    }
}

class MacAutostartService final : public janus::spi::IAutostartService {
public:
    Status status(std::string_view appId, std::string_view executablePath) const override {
        const QString path = plistPathFor(appId);
        if (!QFileInfo::exists(path)) return Status::Absent;
        const QString cmd = readPlistCommand(path);
        const QString exe = QString::fromUtf8(executablePath.data(), qsizetype(executablePath.size()));
        return AutostartManager::commandsEquivalent(cmd, AutostartManager::buildCommand(exe))
            ? Status::EnabledHere
            : Status::StaleOrForeign;
    }

    bool setEnabled(std::string_view appId, std::string_view executablePath, bool on) override {
        const QString path = plistPathFor(appId);
        if (!on) {
            if (!QFileInfo::exists(path)) return true;
            // Best-effort unload from launchd user domain before removing plist.
            const QString domain = QStringLiteral("gui/%1").arg(static_cast<qulonglong>(::getuid()));
            QProcess::execute(QStringLiteral("/bin/launchctl"),
                              {QStringLiteral("bootout"), domain, path});
            return QFile::remove(path) && !QFileInfo::exists(path);
        }
        const QFileInfo fi(path);
        if (!QDir().mkpath(fi.absolutePath())) return false;
        const QString id = QString::fromUtf8(appId.data(), qsizetype(appId.size()));
        const QString exe = QString::fromUtf8(executablePath.data(), qsizetype(executablePath.size()));
        const QString label = QStringLiteral("com.janus.%1").arg(id);
        @autoreleasepool {
            NSString* nsPath = [NSString stringWithUTF8String:path.toUtf8().constData()];
            NSString* nsLabel = [NSString stringWithUTF8String:label.toUtf8().constData()];
            NSString* nsExe = [NSString stringWithUTF8String:exe.toUtf8().constData()];
            NSDictionary* dict = @{
                @"Label" : nsLabel,
                @"ProgramArguments" : @[ nsExe, @"--tray-start" ],
                @"RunAtLoad" : @YES,
            };
            if (![dict writeToFile:nsPath atomically:YES]) return false;
        }
        return AutostartManager::commandsEquivalent(
            readPlistCommand(path), AutostartManager::buildCommand(exe));
    }

    bool clearStaleEntry(std::string_view appId) override {
        const QString path = plistPathFor(appId);
        if (!QFileInfo::exists(path)) return true;
        return QFile::remove(path) && !QFileInfo::exists(path);
    }

    std::string registeredCommand(std::string_view appId) const override {
        return readPlistCommand(plistPathFor(appId)).toUtf8().toStdString();
    }
};

}  // namespace

std::shared_ptr<janus::spi::IAutostartService> createDefaultAutostartService() {
    return std::make_shared<MacAutostartService>();
}

}  // namespace janus::base::platform
