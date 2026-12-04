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
    return {QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins"))};
}

}  // namespace janus::app
