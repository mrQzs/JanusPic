#include "CorePlatformBackend.h"
#include "CodecFileAdapters.h"
#include "QFileRawDatastream.h"

#include <memory>

#if defined(JANUS_HAS_LIBRAW) && JANUS_HAS_LIBRAW
namespace janus::core::detail {

struct RawStreamHolder::Impl {
    explicit Impl(const QString& filePath) : stream(filePath) {}
    QFileRawDatastream stream;
};

RawStreamHolder::RawStreamHolder(const QString& filePath)
    : m_impl(std::make_unique<Impl>(filePath)) {}

RawStreamHolder::~RawStreamHolder() = default;

int RawStreamHolder::open(LibRaw& processor) {
    if (!m_impl->stream.valid() || m_impl->stream.seek(0, SEEK_SET) != 0) {
        return LIBRAW_IO_ERROR;
    }
    return processor.open_datastream(&m_impl->stream);
}

}  // namespace janus::core::detail
#endif

namespace janus::core::platform {
namespace {

class NullSystemThumbnailProvider final : public janus::spi::ISystemThumbnailProvider {
public:
    janus::spi::PixelBuffer extractThumbnail(std::string_view /*filePath*/, int /*targetEdgePx*/) override {
        return {};
    }
};

class NullVideoThumbnailProvider final : public janus::spi::IVideoThumbnailProvider {
public:
    janus::spi::VideoProbeResult probeVideo(std::string_view /*filePath*/, int /*targetEdgePx*/) override {
        return {};
    }
};

}  // namespace

std::shared_ptr<janus::spi::ISystemThumbnailProvider> createDefaultSystemThumbnailProvider() {
    return std::make_shared<NullSystemThumbnailProvider>();
}

std::shared_ptr<janus::spi::IVideoThumbnailProvider> createDefaultVideoThumbnailProvider() {
    return std::make_shared<NullVideoThumbnailProvider>();
}

std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>> createDefaultPlatformImageDecoders() {
    return {};
}

void registerDefaultPlatformImageSources(IImageSourceRegistry& /*registry*/) {}

}  // namespace janus::core::platform
