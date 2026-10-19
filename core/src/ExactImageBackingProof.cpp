#include "janus/core/ExactImageBackingProof.h"

#include <new>
#include <utility>

namespace janus::core {

struct ExactImageBackingProof::Impl {
    QImage source;
    std::shared_ptr<const ExactImageBacking> backing;
};

ExactImageBackingProof::ExactImageBackingProof(std::unique_ptr<Impl> impl) : d(std::move(impl)) {}
ExactImageBackingProof::~ExactImageBackingProof() = default;

std::shared_ptr<const ExactImageBackingProof> ExactImageBackingProof::fromTrustedOwner(
        const QImage& image, std::shared_ptr<const ExactImageBacking> backing) noexcept {
    try {
        if (image.isNull() || !backing) return {};
        auto impl = std::make_unique<Impl>();
        impl->source = image;
        impl->backing = std::move(backing);
        return std::shared_ptr<const ExactImageBackingProof>(new ExactImageBackingProof(std::move(impl)));
    } catch (...) { return {}; }
}

ExactImageBackingProof::CreateResult ExactImageBackingProof::create(const QImage& source,
        const ExactImageBacking::CreateOptions& options, const std::atomic_bool* cancel) noexcept {
    using Error = ExactImageBacking::Error;
    try {
        if (cancel && cancel->load(std::memory_order_relaxed))
            return {{}, Error::Canceled, QStringLiteral("Exact-image proof creation canceled.")};
        if (source.isNull()) return {{}, Error::InvalidInput, QStringLiteral("No source for exact-image proof.")};
        auto impl = std::make_unique<Impl>();
        impl->source = source;
        auto created = ExactImageBacking::create(impl->source, options, cancel);
        if (!created.succeeded()) return {{}, created.error, std::move(created.message)};
        impl->backing = std::move(created.backing);
        if (cancel && cancel->load(std::memory_order_relaxed))
            return {{}, Error::Canceled, QStringLiteral("Exact-image proof creation canceled.")};
        auto proof = std::shared_ptr<const ExactImageBackingProof>(new ExactImageBackingProof(std::move(impl)));
        return {std::move(proof), Error::None, {}};
    } catch (const std::bad_alloc&) {
        return {{}, Error::OutOfMemory, QStringLiteral("Could not allocate exact-image proof.")};
    } catch (...) {
        return {{}, Error::Io, QStringLiteral("Could not create exact-image proof.")};
    }
}

bool ExactImageBackingProof::matchesSource(const QImage& source) const noexcept {
    try {
        const QImage& captured = d->source;
        if (source.isNull() || source.cacheKey() != captured.cacheKey()
            || source.constBits() != captured.constBits() || source.size() != captured.size()
            || source.format() != captured.format() || source.bytesPerLine() != captured.bytesPerLine()
            || source.sizeInBytes() != captured.sizeInBytes()
            || source.devicePixelRatio() != captured.devicePixelRatio()
            || source.dotsPerMeterX() != captured.dotsPerMeterX()
            || source.dotsPerMeterY() != captured.dotsPerMeterY()
            || source.offset() != captured.offset() || source.colorTable() != captured.colorTable()) return false;
        const auto colorSpace = source.colorSpace(), capturedSpace = captured.colorSpace();
        if (colorSpace != capturedSpace || colorSpace.description() != capturedSpace.description()
            || colorSpace.iccProfile() != capturedSpace.iccProfile()) return false;
        const auto keys = source.textKeys();
        if (keys != captured.textKeys()) return false;
        for (const auto& key : keys) if (source.text(key) != captured.text(key)) return false;
        return true;
    } catch (...) {
        // A metadata allocation failure cannot be interpreted as an identity
        // match. The caller retains its ordinary CPU fallback.
        return false;
    }
}

std::shared_ptr<const ExactImageBacking> ExactImageBackingProof::backing() const noexcept { return d->backing; }

} // namespace janus::core
