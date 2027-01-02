#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <QuartzCore/QuartzCore.h>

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

struct MacScreenInfo {
    int32_t x = 0, y = 0, w = 0, h = 0;
    double dpr = 1.0;
    std::string name;
};

// ScreenCaptureKit completion handlers run on background queues; QGuiApplication
// / QScreen access there is a data race (and can deadlock against a blocked GUI
// thread). Snapshot everything on the calling (GUI) thread before going async.
std::vector<MacScreenInfo> snapshotScreenInfos() {
    std::vector<MacScreenInfo> out;
    if (!QGuiApplication::instance()) return out;
    const auto screens = QGuiApplication::screens();
    for (QScreen* scr : screens) {
        if (!scr) continue;
        const QRect g = scr->geometry();
        MacScreenInfo info;
        info.x = g.x();
        info.y = g.y();
        info.w = g.width();
        info.h = g.height();
        info.dpr = scr->devicePixelRatio() > 0.0 ? scr->devicePixelRatio() : 1.0;
        const QByteArray u = scr->name().toUtf8();
        info.name.assign(u.constData(), size_t(u.size()));
        out.push_back(std::move(info));
    }
    return out;
}

const MacScreenInfo* findScreenInfo(const std::vector<MacScreenInfo>& infos,
                                    int32_t x, int32_t y) {
    for (const auto& i : infos) {
        if (i.x == x && i.y == y) return &i;
    }
    return nullptr;
}

NSWindow* nsWindowFromSpiHandle(const janus::spi::NativeWindowHandle& window) {
    if (!isCocoaPlatformActive() || window.handle <= 0x1000ULL) return nil;
    id obj = (__bridge id)reinterpret_cast<void*>(static_cast<uintptr_t>(window.handle));
    if ([obj isKindOfClass:[NSWindow class]]) return (NSWindow*)obj;
    if ([obj isKindOfClass:[NSView class]]) return [(NSView*)obj window];
    return nil;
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
    const std::unordered_set<uint64_t>& excludedWindowIds,
    const std::unordered_set<uint64_t>& keepWindowIds,
    const std::vector<MacScreenInfo>& screenInfos) {
    auto state = std::make_shared<ScCaptureWait>();
    const auto excludedCopy = std::make_shared<std::unordered_set<uint64_t>>(excludedWindowIds);
    const auto keepCopy = std::make_shared<std::unordered_set<uint64_t>>(keepWindowIds);
    const auto infosCopy = std::make_shared<std::vector<MacScreenInfo>>(screenInfos);
    const pid_t selfPid = ::getpid();

    [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                               onScreenWindowsOnly:YES
                                                 completionHandler:^(SCShareableContent* content, NSError* error) {
        if (error || !content || content.displays.count == 0) {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->done = true;
            state->cv.notify_one();
            return;
        }

        // Exclude every window of our own process (menu fade remnants, the hidden
        // main window, helper overlays) except pins explicitly kept in the capture,
        // plus any window ids registered through setWindowExcludedFromCapture.
        NSMutableArray<SCWindow*>* excludedScWindows = [NSMutableArray array];
        for (SCWindow* w in content.windows) {
            const uint64_t wid = static_cast<uint64_t>(w.windowID);
            const bool own = w.owningApplication.processID == selfPid;
            if (excludedCopy->count(wid) > 0 || (own && keepCopy->count(wid) == 0)) {
                [excludedScWindows addObject:w];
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

            const int32_t dx = static_cast<int32_t>(std::llround(display.frame.origin.x));
            const int32_t dy = static_cast<int32_t>(std::llround(display.frame.origin.y));
            const MacScreenInfo* info = findScreenInfo(*infosCopy, dx, dy);
            const double scale = info ? info->dpr : 1.0;
            cfg.width = static_cast<size_t>(std::max<double>(1.0, std::llround(double(display.width) * scale)));
            cfg.height = static_cast<size_t>(std::max<double>(1.0, std::llround(double(display.height) * scale)));
            cfg.showsCursor = NO;

            [SCScreenshotManager captureImageWithFilter:filter
                                          configuration:cfg
                                      completionHandler:^(CGImageRef sampleBufferImage, NSError* /*capErr*/) {
                janus::spi::CapturedDisplayFrame frame;
                if (sampleBufferImage) {
                    frame.x = dx;
                    frame.y = dy;
                    frame.w = static_cast<int32_t>(display.width);
                    frame.h = static_cast<int32_t>(display.height);
                    frame.dpr = frame.w > 0
                        ? double(CGImageGetWidth(sampleBufferImage)) / double(frame.w)
                        : scale;
                    frame.pixels = pixelBufferFromCGImage(sampleBufferImage);
                    if (info) frame.name = info->name;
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

    // The handlers above run on ScreenCaptureKit's own background queues and
    // never touch Qt, so waiting on the calling thread cannot deadlock them.
    std::unique_lock<std::mutex> lock(state->mutex);
    state->cv.wait_for(lock, std::chrono::seconds(4), [&state] { return state->done; });
    return std::move(state->frames);
}

API_AVAILABLE(macos(14.0))
janus::spi::PixelBuffer captureWindowWithScreenCaptureKit(uint64_t nativeWindowId,
                                                          bool includeShadow,
                                                          double dpr) {
    struct WinWait {
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
        janus::spi::PixelBuffer pixels;
    };
    auto state = std::make_shared<WinWait>();
    const uint32_t targetId = static_cast<uint32_t>(nativeWindowId);
    const CGFloat scale = dpr > 0.0 ? dpr : 1.0;
    const BOOL ignoreShadows = includeShadow ? NO : YES;

    [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                               onScreenWindowsOnly:NO
                                                 completionHandler:^(SCShareableContent* content, NSError* error) {
        if (error || !content) {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->done = true;
            state->cv.notify_one();
            return;
        }
        SCWindow* target = nil;
        for (SCWindow* w in content.windows) {
            if (static_cast<uint32_t>(w.windowID) == targetId) {
                target = w;
                break;
            }
        }
        if (!target) {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->done = true;
            state->cv.notify_one();
            return;
        }
        SCContentFilter* filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:target];
        SCStreamConfiguration* cfg = [[SCStreamConfiguration alloc] init];
        cfg.width = static_cast<size_t>(std::max<double>(1.0, std::llround(target.frame.size.width * scale)));
        cfg.height = static_cast<size_t>(std::max<double>(1.0, std::llround(target.frame.size.height * scale)));
        cfg.showsCursor = NO;
        cfg.ignoreShadowsSingleWindow = ignoreShadows;
        [SCScreenshotManager captureImageWithFilter:filter
                                      configuration:cfg
                                  completionHandler:^(CGImageRef image, NSError* /*capErr*/) {
            if (image) state->pixels = pixelBufferFromCGImage(image);
            std::lock_guard<std::mutex> lock(state->mutex);
            state->done = true;
            state->cv.notify_one();
        }];
    }];
    std::unique_lock<std::mutex> lock(state->mutex);
    state->cv.wait_for(lock, std::chrono::seconds(4), [&state] { return state->done; });
    return std::move(state->pixels);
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

    bool requestCapturePermission() override {
        if (qEnvironmentVariableIntValue("JANUS_TEST_SCREEN_CAPTURE_DENIED") == 1) {
            return false;
        }
        if (!isCocoaPlatformActive()) {
            return hasCapturePermission();
        }
        // First call shows the system TCC prompt AND registers JanusPic in
        // System Settings > Privacy & Security > Screen Recording.
        return CGRequestScreenCaptureAccess();
    }

    void openSystemCapturePermissionSettings() override {
        if (!isCocoaPlatformActive()) {
            return;
        }
        @autoreleasepool {
            NSURL* url = [NSURL URLWithString:
                @"x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"];
            [[NSWorkspace sharedWorkspace] openURL:url];
        }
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
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 140000
        if (@available(macOS 14.0, *)) {
            // CGWindowListCreateImage is obsoleted in the macOS 15+ SDKs; prefer
            // SCScreenshotManager with a desktop-independent window filter.
            double dpr = 1.0;
            CFArrayRef list = CGWindowListCopyWindowInfo(
                kCGWindowListOptionIncludingWindow, static_cast<CGWindowID>(nativeWindowId));
            if (list) {
                NSArray* windows = CFBridgingRelease(list);
                NSDictionary* info = windows.firstObject;
                if ([info isKindOfClass:[NSDictionary class]]) {
                    NSDictionary* boundsDict = info[(id)kCGWindowBounds];
                    CGRect r = CGRectZero;
                    if (boundsDict && CGRectMakeWithDictionaryRepresentation(
                            (__bridge CFDictionaryRef)boundsDict, &r)) {
                        dpr = dprForPoint(static_cast<int32_t>(r.origin.x + r.size.width * 0.5),
                                          static_cast<int32_t>(r.origin.y + r.size.height * 0.5));
                    }
                }
            }
            auto pixels = captureWindowWithScreenCaptureKit(nativeWindowId, includeShadow, dpr);
            if (!pixels.empty()) {
                return pixels;
            }
        }
#endif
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
            if (excluded) {
                m_excludedWindowIds.insert(winNum);
                m_keepInCaptureIds.erase(winNum);
            } else {
                m_excludedWindowIds.erase(winNum);
                // Explicit "keep visible" (pins): exempt from own-process exclusion.
                m_keepInCaptureIds.insert(winNum);
            }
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
            std::unordered_set<uint64_t> keepSnapshot;
            {
                std::lock_guard<std::mutex> lock(m_excludeMutex);
                excludedSnapshot = m_excludedWindowIds;
                keepSnapshot = m_keepInCaptureIds;
            }
            auto frames = captureWithScreenCaptureKit(
                excludedSnapshot, keepSnapshot, snapshotScreenInfos());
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
                                              int32_t x,
                                              int32_t y,
                                              int32_t w,
                                              int32_t h) override {
        NSWindow* nsWin = nsWindowFromSpiHandle(window);
        if (!nsWin || w <= 0 || h <= 0) {
            return false;
        }
        if ([nsWin isKindOfClass:[NSPanel class]]) {
            [(NSPanel*)nsWin setHidesOnDeactivate:NO];
        }
        // Above the menu bar (NSMainMenuWindowLevel = 24) and the Dock.
        [nsWin setLevel:NSScreenSaverWindowLevel];
        [nsWin setCollectionBehavior:(NSWindowCollectionBehaviorCanJoinAllSpaces |
                                      NSWindowCollectionBehaviorFullScreenAuxiliary |
                                      NSWindowCollectionBehaviorStationary |
                                      NSWindowCollectionBehaviorIgnoresCycle)];
        // The mac backend reports logical (point) desktop bounds. Convert Qt's
        // top-left origin to Cocoa's bottom-left origin against the primary screen.
        NSScreen* primary = [NSScreen screens].firstObject;
        const CGFloat primaryH = primary ? primary.frame.size.height : 0.0;
        const NSRect frame = NSMakeRect(CGFloat(x), primaryH - CGFloat(y) - CGFloat(h),
                                        CGFloat(w), CGFloat(h));
        // setFrame:display: runs constrainFrameRect:toScreen:, which pushes the
        // window below the menu bar (25pt / 37pt notch). setContentSize followed
        // by setFrameOrigin bypasses the constraint so the frozen desktop frame
        // aligns 1:1 with screen (0,0) with zero offset.
        [nsWin setContentSize:frame.size];
        [nsWin setFrameOrigin:frame.origin];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
        [nsWin makeKeyAndOrderFront:nil];
        return true;
    }

    bool configurePersistentFloatingWindow(const janus::spi::NativeWindowHandle& window) override {
        NSWindow* nsWin = nsWindowFromSpiHandle(window);
        if (!nsWin) {
            return false;
        }
        if ([nsWin isKindOfClass:[NSPanel class]]) {
            [(NSPanel*)nsWin setHidesOnDeactivate:NO];
        }
        [nsWin setLevel:NSFloatingWindowLevel];
        [nsWin setCollectionBehavior:(NSWindowCollectionBehaviorCanJoinAllSpaces |
                                      NSWindowCollectionBehaviorFullScreenAuxiliary |
                                      NSWindowCollectionBehaviorStationary)];
        return true;
    }

    bool hideWindowForCapture(const janus::spi::NativeWindowHandle& window) override {
        NSWindow* nsWin = nsWindowFromSpiHandle(window);
        if (!nsWin) {
            return false;
        }
        [NSAnimationContext beginGrouping];
        [[NSAnimationContext currentContext] setDuration:0.0];
        [nsWin orderOut:nil];
        [NSAnimationContext endGrouping];
        [CATransaction flush];
        return true;
    }

private:
    mutable std::mutex m_excludeMutex;
    std::unordered_set<uint64_t> m_excludedWindowIds;
    std::unordered_set<uint64_t> m_keepInCaptureIds;
};

}  // namespace

std::shared_ptr<janus::spi::IScreenCaptureBackend> createDefaultScreenCaptureBackend() {
    return std::make_shared<MacScreenCaptureBackend>();
}

}  // namespace janus::uikit::platform
