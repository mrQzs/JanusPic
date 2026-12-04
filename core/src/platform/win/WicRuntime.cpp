#include "WicRuntime.h"

#include <objbase.h>
#include <wincodec.h>

namespace janus::core::wic {

ComCallGuard::ComCallGuard() noexcept
    : m_hr(static_cast<long>(::CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}

ComCallGuard::~ComCallGuard() {
    if (m_hr == S_OK || m_hr == S_FALSE) {
        ::CoUninitialize();
    }
}

bool ComCallGuard::usable() const noexcept {
    return m_hr == S_OK || m_hr == S_FALSE || m_hr == RPC_E_CHANGED_MODE;
}

Microsoft::WRL::ComPtr<IWICImagingFactory> createFactory() {
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    (void)CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                           CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    return factory;
}

}  // namespace janus::core::wic
