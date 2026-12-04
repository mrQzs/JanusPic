#include "BasePlatformHooks.h"

namespace janus::base::platform {
namespace {

class HarmonyCrashReporter final : public janus::spi::ICrashReporter {
public:
    bool initialize(std::string_view /*dumpDir*/, std::string_view /*appVersion*/) override {
        return false;
    }

    bool writeDiagnosticDump(std::string_view /*reason*/) override {
        return false;
    }

    std::string backendName() const override {
        return "unavailable";
    }
};

}  // namespace

std::shared_ptr<janus::spi::ICrashReporter> createDefaultCrashReporter() {
    return std::make_shared<HarmonyCrashReporter>();
}

}  // namespace janus::base::platform
