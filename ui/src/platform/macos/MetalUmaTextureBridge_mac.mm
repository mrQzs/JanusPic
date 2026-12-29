#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <objc/runtime.h>

#include "UmaImageAllocator.h"

#ifdef JANUS_ENABLE_QRHI_WIDGET
#include <rhi/qrhi_platform.h>
#endif

#include <cstdint>

#ifdef JANUS_ENABLE_QRHI_WIDGET
// Associates a shallow COW QImage reference with the underlying MTLBuffer so the
// shared physical pages remain alive until all in-flight Metal command buffers
// complete, and any concurrent CPU QImage writer detaches via Qt COW (FM-06).
@interface JanusUmaImagePin : NSObject {
@public
    QImage pinned;
}
- (instancetype)initWithImage:(const QImage &)img;
@end

@implementation JanusUmaImagePin
- (instancetype)initWithImage:(const QImage &)img
{
    self = [super init];
    if (self)
        pinned = img;
    return self;
}
@end
#endif

namespace janus::ui {

void MetalUmaLease::reset() noexcept
{
    if (!m_texture && !m_buffer)
        return;
    void *tex = m_texture;
    void *buf = m_buffer;
    m_texture = nullptr;
    m_buffer = nullptr;
    @autoreleasepool {
        if (tex)
            [reinterpret_cast<id<MTLTexture>>(tex) release];
        if (buf)
            [reinterpret_cast<id<MTLBuffer>>(buf) release];
    }
}

#ifdef JANUS_ENABLE_QRHI_WIDGET
namespace {
const char kUmaImagePinKey = 0;
} // namespace

bool tryBindMetalUmaTexture(QRhi *rhi,
                            const QImage &image,
                            QRhiTexture::Format format,
                            QRhiTexture *texture,
                            MetalUmaLease &leaseOut)
{
    leaseOut.reset();
#if !defined(__aarch64__) && !defined(__arm64__)
    Q_UNUSED(rhi);
    Q_UNUSED(image);
    Q_UNUSED(format);
    Q_UNUSED(texture);
    return false;
#else
    if (!rhi || !texture || image.isNull() || rhi->backend() != QRhi::Metal)
        return false;

    MTLPixelFormat mtlFormat = MTLPixelFormatInvalid;
    if (format == QRhiTexture::RGBA8)
        mtlFormat = MTLPixelFormatRGBA8Unorm;
    else if (format == QRhiTexture::BGRA8)
        mtlFormat = MTLPixelFormatBGRA8Unorm;
    else if (format == QRhiTexture::RGBA16F)
        mtlFormat = MTLPixelFormatRGBA16Float;
    else
        return false;

    @autoreleasepool {
        const auto *handles = static_cast<const QRhiMetalNativeHandles *>(rhi->nativeHandles());
        if (!handles || !handles->dev)
            return false;
        id<MTLDevice> device = reinterpret_cast<id<MTLDevice>>(static_cast<void *>(handles->dev));
        if (![device hasUnifiedMemory])
            return false;

        const uchar *bits = image.constBits();
        UmaAllocationInfo allocInfo{};
        if (!bits || !UmaImageAllocator::lookupAllocation(bits, &allocInfo))
            return false;

        const size_t pageSize = UmaImageAllocator::hostPageSize();
        if (pageSize == 0
            || (reinterpret_cast<uintptr_t>(bits) % pageSize) != 0
            || allocInfo.allocatedBytes == 0
            || (allocInfo.allocatedBytes % pageSize) != 0) {
            return false;
        }

        const qsizetype bpl = image.bytesPerLine();
        if (bpl <= 0 || bpl != allocInfo.bytesPerLine)
            return false;

        const NSUInteger rowAlign = [device minimumLinearTextureAlignmentForPixelFormat:mtlFormat];
        if (rowAlign == 0 || (static_cast<size_t>(bpl) % static_cast<size_t>(rowAlign)) != 0)
            return false;

        const uint64_t requiredBytes = uint64_t(bpl) * uint64_t(image.height());
        if (requiredBytes == 0 || requiredBytes > allocInfo.allocatedBytes)
            return false;

        id<MTLBuffer> mtlBuffer =
            [device newBufferWithBytesNoCopy:const_cast<uchar *>(bits)
                                      length:static_cast<NSUInteger>(allocInfo.allocatedBytes)
                                     options:MTLResourceStorageModeShared
                                 deallocator:nil];
        if (!mtlBuffer)
            return false;

        JanusUmaImagePin *pin = [[JanusUmaImagePin alloc] initWithImage:image];
        if (!pin) {
            [mtlBuffer release];
            return false;
        }
        objc_setAssociatedObject(mtlBuffer, &kUmaImagePinKey, pin, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [pin release];

        MTLTextureDescriptor *desc =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:mtlFormat
                                                               width:static_cast<NSUInteger>(image.width())
                                                              height:static_cast<NSUInteger>(image.height())
                                                           mipmapped:NO];
        if (!desc) {
            [mtlBuffer release];
            return false;
        }
        desc.storageMode = MTLStorageModeShared;
        desc.cpuCacheMode = MTLCPUCacheModeDefaultCache;
        desc.usage = MTLTextureUsageShaderRead;

        id<MTLTexture> mtlTexture =
            [mtlBuffer newTextureWithDescriptor:desc
                                         offset:0
                                    bytesPerRow:static_cast<NSUInteger>(bpl)];
        if (!mtlTexture) {
            [mtlBuffer release];
            return false;
        }

        const quint64 nativeObj = static_cast<quint64>(reinterpret_cast<uintptr_t>(mtlTexture));
        if (!texture->createFrom({nativeObj, 0})) {
            [mtlTexture release];
            [mtlBuffer release];
            return false;
        }

        leaseOut.adopt(reinterpret_cast<void *>(mtlBuffer), reinterpret_cast<void *>(mtlTexture));
        return true;
    }
#endif
}
#endif

} // namespace janus::ui
