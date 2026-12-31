#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include "UiKitPlatformBackend.h"

#include <QByteArray>
#include <QCursor>
#include <QGuiApplication>
#include <QScreen>
#include <QString>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <unistd.h>
#include <unordered_set>
#include <vector>

namespace janus::uikit::platform {
namespace {

bool isCocoaPlatformActive() {
    return QGuiApplication::instance()
        && QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0;
}

janus::spi::PixelBuffer pixelBufferFromCGImage(CGImageRef cgImage) {
    janus::spi::PixelBuffer out;
    if (!cgImage) return out;

    const size_t w = CGImageGetWidth(cgImage);
    const size_t h = CGImageGetHeight(cgImage);
    if (w == 0 || h == 0 || w > 16384 || h > 16384) return out;

    CGColorSpaceRef cs = CGImageGetColorSpace(cgImage);
    bool releaseCs = false;
    if (!cs) {
        cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (!cs)
            cs = CGColorSpaceCreateDeviceRGB();
        releaseCs = true;
    }

    // Render into 16-bit-per-channel premultiplied sRGB/native buffer before integer-rounded
    // unpremultiply down to 8-bit straight RGBA8888, eliminating 8-bit premultiply-divide ±1..3 LSB loss.
    const size_t stride16 = w * 8;
    std::vector<uint16_t> words(w * h * 4, 0);
    CGContextRef ctx = CGBitmapContextCreate(
        words.data(), w, h, 16, stride16, cs,
        static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) |
        static_cast<uint32_t>(kCGBitmapByteOrder16Host));
    if (releaseCs && cs) CGColorSpaceRelease(cs);
    if (!ctx) return out;

    CGContextDrawImage(ctx, CGRectMake(0, 0, CGFloat(w), CGFloat(h)), cgImage);
    CGContextRelease(ctx);

    const size_t stride8 = w * 4;
    std::vector<uint8_t> bytes(stride8 * h, 0);
    const size_t totalPx = w * h;
    for (size_t p = 0; p < totalPx; ++p) {
        const uint16_t rp = words[p * 4 + 0];
        const uint16_t gp = words[p * 4 + 1];
        const uint16_t bp = words[p * 4 + 2];
        const uint16_t a16 = words[p * 4 + 3];
        const uint8_t a8 = static_cast<uint8_t>((uint32_t(a16) * 255u + 32767u) / 65535u);
        bytes[p * 4 + 3] = a8;
        if (a16 == 0) {
            bytes[p * 4 + 0] = 0;
            bytes[p * 4 + 1] = 0;
            bytes[p * 4 + 2] = 0;
        } else if (a16 == 65535u) {
            bytes[p * 4 + 0] = static_cast<uint8_t>((uint32_t(rp) * 255u + 32767u) / 65535u);
            bytes[p * 4 + 1] = static_cast<uint8_t>((uint32_t(gp) * 255u + 32767u) / 65535u);
            bytes[p * 4 + 2] = static_cast<uint8_t>((uint32_t(bp) * 255u + 32767u) / 65535u);
        } else {
            bytes[p * 4 + 0] = static_cast<uint8_t>(
                std::min<uint64_t>(255ULL, (uint64_t(rp) * 255ULL + a16 / 2ULL) / a16));
            bytes[p * 4 + 1] = static_cast<uint8_t>(
                std::min<uint64_t>(255ULL, (uint64_t(gp) * 255ULL + a16 / 2ULL) / a16));
            bytes[p * 4 + 2] = static_cast<uint8_t>(
                std::min<uint64_t>(255ULL, (uint64_t(bp) * 255ULL + a16 / 2ULL) / a16));
        }
    }

    out.width = uint32_t(w);
    out.height = uint32_t(h);
    out.strideBytes = uint32_t(stride8);
    out.format = janus::spi::PixelFormat::Rgba8888;
    out.bytes = std::move(bytes);
    return out;
}

uint64_t excludedCgWindowNumber(const janus::spi::NativeWindowHandle& excludeSelf) {
    if (excludeSelf.handle == 0 || !isCocoaPlatformActive()) return 0;
    if (excludeSelf.kind != janus::spi::NativeWindowHandle::Kind::MacOsNSWindow
        && excludeSelf.kind != janus::spi::NativeWindowHandle::Kind::Win32Hwnd) {
        return 0;
    }
    if (excludeSelf.handle <= 0x1000ULL) return 0;
    id obj = (__bridge id)reinterpret_cast<void*>(static_cast<uintptr_t>(excludeSelf.handle));
    if ([obj isKindOfClass:[NSWindow class]]) {
        return static_cast<uint64_t>([(NSWindow*)obj windowNumber]);
    }
    if ([obj isKindOfClass:[NSView class]]) {
        NSWindow* win = [(NSView*)obj window];
        return win ? static_cast<uint64_t>([win windowNumber]) : 0;
    }
    return 0;
}

double dprForPoint(int32_t x, int32_t y) {
    if (QScreen* s = QGuiApplication::screenAt(QPoint(x, y))) {
        return s->devicePixelRatio() > 0.0 ? s->devicePixelRatio() : 1.0;
    }
    if (QScreen* p = QGuiApplication::primaryScreen()) {
        return p->devicePixelRatio() > 0.0 ? p->devicePixelRatio() : 1.0;
    }
    return 1.0;
}

#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 140000
struct ScCaptureWait {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    std::vector<janus::spi::CapturedDisplayFrame> frames;
};

API_AVAILABLE(macos(14.0))
std::vector<janus::spi::CapturedDisplayFrame> captureWithScreenCaptureKit(
    const std::unordered_set<uint64_t>& excludedWindowIds) {
    auto state = std::make_shared<ScCaptureWait>();
    const auto excludedCopy = std::make_shared<std::unordered_set<uint64_t>>(excludedWindowIds);

    [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                               onScreenWindowsOnly:YES
                                                 completionHandler:^(SCShareableContent* content, NSError* error) {
        if (error || !content || content.displays.count == 0) {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->done = true;
            state->cv.notify_one();
            return;
        }

        NSMutableArray<SCWindow*>* excludedScWindows = [NSMutableArray array];
        if (!excludedCopy->empty()) {
            for (SCWindow* w in content.windows) {
                if (excludedCopy->count(static_cast<uint64_t>(w.windowID)) > 0) {
                    [excludedScWindows addObject:w];
                }
            }
        }

        NSArray<SCDisplay*>* displays = content.displays;
        const size_t total = static_cast<size_t>(displays.count);
        auto remaining = std::make_shared<size_t>(total);
        auto results = std::make_shared<std::vector<janus::spi::CapturedDisplayFrame>>(total);
        auto resultsMutex = std::make_shared<std::mutex>();

        for (size_t idx = 0; idx < total; ++idx) {
            SCDisplay* display = displays[idx];
            SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:display
                                                              excludingWindows:excludedScWindows];
            SCStreamConfiguration* cfg = [[SCStreamConfiguration alloc] init];

            const QPoint displayCenter(
                int(std::llround(display.frame.origin.x + display.width * 0.5)),
                int(std::llround(display.frame.origin.y + display.height * 0.5)));
            double scale = dprForPoint(displayCenter.x(), displayCenter.y());
            if (QScreen* scr = QGuiApplication::screenAt(displayCenter)) {
                scale = scr->devicePixelRatio() > 0.0 ? scr->devicePixelRatio() : scale;
            }
            cfg.width = static_cast<size_t>(std::max<double>(1.0, std::llround(double(display.width) * scale)));
            cfg.height = static_cast<size_t>(std::max<double>(1.0, std::llround(double(display.height) * scale)));
            cfg.showsCursor = NO;

            [SCScreenshotManager captureImageWithFilter:filter
                                          configuration:cfg
                                      completionHandler:^(CGImageRef sampleBufferImage, NSError* /*capErr*/) {
                janus::spi::CapturedDisplayFrame frame;
                if (sampleBufferImage) {
                    frame.x = static_cast<int32_t>(std::llround(display.frame.origin.x));
                    frame.y = static_cast<int32_t>(std::llround(display.frame.origin.y));
                    frame.w = static_cast<int32_t>(display.width);
                    frame.h = static_cast<int32_t>(display.height);
                    frame.dpr = frame.w > 0
                        ? double(CGImageGetWidth(sampleBufferImage)) / double(frame.w)
                        : scale;
                    frame.pixels = pixelBufferFromCGImage(sampleBufferImage);
                    if (QScreen* scr = QGuiApplication::screenAt(QPoint(frame.x + frame.w / 2, frame.y + frame.h / 2))) {
                        const QByteArray nameUtf8 = scr->name().toUtf8();
                        frame.name.assign(nameUtf8.constData(), size_t(nameUtf8.size()));
                    }
                }

                bool finishedAll = false;
                {
                    std::lock_guard<std::mutex> lock(*resultsMutex);
                    (*results)[idx] = std::move(frame);
                    --(*remaining);
                    finishedAll = (*remaining == 0);
                }
                if (finishedAll) {
                    std::lock_guard<std::mutex> stateLock(state->mutex);
                    for (auto& f : *results) {
                        if (!f.pixels.empty()) state->frames.push_back(std::move(f));
                    }
                    state->done = true;
                    state->cv.notify_one();
                }
            }];
        }
    }];

    std::unique_lock<std::mutex> lock(state->mutex);
    state->cv.wait_for(lock, std::chrono::seconds(4), [&state] { return state->done; });
    return std::move(state->frames);
}
#endif

std::vector<janus::spi::CapturedDisplayFrame> captureWithCoreGraphics() {
    std::vector<janus::spi::CapturedDisplayFrame> out;
    uint32_t count = 0;
    if (CGGetOnlineDisplayList(0, nullptr, &count) != kCGErrorSuccess || count == 0) {
        return out;
    }
    std::vector<CGDirectDisplayID> displays(count);
    if (CGGetOnlineDisplayList(count, displays.data(), &count) != kCGErrorSuccess) {
        return out;
    }
    using CGDisplayCreateImageFn = CGImageRef (*)(CGDirectDisplayID);
    static const auto createDisplayImage =
        reinterpret_cast<CGDisplayCreateImageFn>(dlsym(RTLD_DEFAULT, "CGDisplayCreateImage"));
    if (!createDisplayImage) {
        return out;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const CGDirectDisplayID did = displays[i];
        const CGRect bounds = CGDisplayBounds(did);
        CGImageRef img = createDisplayImage(did);
        if (!img) continue;

        janus::spi::CapturedDisplayFrame f;
        f.x = static_cast<int32_t>(std::llround(bounds.origin.x));
        f.y = static_cast<int32_t>(std::llround(bounds.origin.y));
        f.w = static_cast<int32_t>(std::llround(bounds.size.width));
        f.h = static_cast<int32_t>(std::llround(bounds.size.height));
        f.dpr = f.w > 0 ? double(CGImageGetWidth(img)) / double(f.w) : 1.0;
        f.pixels = pixelBufferFromCGImage(img);
        CGImageRelease(img);
        if (QScreen* scr = QGuiApplication::screenAt(QPoint(f.x + f.w / 2, f.y + f.h / 2))) {
            const QByteArray nameUtf8 = scr->name().toUtf8();
            f.name.assign(nameUtf8.constData(), size_t(nameUtf8.size()));
        }
        if (!f.pixels.empty()) {
            out.push_back(std::move(f));
        }
    }
    return out;
}

class MacScreenCaptureBackend final : public janus::spi::IScreenCaptureBackend {
public:
    bool requiresUserPermissionGrant() const noexcept override { return true; }

    bool hasCapturePermission() const override {
        if (qEnvironmentVariableIntValue("JANUS_TEST_SCREEN_CAPTURE_DENIED") == 1) {
            return false;
        }
        if (!isCocoaPlatformActive()) {
            return false;
        }
        return CGPreflightScreenCaptureAccess();
    }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle& excludeSelf) const override {
        std::vector<janus::spi::WindowHitRect> out;
        if (!isCocoaPlatformActive()) {
            return out;
        }

        const pid_t selfPid = ::getpid();
        const uint64_t excludeNum = excludedCgWindowNumber(excludeSelf);
        CFArrayRef list = CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements,
            kCGNullWindowID);
        if (!list) return out;

        NSArray* windows = CFBridgingRelease(list);
        for (NSDictionary* info in windows) {
            if (![info isKindOfClass:[NSDictionary class]]) continue;
            NSNumber* pidNum = info[(id)kCGWindowOwnerPID];
            if (pidNum && pid_t([pidNum intValue]) == selfPid) continue;

            NSNumber* winNum = info[(id)kCGWindowNumber];
            if (excludeNum != 0 && winNum && [winNum unsignedLongLongValue] == excludeNum) continue;

            NSNumber* layerNum = info[(id)kCGWindowLayer];
            if (layerNum && [layerNum intValue] != 0) continue;

            NSDictionary* boundsDict = info[(id)kCGWindowBounds];
            CGRect cgRect = CGRectZero;
            if (!boundsDict || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)boundsDict, &cgRect)) {
                continue;
            }
            if (cgRect.size.width <= 1.0 || cgRect.size.height <= 1.0) continue;

            janus::spi::WindowHitRect hr;
            hr.x = static_cast<int32_t>(std::llround(cgRect.origin.x));
            hr.y = static_cast<int32_t>(std::llround(cgRect.origin.y));
            hr.w = static_cast<int32_t>(std::llround(cgRect.size.width));
            hr.h = static_cast<int32_t>(std::llround(cgRect.size.height));
            hr.scale = dprForPoint(hr.x + hr.w / 2, hr.y + hr.h / 2);
            if (winNum) {
                hr.nativeWindowId = [winNum unsignedLongLongValue];
            }

            NSString* title = info[(id)kCGWindowName];
            if ([title isKindOfClass:[NSString class]]) {
                const QByteArray u = QString::fromNSString(title).toUtf8();
                hr.title.assign(u.constData(), size_t(u.size()));
            }
            NSString* owner = info[(id)kCGWindowOwnerName];
            if ([owner isKindOfClass:[NSString class]]) {
                const QByteArray u = QString::fromNSString(owner).toUtf8();
                hr.ownerApp.assign(u.constData(), size_t(u.size()));
            }
            out.push_back(std::move(hr));
        }
        return out;
    }

    bool windowAtCursor(const janus::spi::NativeWindowHandle& excludeSelf,
                        janus::spi::WindowHitRect& outRect) const override {
        if (!isCocoaPlatformActive()) {
            return false;
        }
        const QPoint cursor = QCursor::pos();
        const auto windows = enumerateVisibleWindows(excludeSelf);
        for (const auto& hr : windows) {
            if (cursor.x() >= hr.x && cursor.x() < hr.x + hr.w
                && cursor.y() >= hr.y && cursor.y() < hr.y + hr.h) {
                outRect = hr;
                return true;
            }
        }
        return false;
    }

    janus::spi::PixelBuffer captureWindow(uint64_t nativeWindowId,
                                          bool includeShadow,
                                          bool /*roundedCorners*/) override {
        if (nativeWindowId == 0 || !hasCapturePermission() || !isCocoaPlatformActive()) {
            return {};
        }
        using CGWindowListCreateImageFn = CGImageRef (*)(CGRect, CGWindowListOption, CGWindowID, CGWindowImageOption);
        static const auto createWinImage =
            reinterpret_cast<CGWindowListCreateImageFn>(dlsym(RTLD_DEFAULT, "CGWindowListCreateImage"));
        if (!createWinImage) {
            return {};
        }
        const CGWindowImageOption imgOpt = includeShadow
            ? kCGWindowImageDefault
            : kCGWindowImageBoundsIgnoreFraming;
        CGImageRef cgImg = createWinImage(
            CGRectNull,
            kCGWindowListOptionIncludingWindow,
            static_cast<CGWindowID>(nativeWindowId),
            imgOpt);
        if (!cgImg) {
            return {};
        }
        janus::spi::PixelBuffer out = pixelBufferFromCGImage(cgImg);
        CGImageRelease(cgImg);
        return out;
    }

    bool setWindowExcludedFromCapture(const janus::spi::NativeWindowHandle& window,
                                      bool excluded) override {
        if (!isCocoaPlatformActive() || window.handle <= 0x1000ULL) {
            return false;
        }
        id obj = (__bridge id)reinterpret_cast<void*>(static_cast<uintptr_t>(window.handle));
        NSWindow* nsWin = nil;
        if ([obj isKindOfClass:[NSWindow class]]) {
            nsWin = (NSWindow*)obj;
        } else if ([obj isKindOfClass:[NSView class]]) {
            nsWin = [(NSView*)obj window];
        }
        if (!nsWin) {
            return false;
        }
        const uint64_t winNum = static_cast<uint64_t>([nsWin windowNumber]);
        if (winNum != 0) {
            std::lock_guard<std::mutex> lock(m_excludeMutex);
            if (excluded)
                m_excludedWindowIds.insert(winNum);
            else
                m_excludedWindowIds.erase(winNum);
        }
        [nsWin setSharingType:excluded ? NSWindowSharingNone : NSWindowSharingReadOnly];
        return true;
    }

    bool setWindowClickThrough(const janus::spi::NativeWindowHandle& window,
                               bool clickThrough) override {
        if (!isCocoaPlatformActive() || window.handle <= 0x1000ULL) {
            return false;
        }
        id obj = (__bridge id)reinterpret_cast<void*>(static_cast<uintptr_t>(window.handle));
        NSWindow* nsWin = nil;
        if ([obj isKindOfClass:[NSWindow class]]) {
            nsWin = (NSWindow*)obj;
        } else if ([obj isKindOfClass:[NSView class]]) {
            nsWin = [(NSView*)obj window];
        }
        if (!nsWin) {
            return false;
        }
        [nsWin setIgnoresMouseEvents:(clickThrough ? YES : NO)];
        return true;
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool interactivePortalPreferred) override {
        if (!hasCapturePermission()) {
            if (isCocoaPlatformActive()
                && interactivePortalPreferred
                && qEnvironmentVariableIntValue("JANUS_TEST_SCREEN_CAPTURE_DENIED") != 1) {
                (void)CGRequestScreenCaptureAccess();
            }
            return {};
        }
        if (!isCocoaPlatformActive()) {
            return {};
        }
        auto all = captureAllDisplays();
        if (!all.empty()) {
            return std::move(all.front().pixels);
        }
        return {};
    }

    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        if (!hasCapturePermission() || !isCocoaPlatformActive()) {
            return {};
        }
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 140000
        if (@available(macOS 14.0, *)) {
            std::unordered_set<uint64_t> excludedSnapshot;
            {
                std::lock_guard<std::mutex> lock(m_excludeMutex);
                excludedSnapshot = m_excludedWindowIds;
            }
            auto frames = captureWithScreenCaptureKit(excludedSnapshot);
            if (!frames.empty()) {
                return frames;
            }
        }
#endif
        return captureWithCoreGraphics();
    }

    bool injectMouseWheelAtGlobalPoint(int32_t globalLogicalX,
                                       int32_t globalLogicalY,
                                       int32_t wheelDelta) override {
        if (!isCocoaPlatformActive() || wheelDelta == 0) {
            return false;
        }
        int32_t pixelDelta = wheelDelta / 3;
        if (pixelDelta == 0)
            pixelDelta = (wheelDelta > 0) ? 1 : -1;
        CGEventRef ev = CGEventCreateScrollWheelEvent(
            nullptr, kCGScrollEventUnitPixel, 1, pixelDelta);
        if (!ev) {
            return false;
        }
        CGEventSetLocation(ev, CGPointMake(globalLogicalX, globalLogicalY));
        CGEventPost(kCGHIDEventTap, ev);
        CFRelease(ev);
        return true;
    }

    bool configureVirtualDesktopOverlayWindow(const janus::spi::NativeWindowHandle& window,
                                              int32_t /*physX*/,
                                              int32_t /*physY*/,
                                              int32_t /*physW*/,
                                              int32_t /*physH*/) override {
        if (!isCocoaPlatformActive() || window.handle <= 0x1000ULL) {
            return false;
        }
        id obj = (__bridge id)reinterpret_cast<void*>(static_cast<uintptr_t>(window.handle));
        NSWindow* nsWin = nil;
        if ([obj isKindOfClass:[NSWindow class]]) {
            nsWin = (NSWindow*)obj;
        } else if ([obj isKindOfClass:[NSView class]]) {
            nsWin = [(NSView*)obj window];
        }
        if (!nsWin) {
            return false;
        }
        [nsWin setCollectionBehavior:(NSWindowCollectionBehaviorCanJoinAllSpaces |
                                      NSWindowCollectionBehaviorFullScreenAuxiliary |
                                      NSWindowCollectionBehaviorStationary)];
        [nsWin setLevel:NSScreenSaverWindowLevel];
        return true;
    }

private:
    mutable std::mutex m_excludeMutex;
    std::unordered_set<uint64_t> m_excludedWindowIds;
};

}  // namespace

std::shared_ptr<janus::spi::IScreenCaptureBackend> createDefaultScreenCaptureBackend() {
    return std::make_shared<MacScreenCaptureBackend>();
}

}  // namespace janus::uikit::platform
