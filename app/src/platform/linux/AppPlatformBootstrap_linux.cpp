#include "../../AppPlatformBootstrap.h"

#include <QCoreApplication>
#include <QDir>

namespace janus::app {

AppPlatformBootstrap::Scope AppPlatformBootstrap::beforeApplicationInit(int& /*argc*/, char** /*argv*/) {
    return Scope{};
}

bool AppPlatformBootstrap::hasCommandLineOutput(bool /*error*/) {
    return true;
}

QStringList PlatformPaths::pluginSearchDirectories() {
    const QString appDir = QCoreApplication::applicationDirPath();
    return {
        QDir(appDir).absoluteFilePath(QStringLiteral("plugins")),
        QDir(appDir).absoluteFilePath(QStringLiteral("../lib/januspic/plugins")),
        QStringLiteral("/usr/lib/januspic/plugins"),
    };
}

}  // namespace janus::app
