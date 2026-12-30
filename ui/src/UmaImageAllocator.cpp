#include "UmaImageAllocator.h"

#include <QColorSpace>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_map>

#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
#include <mach/vm_page_size.h>
#endif

namespace janus::ui {
namespace {

size_t bytesPerPixelForUmaFormat(QImage::Format fmt) noexcept
{
    switch (fmt) {
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
    case QImage::Format_RGBX8888:
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
    case QImage::Format_RGB32:
#endif
        return 4u;
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBA16FPx4_Premultiplied:
    case QImage::Format_RGBX16FPx4:
        return 8u;
    default:
        return 0u;
    }
}

#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
struct UmaRegistry {
    std::mutex mutex;
    std::unordered_map<const void *, UmaAllocationInfo> entries;
};

UmaRegistry &umaRegistry()
{
    static UmaRegistry registry;
    return registry;
}

void releaseUmaAllocation(void *ptr)
{
    if (!ptr)
        return;
    {
        auto &reg = umaRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        reg.entries.erase(ptr);
    }
    std::free(ptr);
}
#endif

} // namespace

bool UmaImageAllocator::isSupportedOnHost() noexcept
{
#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
    return true;
#else
    return false;
#endif
}

size_t UmaImageAllocator::hostPageSize() noexcept
{
#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
    const size_t osPage = static_cast<size_t>(vm_page_size);
    return osPage >= 16384u && (osPage & (osPage - 1u)) == 0u ? osPage : 16384u;
#else
    return 4096u;
#endif
}

QImage UmaImageAllocator::allocate(const QSize &size, QImage::Format format)
{
    if (size.width() <= 0 || size.height() <= 0)
        return {};
    const size_t bpp = bytesPerPixelForUmaFormat(format);
    if (bpp == 0u)
        return QImage(size, format);

#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
    const size_t pageSize = hostPageSize();
    const uint64_t rawRow = uint64_t(uint32_t(size.width())) * uint64_t(bpp);
    const uint64_t alignedRow = (rawRow + uint64_t(kRowAlignmentBytes - 1))
                              & ~uint64_t(kRowAlignmentBytes - 1);
    if (alignedRow == 0 || alignedRow > uint64_t(std::numeric_limits<int>::max()))
        return {};

    const uint64_t height = uint64_t(uint32_t(size.height()));
    if (alignedRow > (std::numeric_limits<size_t>::max() - pageSize) / height)
        return {};

    const size_t payloadBytes = static_cast<size_t>(alignedRow * height);
    const size_t allocBytes = (payloadBytes + pageSize - 1u) & ~(pageSize - 1u);
    void *mem = nullptr;
    if (::posix_memalign(&mem, pageSize, allocBytes) != 0 || !mem)
        return {};

    if (alignedRow > rawRow) {
        const size_t padBytes = static_cast<size_t>(alignedRow - rawRow);
        auto *basePtr = static_cast<uchar *>(mem);
        for (uint64_t y = 0; y < height; ++y)
            std::memset(basePtr + static_cast<size_t>(y * alignedRow + rawRow), 0, padBytes);
    }
    if (allocBytes > payloadBytes)
        std::memset(static_cast<uchar *>(mem) + payloadBytes, 0, allocBytes - payloadBytes);

    {
        auto &reg = umaRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        reg.entries[mem] = UmaAllocationInfo{allocBytes, pageSize, static_cast<int>(alignedRow)};
    }

    QImage img(static_cast<uchar *>(mem),
               size.width(),
               size.height(),
               static_cast<int>(alignedRow),
               format,
               &releaseUmaAllocation,
               mem);
    if (img.isNull()) {
        releaseUmaAllocation(mem);
        return {};
    }
    return img;
#else
    return QImage(size, format);
#endif
}

QImage UmaImageAllocator::promoteIfEligible(const QImage &src, qint64 minBytes)
{
#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
    const size_t bpp = bytesPerPixelForUmaFormat(src.format());
    if (src.isNull() || bpp == 0u)
        return src;
    if (src.sizeInBytes() < std::max<qint64>(0, minBytes))
        return src;
    if (lookupAllocation(src.constBits(), nullptr))
        return src;

    QImage dst = allocate(src.size(), src.format());
    if (dst.isNull())
        return src;

    const size_t rowBytes = static_cast<size_t>(src.width()) * bpp;
    for (int y = 0; y < src.height(); ++y)
        std::memcpy(dst.scanLine(y), src.constScanLine(y), rowBytes);

    dst.setColorSpace(src.colorSpace());
    dst.setDotsPerMeterX(src.dotsPerMeterX());
    dst.setDotsPerMeterY(src.dotsPerMeterY());
    dst.setDevicePixelRatio(src.devicePixelRatio());
    dst.setOffset(src.offset());
    for (const QString &key : src.textKeys())
        dst.setText(key, src.text(key));
    return dst;
#else
    Q_UNUSED(minBytes);
    return src;
#endif
}

bool UmaImageAllocator::lookupAllocation(const void *data,
                                         UmaAllocationInfo *infoOut) noexcept
{
#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
    if (!data)
        return false;
    auto &reg = umaRegistry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    const auto it = reg.entries.find(data);
    if (it == reg.entries.end())
        return false;
    if (infoOut)
        *infoOut = it->second;
    return true;
#else
    Q_UNUSED(data);
    Q_UNUSED(infoOut);
    return false;
#endif
}

#ifndef Q_OS_MACOS
void MetalUmaLease::reset() noexcept
{
    m_buffer = nullptr;
    m_texture = nullptr;
}

#ifdef JANUS_ENABLE_QRHI_WIDGET
bool tryBindMetalUmaTexture(QRhi *,
                            const QImage &,
                            QRhiTexture::Format,
                            QRhiTexture *,
                            MetalUmaLease &leaseOut)
{
    leaseOut.reset();
    return false;
}
#endif
#endif

#if defined(JANUS_ENABLE_QRHI_WIDGET) && !defined(Q_OS_WIN)
bool probeRhiUnifiedMemory(QRhi *rhi) noexcept
{
    if (!rhi) return false;
    const auto driver = rhi->driverInfo();
    if (driver.deviceType == QRhiDriverInfo::CpuDevice) return false;
#if defined(Q_OS_MACOS) && (defined(__aarch64__) || defined(__arm64__))
    if (rhi->backend() == QRhi::Metal) return true;
#endif
    return driver.deviceType == QRhiDriverInfo::IntegratedDevice;
}
#endif

} // namespace janus::ui
