#pragma once

#include "janus/core/janus_core_export.h"

#include <wrl/client.h>

struct IWICImagingFactory;

namespace janus::core::wic {

// Call-scoped COM MTA guard without TLS or cross-layer private header dependencies.
class JANUS_CORE_API ComCallGuard {
public:
    ComCallGuard() noexcept;
    ~ComCallGuard();
    ComCallGuard(const ComCallGuard&)            = delete;
    ComCallGuard& operator=(const ComCallGuard&) = delete;

    bool usable() const noexcept;

private:
    long m_hr = 0;
};

JANUS_CORE_API Microsoft::WRL::ComPtr<IWICImagingFactory> createFactory();

}  // namespace janus::core::wic
