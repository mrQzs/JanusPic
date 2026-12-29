#pragma once

#include <QImage>
#include <QSize>
#include <cstddef>

#include "janus/ui/janus_ui_export.h"

#ifdef JANUS_ENABLE_QRHI_WIDGET
#include <rhi/qrhi.h>
#endif

namespace janus::ui {

struct JANUS_UI_API UmaAllocationInfo {
    size_t allocatedBytes = 0;
    size_t pageSize = 0;
    int bytesPerLine = 0;
};

// Page-aligned (16 KiB vm_page_size) and 256-byte row-aligned QImage allocator
// enabling Metal Unified Memory Architecture (UMA) zero-copy texture binding on
// Apple Silicon without duplicating CPU and GPU frame residency.
class JANUS_UI_API UmaImageAllocator final {
public:
    static constexpr int kRowAlignmentBytes = 256;
    static constexpr qint64 kAutoPromoteMinBytes = 256ll * 1024;

    static bool isSupportedOnHost() noexcept;
    static size_t hostPageSize() noexcept;

    static QImage allocate(const QSize &size, QImage::Format format);
    static QImage promoteIfEligible(const QImage &src,
                                    qint64 minBytes = kAutoPromoteMinBytes);
    static bool lookupAllocation(const void *data,
                                 UmaAllocationInfo *infoOut = nullptr) noexcept;
};

// Owns +1 retains on the underlying MTLBuffer and MTLTexture bound into a
// non-owning QRhiTexture::createFrom wrapper.
class JANUS_UI_API MetalUmaLease final {
public:
    MetalUmaLease() noexcept = default;
    ~MetalUmaLease() { reset(); }

    MetalUmaLease(const MetalUmaLease &) = delete;
    MetalUmaLease &operator=(const MetalUmaLease &) = delete;

    MetalUmaLease(MetalUmaLease &&other) noexcept
        : m_buffer(other.m_buffer), m_texture(other.m_texture)
    {
        other.m_buffer = nullptr;
        other.m_texture = nullptr;
    }

    MetalUmaLease &operator=(MetalUmaLease &&other) noexcept
    {
        if (this != &other) {
            reset();
            m_buffer = other.m_buffer;
            m_texture = other.m_texture;
            other.m_buffer = nullptr;
            other.m_texture = nullptr;
        }
        return *this;
    }

    bool isActive() const noexcept { return m_texture != nullptr; }

    void adopt(void *mtlBuffer, void *mtlTexture) noexcept
    {
        reset();
        m_buffer = mtlBuffer;
        m_texture = mtlTexture;
    }

    void reset() noexcept;

private:
    void *m_buffer = nullptr;
    void *m_texture = nullptr;
};

#ifdef JANUS_ENABLE_QRHI_WIDGET
JANUS_UI_API bool tryBindMetalUmaTexture(QRhi *rhi,
                                         const QImage &image,
                                         QRhiTexture::Format format,
                                         QRhiTexture *texture,
                                         MetalUmaLease &leaseOut);

JANUS_UI_API bool probeRhiUnifiedMemory(QRhi *rhi) noexcept;
#endif

} // namespace janus::ui
