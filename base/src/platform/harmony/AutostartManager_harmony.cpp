#include "BasePlatformHooks.h"

namespace janus::base::platform {
namespace {

class HarmonyAutostartService final : public janus::spi::IAutostartService {
public:
    Status status(std::string_view /*appId*/, std::string_view /*executablePath*/) const override {
        return Status::Unsupported;
    }

    bool setEnabled(std::string_view /*appId*/, std::string_view /*executablePath*/, bool /*on*/) override {
        return false;
    }

    bool clearStaleEntry(std::string_view /*appId*/) override {
        return false;
    }

    std::string registeredCommand(std::string_view /*appId*/) const override {
        return {};
    }
};

}  // namespace

std::shared_ptr<janus::spi::IAutostartService> createDefaultAutostartService() {
    return std::make_shared<HarmonyAutostartService>();
}

}  // namespace janus::base::platform
