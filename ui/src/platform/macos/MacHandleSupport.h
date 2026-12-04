#pragma once

#import <AppKit/AppKit.h>
#include "janus/spi/SpiTypes.h"

#include <QGuiApplication>
#include <QString>

#include <cstdint>

namespace janus::ui::platform {

inline bool isCocoaPlatformActive() {
    return QGuiApplication::instance()
        && QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0;
}

inline NSWindow* nsWindowFromHandle(const janus::spi::NativeWindowHandle& handle) {
    if (!isCocoaPlatformActive() || handle.handle <= 0x1000ULL) {
        return nil;
    }
    if (handle.kind != janus::spi::NativeWindowHandle::Kind::MacOsNSWindow
        && handle.kind != janus::spi::NativeWindowHandle::Kind::Win32Hwnd) {
        return nil;
    }
    id obj = (id)reinterpret_cast<void*>(static_cast<uintptr_t>(handle.handle));
    if ([obj isKindOfClass:[NSWindow class]]) {
        return (NSWindow*)obj;
    }
    if ([obj isKindOfClass:[NSView class]]) {
        return [(NSView*)obj window];
    }
    return nil;
}

inline NSView* nsViewFromHandle(const janus::spi::NativeWindowHandle& handle) {
    if (!isCocoaPlatformActive() || handle.handle <= 0x1000ULL) {
        return nil;
    }
    if (handle.kind != janus::spi::NativeWindowHandle::Kind::MacOsNSWindow
        && handle.kind != janus::spi::NativeWindowHandle::Kind::Win32Hwnd) {
        return nil;
    }
    id obj = (id)reinterpret_cast<void*>(static_cast<uintptr_t>(handle.handle));
    if ([obj isKindOfClass:[NSView class]]) {
        return (NSView*)obj;
    }
    if ([obj isKindOfClass:[NSWindow class]]) {
        return [(NSWindow*)obj contentView];
    }
    return nil;
}

inline bool isNativeTitleBarFusionEnabled() {
    if (qEnvironmentVariableIsSet("JANUS_MAC_NATIVE_TITLEBAR_FUSION")) {
        return qEnvironmentVariableIntValue("JANUS_MAC_NATIVE_TITLEBAR_FUSION") != 0;
    }
    return true;
}

}  // namespace janus::ui::platform
