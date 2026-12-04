#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <QuickLookThumbnailing/QuickLookThumbnailing.h>

#include "CorePlatformBackend.h"

#include <QFileInfo>
#include <QString>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace janus::core::platform {
namespace {

janus::spi::PixelBuffer pixelBufferFromCGImage(CGImageRef cgImage) {
    janus::spi::PixelBuffer out;
    if (!cgImage) return out;

    const size_t w = CGImageGetWidth(cgImage);
    const size_t h = CGImageGetHeight(cgImage);
    if (w == 0 || h == 0 || w > 4096 || h > 4096) return out;

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    if (!cs) return out;

    const size_t stride = w * 4;
    std::vector<uint8_t> bytes(stride * h, 0);
    CGContextRef ctx = CGBitmapContextCreate(
        bytes.data(), w, h, 8, stride, cs,
        static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) |
        static_cast<uint32_t>(kCGBitmapByteOrder32Big));
    CGColorSpaceRelease(cs);
    if (!ctx) return out;

    CGContextDrawImage(ctx, CGRectMake(0, 0, CGFloat(w), CGFloat(h)), cgImage);
    CGContextRelease(ctx);

    // Un-premultiply RGBA into non-premultiplied Rgba8888 per SPI contract.
    for (size_t i = 0; i < bytes.size(); i += 4) {
        const uint8_t a = bytes[i + 3];
        if (a > 0 && a < 255) {
            bytes[i + 0] = uint8_t(std::min<uint32_t>(255u, (uint32_t(bytes[i + 0]) * 255u + a / 2u) / a));
            bytes[i + 1] = uint8_t(std::min<uint32_t>(255u, (uint32_t(bytes[i + 1]) * 255u + a / 2u) / a));
            bytes[i + 2] = uint8_t(std::min<uint32_t>(255u, (uint32_t(bytes[i + 2]) * 255u + a / 2u) / a));
        }
    }

    out.width = uint32_t(w);
    out.height = uint32_t(h);
    out.strideBytes = uint32_t(stride);
    out.format = janus::spi::PixelFormat::Rgba8888;
    out.bytes = std::move(bytes);
    return out;
}

struct ThumbWaitState {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    CGImageRef image = nullptr;

    ~ThumbWaitState() {
        if (image) {
            CGImageRelease(image);
            image = nullptr;
        }
    }
};

class MacSystemThumbnailProvider final : public janus::spi::ISystemThumbnailProvider {
public:
    janus::spi::PixelBuffer extractThumbnail(std::string_view filePath, int targetEdgePx) override {
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        const QFileInfo fi(qpath);
        if (qpath.isEmpty() || !fi.isFile()) return {};

        const int extent = std::clamp(targetEdgePx, 32, 1024);
        const QByteArray absUtf8 = fi.absoluteFilePath().toUtf8();

        std::shared_ptr<ThumbWaitState> waitState = std::make_shared<ThumbWaitState>();
        @autoreleasepool {
            NSString* nsPath = [NSString stringWithUTF8String:absUtf8.constData()];
            if (!nsPath) return {};
            NSURL* url = [NSURL fileURLWithPath:nsPath];
            if (!url) return {};

            QLThumbnailGenerationRequest* req = [[QLThumbnailGenerationRequest alloc]
                initWithFileAtURL:url
                             size:CGSizeMake(CGFloat(extent), CGFloat(extent))
                            scale:1.0
              representationTypes:QLThumbnailGenerationRequestRepresentationTypeThumbnail];
            if (!req) return {};

            QLThumbnailGenerator* generator = [QLThumbnailGenerator sharedGenerator];
            [generator generateBestRepresentationForRequest:req
                                          completionHandler:^(QLThumbnailRepresentation* rep, NSError* /*error*/) {
                std::lock_guard<std::mutex> lock(waitState->mutex);
                if (rep && rep.CGImage) {
                    waitState->image = CGImageRetain(rep.CGImage);
                }
                waitState->done = true;
                waitState->cv.notify_one();
            }];
            [req release];
        }

        CGImageRef localImg = nullptr;
        {
            std::unique_lock<std::mutex> lock(waitState->mutex);
            waitState->cv.wait_for(lock, std::chrono::seconds(3), [&waitState] { return waitState->done; });
            if (waitState->image) {
                localImg = CGImageRetain(waitState->image);
            }
        }
        if (!localImg) return {};

        janus::spi::PixelBuffer out = pixelBufferFromCGImage(localImg);
        CGImageRelease(localImg);
        return out;
    }
};

}  // namespace

std::shared_ptr<janus::spi::ISystemThumbnailProvider> createDefaultSystemThumbnailProvider() {
    return std::make_shared<MacSystemThumbnailProvider>();
}

}  // namespace janus::core::platform
