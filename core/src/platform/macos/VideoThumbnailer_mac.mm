#import <AVFoundation/AVFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>

#include "CorePlatformBackend.h"

#include <QFileInfo>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cstdint>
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

class MacVideoThumbnailProvider final : public janus::spi::IVideoThumbnailProvider {
public:
    janus::spi::VideoProbeResult probeVideo(std::string_view filePath, int targetEdgePx) override {
        janus::spi::VideoProbeResult out;
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        const QFileInfo fi(qpath);
        if (qpath.isEmpty() || !fi.isFile()) {
            out.errorCode = -1;
            return out;
        }

        const int extent = std::clamp(targetEdgePx > 0 ? targetEdgePx : 256, 32, 1024);
        const QByteArray absUtf8 = fi.absoluteFilePath().toUtf8();

        @autoreleasepool {
            NSString* nsPath = [NSString stringWithUTF8String:absUtf8.constData()];
            if (!nsPath) {
                out.errorCode = -1;
                return out;
            }
            NSURL* url = [NSURL fileURLWithPath:nsPath];
            if (!url) {
                out.errorCode = -1;
                return out;
            }

            NSDictionary* opts = @{AVURLAssetPreferPreciseDurationAndTimingKey : @NO};
            AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:opts];
            if (!asset) {
                out.errorCode = -2;
                return out;
            }

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            NSArray<AVAssetTrack*>* videoTracks = [asset tracksWithMediaType:AVMediaTypeVideo];
#pragma clang diagnostic pop
            if (!videoTracks || [videoTracks count] == 0) {
                out.errorCode = -3;
                return out;
            }

            AVAssetTrack* track = [videoTracks firstObject];
            const CMTime dur = asset.duration;
            if (CMTIME_IS_NUMERIC(dur)) {
                const double secs = CMTimeGetSeconds(dur);
                if (std::isfinite(secs) && secs >= 0.0) {
                    out.durationMs = static_cast<int64_t>(std::llround(secs * 1000.0));
                }
            }

            const CGSize nat = track.naturalSize;
            const CGAffineTransform xf = track.preferredTransform;
            const CGRect oriented = CGRectApplyAffineTransform(CGRectMake(0, 0, nat.width, nat.height), xf);
            out.width = static_cast<int32_t>(std::llround(std::fabs(oriented.size.width)));
            out.height = static_cast<int32_t>(std::llround(std::fabs(oriented.size.height)));

            const double angleRad = std::atan2(double(xf.b), double(xf.a));
            int32_t deg = static_cast<int32_t>(std::llround(angleRad * 180.0 / M_PI));
            deg = ((deg % 360) + 360) % 360;
            out.orientationDeg = deg;

            if (track.nominalFrameRate > 0.0f) {
                out.frameRate = double(track.nominalFrameRate);
            }
            if (track.estimatedDataRate > 0.0f) {
                out.bitrateBps = static_cast<int64_t>(std::llround(double(track.estimatedDataRate)));
            }
            out.metadataValid = (out.width > 0 && out.height > 0) || out.durationMs >= 0;

            AVAssetImageGenerator* gen = [AVAssetImageGenerator assetImageGeneratorWithAsset:asset];
            gen.appliesPreferredTrackTransform = YES;
            gen.maximumSize = CGSizeMake(CGFloat(extent), CGFloat(extent));
            gen.requestedTimeToleranceBefore = kCMTimePositiveInfinity;
            gen.requestedTimeToleranceAfter = kCMTimePositiveInfinity;

            const double reqSec = (out.durationMs > 200)
                ? std::min(1.0, (double(out.durationMs) / 1000.0) * 0.1)
                : 0.0;
            const CMTime reqTime = reqSec > 0.0 ? CMTimeMakeWithSeconds(reqSec, 600) : kCMTimeZero;

            NSError* genErr = nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            CGImageRef cgImg = [gen copyCGImageAtTime:reqTime actualTime:nullptr error:&genErr];
#pragma clang diagnostic pop
            if (!cgImg && reqSec > 0.0) {
                genErr = nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                cgImg = [gen copyCGImageAtTime:kCMTimeZero actualTime:nullptr error:&genErr];
#pragma clang diagnostic pop
            }
            if (cgImg) {
                out.frame = pixelBufferFromCGImage(cgImg);
                CGImageRelease(cgImg);
                out.errorCode = out.frame.empty() ? -4 : 0;
            } else {
                const bool isTransientIo = genErr && [genErr.domain isEqualToString:NSURLErrorDomain];
                out.errorCode = isTransientIo ? static_cast<int32_t>(genErr.code) : -4;
            }
        }
        return out;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IVideoThumbnailProvider> createDefaultVideoThumbnailProvider() {
    return std::make_shared<MacVideoThumbnailProvider>();
}

}  // namespace janus::core::platform
