#include "janus/base/CrashHandler.h"

#include "janus/base/BasePlatformRegistry.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#include <mutex>

namespace janus::base {

namespace {

std::mutex& crashHandlerMutex() {
    static std::mutex mutex;
    return mutex;
}

bool& crashHandlerInstalledFlag() {
    static bool installed = false;
    return installed;
}

QString& installedDumpDirectory() {
    static QString path;
    return path;
}

QString normalizeDumpDirectory(const QString& dumpDirectory) {
    const QString requested = dumpDirectory.trimmed().isEmpty()
                                  ? defaultCrashDumpDirectory()
                                  : dumpDirectory;
    if (requested.trimmed().isEmpty()) return {};
    return QDir::cleanPath(QFileInfo(requested).absoluteFilePath());
}

CrashHandlerStatus unavailableStatus(const QString& dumpDirectory, QString message) {
    return CrashHandlerStatus{false, false, dumpDirectory, std::move(message)};
}

}  // namespace

QString defaultCrashDumpDirectory() {
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (root.trimmed().isEmpty()) {
        root = QDir::temp().absoluteFilePath(QStringLiteral("JanusPic"));
    }
    return QDir(root).absoluteFilePath(QStringLiteral("crashes"));
}

CrashHandlerStatus installCrashHandler(const QString& dumpDirectory) {
    const QString targetDir = normalizeDumpDirectory(dumpDirectory);
    if (targetDir.isEmpty()) {
        return unavailableStatus({}, QStringLiteral("no writable crash dump directory"));
    }
    if (!QDir().mkpath(targetDir)) {
        return unavailableStatus(targetDir, QStringLiteral("failed to create crash dump directory"));
    }

    std::lock_guard<std::mutex> lock(crashHandlerMutex());
    if (crashHandlerInstalledFlag()) {
        return CrashHandlerStatus{
            true,
            true,
            installedDumpDirectory(),
            QStringLiteral("Crash reporter already installed")};
    }

    const auto reporter = BasePlatformRegistry::crashReporter();
    if (!reporter) {
        return unavailableStatus(targetDir, QStringLiteral("Crash reporter unavailable for this build"));
    }
    const QByteArray dirUtf8 = targetDir.toUtf8();
    const QByteArray verUtf8 = QCoreApplication::applicationVersion().toUtf8();
    if (!reporter->initialize(std::string_view(dirUtf8.constData(), size_t(dirUtf8.size())),
                              std::string_view(verUtf8.constData(), size_t(verUtf8.size())))) {
        return unavailableStatus(targetDir, QStringLiteral("Crash reporter unavailable for this build"));
    }

    crashHandlerInstalledFlag() = true;
    installedDumpDirectory() = targetDir;
    return CrashHandlerStatus{
        true,
        true,
        targetDir,
        QStringLiteral("Crash reporter installed (%1)")
            .arg(QString::fromStdString(reporter->backendName()))};
}

bool isCrashHandlerInstalled() noexcept {
    std::lock_guard<std::mutex> lock(crashHandlerMutex());
    return crashHandlerInstalledFlag();
}

bool writeDiagnosticMinidump() {
    {
        std::lock_guard<std::mutex> lock(crashHandlerMutex());
        if (!crashHandlerInstalledFlag() || installedDumpDirectory().isEmpty()) return false;
    }
    const auto reporter = BasePlatformRegistry::crashReporter();
    return reporter && reporter->writeDiagnosticDump("diagnostic");
}

}  // namespace janus::base
