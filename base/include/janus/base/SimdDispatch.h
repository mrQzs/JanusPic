#pragma once

#include "janus/base/janus_base_export.h"

#include <cstdint>

namespace janus::base {

enum class SimdIsa : std::uint8_t {
    Scalar  = 0,
    Sse42   = 1,
    Avx2Fma = 2,
    Neon    = 3,
};

JANUS_BASE_API const char* simdIsaName(SimdIsa isa) noexcept;

// Highest SIMD tier supported by both the physical CPU and OS context-save state.
JANUS_BASE_API SimdIsa hardwareSimdIsa() noexcept;

// True if `isa` can be safely executed on the current machine.
JANUS_BASE_API bool isSimdIsaSupported(SimdIsa isa) noexcept;

// Effective SIMD tier after applying optional JANUS_FORCE_SIMD_ISA override
// or test-only scoped override. Cached lock-free (< 3 ns per call).
JANUS_BASE_API SimdIsa activeSimdIsa() noexcept;

// Pure boundary validators exposed for deterministic 1:1 negative unit testing.
JANUS_BASE_API SimdIsa resolveX86SimdIsaFromCpuid(std::uint32_t maxBasicLeaf,
                                                  std::uint32_t leaf1Ecx,
                                                  std::uint32_t leaf7Ebx,
                                                  std::uint64_t xcr0) noexcept;

JANUS_BASE_API SimdIsa resolveSimdIsaFromEnv(const char* envValue,
                                             SimdIsa hwIsa,
                                             bool* clampedOrInvalid = nullptr) noexcept;

// Test-only override hooks (clamped to isSimdIsaSupported so tests can never
// execute unsupported instructions). Returns previous active tier.
JANUS_BASE_API SimdIsa setSimdIsaOverrideForTest(SimdIsa requested) noexcept;
JANUS_BASE_API void clearSimdIsaOverrideForTest() noexcept;

class ScopedSimdIsaOverride final {
public:
    explicit ScopedSimdIsaOverride(SimdIsa requested) noexcept {
        setSimdIsaOverrideForTest(requested);
    }
    ~ScopedSimdIsaOverride() noexcept {
        clearSimdIsaOverrideForTest();
    }
    ScopedSimdIsaOverride(const ScopedSimdIsaOverride&) = delete;
    ScopedSimdIsaOverride& operator=(const ScopedSimdIsaOverride&) = delete;
};

}  // namespace janus::base
