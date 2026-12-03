#include "WicRuntime.h"

#include <objbase.h>
#include <wincodec.h>

namespace janus::core::wic {

bool ComCallGuard::usable() const noexcept {
    return m_scope.usable();
}

Microsoft::WRL::ComPtr<IWICImagingFactory> createFactory() {
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    (void)CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                           CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    return factory;
}

}  // namespace janus::core::wic
