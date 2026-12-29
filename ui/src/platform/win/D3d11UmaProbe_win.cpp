#include "../../UmaImageAllocator.h"

#if defined(_WIN32) && defined(JANUS_ENABLE_QRHI_WIDGET)
#include <rhi/qrhi_platform.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11_3.h>

namespace janus::ui {

bool probeRhiUnifiedMemory(QRhi *rhi) noexcept {
    if (!rhi) return false;
    const auto driver = rhi->driverInfo();
    if (driver.deviceType == QRhiDriverInfo::CpuDevice) return false;
    if (rhi->backend() == QRhi::D3D11) {
        if (const auto *nh = static_cast<const QRhiD3D11NativeHandles *>(rhi->nativeHandles());
            nh && nh->dev) {
            auto *device = static_cast<ID3D11Device *>(nh->dev);
            D3D11_FEATURE_DATA_D3D11_OPTIONS2 opts2{};
            const HRESULT hr = device->CheckFeatureSupport(
                D3D11_FEATURE_D3D11_OPTIONS2, &opts2, sizeof(opts2));
            if (SUCCEEDED(hr))
                return opts2.UnifiedMemoryArchitecture != FALSE;
        }
    }
    return driver.deviceType == QRhiDriverInfo::IntegratedDevice;
}

}  // namespace janus::ui
#endif
