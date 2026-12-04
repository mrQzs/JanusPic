#pragma once

#include "janus/core/IImageSource.h"

#include <mutex>
#include <vector>

namespace janus::core {

class JANUS_CORE_API ImageSourceRegistry final : public IImageSourceRegistry {
public:
    void                          registerSource(std::shared_ptr<IImageSource> src) override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList                   supportedExtensions() const override;
    QStringList                   sourceNames() const override;

private:
    mutable std::mutex                          m_mutex;
    std::vector<std::shared_ptr<IImageSource>>  m_sources;  // sorted by descending priority
};

}  // namespace janus::core
