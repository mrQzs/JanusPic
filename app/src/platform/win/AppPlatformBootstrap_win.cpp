#include "../../AppPlatformBootstrap.h"

#include <QCoreApplication>
#include <QDir>
#include <QtGlobal>

#include <qt_windows.h>

namespace janus::app {

AppPlatformBootstrap::Scope AppPlatformBootstrap::beforeApplicationInit(int& /*argc*/, char** /*argv*/) {
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "windows:fontengine=gdi");
        return Scope(+[]() { qunsetenv("QT_QPA_PLATFORM"); });
    }
    return Scope{};
}

bool AppPlatformBootstrap::hasCommandLineOutput(bool error) {
    const HANDLE handle = GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    if (!handle || handle == INVALID_HANDLE_VALUE) return false;
    SetLastError(NO_ERROR);
    return GetFileType(handle) != FILE_TYPE_UNKNOWN || GetLastError() == NO_ERROR;
}

QStringList PlatformPaths::pluginSearchDirectories() {
    return {QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins"))};
}

}  // namespace janus::app
