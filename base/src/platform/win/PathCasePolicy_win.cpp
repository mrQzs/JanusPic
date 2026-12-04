#include "BasePlatformHooks.h"

#include <QString>

namespace janus::base::platform {
namespace {

class Win32PathCasePolicy final : public janus::spi::IPathCasePolicy {
public:
    bool isCaseSensitiveAt(std::string_view /*path*/) const override {
        return false;
    }

    std::string normalizeCompareKey(std::string_view path) const override {
        return QString::fromUtf8(path.data(), qsizetype(path.size()))
            .toCaseFolded()
            .toUtf8()
            .toStdString();
    }
};

}  // namespace

std::shared_ptr<janus::spi::IPathCasePolicy> createDefaultPathCasePolicy() {
    return std::make_shared<Win32PathCasePolicy>();
}

}  // namespace janus::base::platform
