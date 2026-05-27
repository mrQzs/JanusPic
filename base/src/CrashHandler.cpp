#include "janus/base/CrashHandler.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#include <memory>
#include <mutex>

#ifndef JANUS_HAS_BREAKPAD
#define JANUS_HAS_BREAKPAD 0
#endif

#if JANUS_HAS_BREAKPAD
#include <client/windows/handler/exception_handler.h>
#endif

namespace janus::base {

namespace {

std::mutex& crashHandlerMutex() {
    static std::mutex mutex;
    return mutex;
}

QString& installedDumpDirectory() {
    static QString path;
    return path;
}

#if JANUS_HAS_BREAKPAD
std::unique_ptr<google_breakpad::ExceptionHandler>& breakpadHandler() {
    static std::unique_ptr<google_breakpad::ExceptionHandler> handler;
    return handler;
}

bool onUnhandledMinidumpWritten(const wchar_t* /*dumpPath*/,
                                const wchar_t* /*minidumpId*/,
                                void* /*context*/,
                                EXCEPTION_POINTERS* /*exinfo*/,
                                MDRawAssertionInfo* /*assertion*/,
                                bool /*succeeded*/) {
    return false;
}

bool onDiagnosticMinidumpWritten(const wchar_t* /*dumpPath*/,
                                 const wchar_t* /*minidumpId*/,
                                 void* /*context*/,
                                 EXCEPTION_POINTERS* /*exinfo*/,
                                 MDRawAssertionInfo* /*assertion*/,
                                 bool succeeded) {
    return succeeded;
}
#endif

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
#if JANUS_HAS_BREAKPAD
    auto& handler = breakpadHandler();
    if (handler) {
        return CrashHandlerStatus{
            true,
            true,
            installedDumpDirectory(),
            QStringLiteral("Breakpad crash handler already installed")};
    }

    handler = std::make_unique<google_breakpad::ExceptionHandler>(
        targetDir.toStdWString(),
        nullptr,
        onUnhandledMinidumpWritten,
        nullptr,
        google_breakpad::ExceptionHandler::HANDLER_ALL);
    installedDumpDirectory() = targetDir;
    return CrashHandlerStatus{
        true,
        true,
        targetDir,
        QStringLiteral("Breakpad crash handler installed")};
#else
    return unavailableStatus(targetDir, QStringLiteral("Breakpad unavailable for this build"));
#endif
}

bool isCrashHandlerInstalled() noexcept {
    std::lock_guard<std::mutex> lock(crashHandlerMutex());
#if JANUS_HAS_BREAKPAD
    return breakpadHandler() != nullptr;
#else
    return false;
#endif
}

bool writeDiagnosticMinidump() {
#if JANUS_HAS_BREAKPAD
    QString dumpDirectory;
    {
        std::lock_guard<std::mutex> lock(crashHandlerMutex());
        if (!breakpadHandler()) return false;
        dumpDirectory = installedDumpDirectory();
    }
    if (dumpDirectory.isEmpty()) return false;
    return google_breakpad::ExceptionHandler::WriteMinidump(
        dumpDirectory.toStdWString(), onDiagnosticMinidumpWritten, nullptr);
#else
    return false;
#endif
}

}  // namespace janus::base
