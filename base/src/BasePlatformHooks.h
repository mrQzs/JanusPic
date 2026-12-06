#pragma once

#include "janus/spi/CorePlatformSpi.h"
#include "janus/spi/InfraPlatformSpi.h"

#include <QString>

#include <memory>

namespace janus::base::platform {

std::shared_ptr<janus::spi::IPathCasePolicy> createDefaultPathCasePolicy();
std::shared_ptr<janus::spi::IAutostartService> createDefaultAutostartService();
std::unique_ptr<janus::spi::IGlobalHotkeyService> createDefaultGlobalHotkeyService();
std::shared_ptr<janus::spi::ICrashReporter> createDefaultCrashReporter();
std::shared_ptr<janus::spi::IProcessPerfSampler> createDefaultProcessPerfSampler();

bool clearFileReadOnlyAttribute(const QString& path);
QString platformIpcRuntimeDir(const QString& user, const QString& xdgRuntimeDirEnv);
QString platformFallbackShortIpcDir();
bool isVolumeReadOnly(const QString& dirPath);
void platformEmitLog(int level, const QString& category, const QString& message);

}  // namespace janus::base::platform
