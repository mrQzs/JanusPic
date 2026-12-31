#pragma once

#include "janus/spi/SpiTypes.h"
#include "janus/uikit/janus_uikit_export.h"

#include <cstdint>
#include <memory>

namespace janus::uikit::platform {

struct MonitorHdrInfo {
    bool  isHdr = false;
    float sdrWhiteMultiplier = 1.0f; // SDRWhiteLevel / 1000.0f (80 nits * multiplier = SDR white)
};

// Clean-room Apache-2.0 Windows.Graphics.Capture + DXGI Desktop Duplication engine.
// Supports HDR scRGB (FP16) -> sRGB tonemapping, single-window capture, and 15s idle auto-release.
class JANUS_UI_KIT_API WgcCaptureEngineWin final {
public:
    WgcCaptureEngineWin();
    ~WgcCaptureEngineWin();

    WgcCaptureEngineWin(const WgcCaptureEngineWin&) = delete;
    WgcCaptureEngineWin& operator=(const WgcCaptureEngineWin&) = delete;

    static MonitorHdrInfo queryMonitorHdrInfo(uintptr_t hmonitorHandle) noexcept;

    // Attempts Windows.Graphics.Capture first, then DXGI Desktop Duplication on SDR monitors.
    // Returns empty PixelBuffer on failure/timeout so caller can cleanly fall back to GDI.
    janus::spi::PixelBuffer captureMonitor(uintptr_t hmonitorHandle);

    // Captures a single top-level HWND into a straight RGBA8888 buffer (without background desktop).
    janus::spi::PixelBuffer captureWindow(uintptr_t hwndHandle);

    // Immediately closes active GraphicsCaptureSession / frame pools so DWM never
    // retains a live screen-recording border, while keeping the lightweight D3D11
    // device warm until the idle timeout expires.
    void closeActiveSessions() noexcept;

    // Releases cached D3D11 / WGC / DXGI resources when idle timeout expires.
    void releaseIdleResources() noexcept;

    // Active cached monitor capture sessions and D3D11 device state (for diagnostics & tests).
    size_t activeMonitorSessionCount() const noexcept;
    bool hasCachedDevice() const noexcept;

    // Milliseconds elapsed since the last capture call (UINT64_MAX when already released).
    uint64_t idleElapsedMs() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace janus::uikit::platform
