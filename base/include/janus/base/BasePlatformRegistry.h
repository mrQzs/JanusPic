#pragma once

#include "janus/base/janus_base_export.h"
#include "janus/spi/CorePlatformSpi.h"
#include "janus/spi/InfraPlatformSpi.h"

#include <functional>
#include <memory>

namespace janus::base {

class JANUS_BASE_API BasePlatformRegistry final {
public:
    using GlobalHotkeyServiceFactory =
        std::function<std::unique_ptr<janus::spi::IGlobalHotkeyService>()>;

    // Explicit composition-root initialization (idempotent). Standalone unit tests
    // may omit this call and rely on link-time platform defaults.
    static void initializeDefaults();

    static void setPathCasePolicy(std::shared_ptr<janus::spi::IPathCasePolicy> policy);
    static std::shared_ptr<janus::spi::IPathCasePolicy> pathCasePolicy();

    static void setAutostartService(std::shared_ptr<janus::spi::IAutostartService> service);
    static std::shared_ptr<janus::spi::IAutostartService> autostartService();

    static void setGlobalHotkeyServiceFactory(GlobalHotkeyServiceFactory factory);
    static std::unique_ptr<janus::spi::IGlobalHotkeyService> createGlobalHotkeyService();

    static void setCrashReporter(std::shared_ptr<janus::spi::ICrashReporter> reporter);
    static std::shared_ptr<janus::spi::ICrashReporter> crashReporter();

    static void setProcessPerfSampler(std::shared_ptr<janus::spi::IProcessPerfSampler> sampler);
    static std::shared_ptr<janus::spi::IProcessPerfSampler> processPerfSampler();
};

}  // namespace janus::base
