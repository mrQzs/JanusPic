#pragma once

#include "janus/base/janus_base_export.h"

#include <QString>

namespace janus::base {

struct CrashHandlerStatus {
    bool    available = false;
    bool    installed = false;
    QString dumpDirectory;
    QString message;
};

JANUS_BASE_API QString defaultCrashDumpDirectory();
JANUS_BASE_API CrashHandlerStatus installCrashHandler(const QString& dumpDirectory = {});
JANUS_BASE_API bool isCrashHandlerInstalled() noexcept;
JANUS_BASE_API bool writeDiagnosticMinidump();

}  // namespace janus::base

