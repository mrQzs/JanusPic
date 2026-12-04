#include "BasePlatformHooks.h"

#include <QDir>
#include <QString>

#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>

namespace janus::base::platform {
namespace {

class MacPathCasePolicy final : public janus::spi::IPathCasePolicy {
public:
    bool isCaseSensitiveAt(std::string_view path) const override {
        std::string probe(path);
        if (probe.empty()) {
            probe = ".";
        }
        struct stat st{};
        while (!probe.empty()) {
            if (::stat(probe.c_str(), &st) == 0) {
                break;
            }
            const size_t slash = probe.find_last_of('/');
            if (slash == std::string::npos) {
                probe = ".";
                if (::stat(probe.c_str(), &st) != 0) return false;
                break;
            }
            if (slash == 0) {
                probe = "/";
                if (::stat(probe.c_str(), &st) != 0) return false;
                break;
            }
            probe.resize(slash);
        }
        if (probe.empty()) {
            probe = "/";
            if (::stat(probe.c_str(), &st) != 0) return false;
        }

        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_cache.find(st.st_dev);
        if (it != m_cache.end()) {
            return it->second;
        }
        const long pc = ::pathconf(probe.c_str(), _PC_CASE_SENSITIVE);
        const bool sensitive = (pc == 1);
        if (pc != -1) {
            m_cache.emplace(st.st_dev, sensitive);
        }
        return sensitive;
    }

    std::string normalizeCompareKey(std::string_view path) const override {
        if (isCaseSensitiveAt(path)) {
            return std::string(path);
        }
        return QString::fromUtf8(path.data(), qsizetype(path.size()))
            .toCaseFolded()
            .toUtf8()
            .toStdString();
    }

private:
    mutable std::mutex m_mutex;
    mutable std::unordered_map<dev_t, bool> m_cache;
};

}  // namespace

std::shared_ptr<janus::spi::IPathCasePolicy> createDefaultPathCasePolicy() {
    return std::make_shared<MacPathCasePolicy>();
}

}  // namespace janus::base::platform
