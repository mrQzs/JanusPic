#include "UiShellBackend.h"

#include <QFileInfo>

namespace janus::ui::platform {
namespace {

class LinuxShareService final : public janus::spi::IShareService {
public:
    bool isSupported() const noexcept override {
        return false;
    }

    Status shareFiles(const janus::spi::NativeWindowHandle& /*owner*/,
                      const std::vector<std::string>& filePaths,
                      int32_t& outNativeError,
                      std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();
        if (filePaths.empty()) {
            outDetail = "missing";
            return Status::FileMissing;
        }
        for (const std::string& fp : filePaths) {
            const QFileInfo fi(QString::fromUtf8(fp.data(), qsizetype(fp.size())));
            if (!fi.isFile()) {
                outDetail = "missing";
                return Status::FileMissing;
            }
        }
        outDetail = "unsupported";
        return Status::NotSupported;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IShareService> createDefaultShareService() {
    return std::make_shared<LinuxShareService>();
}

}  // namespace janus::ui::platform
