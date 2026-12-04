#include "BasePlatformHooks.h"

namespace janus::base::platform {
namespace {

class HarmonyPathCasePolicy final : public janus::spi::IPathCasePolicy {
public:
    bool isCaseSensitiveAt(std::string_view /*path*/) const override {
        return true;
    }

    std::string normalizeCompareKey(std::string_view path) const override {
        return std::string(path);
    }
};

}  // namespace

std::shared_ptr<janus::spi::IPathCasePolicy> createDefaultPathCasePolicy() {
    return std::make_shared<HarmonyPathCasePolicy>();
}

}  // namespace janus::base::platform
