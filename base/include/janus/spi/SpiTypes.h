#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace janus::spi {

enum class PixelFormat : uint8_t {
    Unknown = 0,
    Rgba8888,       // Non-premultiplied RGBA 8-bit/ch
    Bgra8888,       // Little-endian ARGB32 / BGRA8888
    Rgba16Unorm,    // 16-bit unsigned normalized
    Rgba16Float,    // IEEE 754 half-float (HDR/EXR)
    Rgba32Float     // 32-bit float
};

struct PixelBuffer {
    uint32_t             width = 0;
    uint32_t             height = 0;
    uint32_t             strideBytes = 0;
    PixelFormat          format = PixelFormat::Unknown;
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> iccProfile;

    [[nodiscard]] bool empty() const noexcept {
        return width == 0 || height == 0 || bytes.empty();
    }
};

struct PixelBufferView {
    uint32_t                 width = 0;
    uint32_t                 height = 0;
    uint32_t                 strideBytes = 0;
    PixelFormat              format = PixelFormat::Unknown;
    std::span<const uint8_t> bytes;
};

struct NativeWindowHandle {
    enum class Kind : uint8_t {
        None,
        Win32Hwnd,
        MacOsNSWindow,
        X11Window,
        WaylandSurface,
        HarmonyXComponent
    };
    Kind     kind = Kind::None;
    uint64_t handle = 0;       // HWND / NSWindow* / XID / wl_surface* / OH_NativeXComponent*
    uint64_t displayConn = 0;  // Display* / wl_display* (optional)
};

} // namespace janus::spi
