#include "janus/base/SimdDispatch.h"

#include <atomic>
#include <cstdlib>
#include <cstring>

#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#elif defined(__x86_64__)
#include <cpuid.h>
#endif

namespace janus::base {

namespace {

constexpr std::uint8_t kNoOverride = 0xFFu;
std::atomic<std::uint8_t> g_testOverride{kNoOverride};

bool asciiEqualsIgnoreCase(const char* a, const char* b) noexcept {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

bool tierSupportedUnderHardware(SimdIsa candidate, SimdIsa hw) noexcept {
    if (candidate == SimdIsa::Scalar) return true;
    if (candidate == hw) return true;
    // On x86_64, Avx2Fma strictly implies Sse42.
    if (hw == SimdIsa::Avx2Fma && candidate == SimdIsa::Sse42) return true;
    return false;
}

SimdIsa detectHardwareSimdIsa() noexcept {
#if defined(_MSC_VER) && defined(_M_X64)
    int info[4] = {};
    __cpuid(info, 0);
    const auto maxBasic = static_cast<std::uint32_t>(info[0]);
    if (maxBasic < 1u) return SimdIsa::Scalar;

    __cpuidex(info, 1, 0);
    const auto leaf1Ecx = static_cast<std::uint32_t>(info[2]);

    std::uint64_t xcr0 = 0;
    // Bit 27 = OSXSAVE: OS has enabled XGETBV and XMM/YMM context management.
    if ((leaf1Ecx & (1u << 27)) != 0u) {
        xcr0 = _xgetbv(0);
    }

    std::uint32_t leaf7Ebx = 0;
    if (maxBasic >= 7u) {
        __cpuidex(info, 7, 0);
        leaf7Ebx = static_cast<std::uint32_t>(info[1]);
    }
    return resolveX86SimdIsaFromCpuid(maxBasic, leaf1Ecx, leaf7Ebx, xcr0);
#elif defined(__x86_64__)
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    const unsigned int maxBasic = __get_cpuid_max(0, nullptr);
    if (maxBasic < 1u) return SimdIsa::Scalar;

    __cpuid_count(1, 0, eax, ebx, ecx, edx);
    const auto leaf1Ecx = static_cast<std::uint32_t>(ecx);

    std::uint64_t xcr0 = 0;
    if ((leaf1Ecx & (1u << 27)) != 0u) {
        std::uint32_t xcr0Lo = 0;
        std::uint32_t xcr0Hi = 0;
        // Inline xgetbv avoids requiring -mxsave on this baseline TU.
        __asm__ volatile("xgetbv" : "=a"(xcr0Lo), "=d"(xcr0Hi) : "c"(0));
        xcr0 = (static_cast<std::uint64_t>(xcr0Hi) << 32) | xcr0Lo;
    }

    std::uint32_t leaf7Ebx = 0;
    if (maxBasic >= 7u) {
        __cpuid_count(7, 0, eax, ebx, ecx, edx);
        leaf7Ebx = static_cast<std::uint32_t>(ebx);
    }
    return resolveX86SimdIsaFromCpuid(maxBasic, leaf1Ecx, leaf7Ebx, xcr0);
#elif defined(__aarch64__) || defined(_M_ARM64)
    return SimdIsa::Neon;
#else
    return SimdIsa::Scalar;
#endif
}

SimdIsa detectDefaultActiveSimdIsa() noexcept {
    const SimdIsa hw = hardwareSimdIsa();
    const char* env = std::getenv("JANUS_FORCE_SIMD_ISA");
    return resolveSimdIsaFromEnv(env, hw, nullptr);
}

}  // namespace

const char* simdIsaName(SimdIsa isa) noexcept {
    switch (isa) {
    case SimdIsa::Scalar:  return "scalar";
    case SimdIsa::Sse42:   return "sse42";
    case SimdIsa::Avx2Fma: return "avx2";
    case SimdIsa::Neon:    return "neon";
    }
    return "scalar";
}

SimdIsa resolveX86SimdIsaFromCpuid(std::uint32_t maxBasicLeaf,
                                   std::uint32_t leaf1Ecx,
                                   std::uint32_t leaf7Ebx,
                                   std::uint64_t xcr0) noexcept {
    if (maxBasicLeaf < 1u) return SimdIsa::Scalar;

    constexpr std::uint32_t kEcxFma     = 1u << 12;
    constexpr std::uint32_t kEcxSse41   = 1u << 19;
    constexpr std::uint32_t kEcxSse42   = 1u << 20;
    constexpr std::uint32_t kEcxOsxsave = 1u << 27;
    constexpr std::uint32_t kEcxAvx     = 1u << 28;
    constexpr std::uint32_t kEbxAvx2    = 1u << 5;
    constexpr std::uint64_t kXcr0XmmYmm = 0x6ULL;  // XCR0[1]=SSE, XCR0[2]=YMM

    const bool hasSse42 = (leaf1Ecx & (kEcxSse41 | kEcxSse42)) == (kEcxSse41 | kEcxSse42);
    if (!hasSse42) return SimdIsa::Scalar;

    const bool hasAvx2Hw = maxBasicLeaf >= 7u
        && (leaf1Ecx & (kEcxOsxsave | kEcxAvx | kEcxFma)) == (kEcxOsxsave | kEcxAvx | kEcxFma)
        && (leaf7Ebx & kEbxAvx2) != 0u
        && (xcr0 & kXcr0XmmYmm) == kXcr0XmmYmm;
    return hasAvx2Hw ? SimdIsa::Avx2Fma : SimdIsa::Sse42;
}

SimdIsa resolveSimdIsaFromEnv(const char* envValue,
                              SimdIsa hwIsa,
                              bool* clampedOrInvalid) noexcept {
    if (clampedOrInvalid) *clampedOrInvalid = false;
    if (!envValue || envValue[0] == '\0' || asciiEqualsIgnoreCase(envValue, "auto")) {
        return hwIsa;
    }

    SimdIsa parsed = hwIsa;
    bool valid = true;
    if (asciiEqualsIgnoreCase(envValue, "scalar") || asciiEqualsIgnoreCase(envValue, "none")) {
        parsed = SimdIsa::Scalar;
    } else if (asciiEqualsIgnoreCase(envValue, "sse42") || asciiEqualsIgnoreCase(envValue, "sse4.2")) {
        parsed = SimdIsa::Sse42;
    } else if (asciiEqualsIgnoreCase(envValue, "avx2") || asciiEqualsIgnoreCase(envValue, "avx2fma")) {
        parsed = SimdIsa::Avx2Fma;
    } else if (asciiEqualsIgnoreCase(envValue, "neon") || asciiEqualsIgnoreCase(envValue, "asimd")) {
        parsed = SimdIsa::Neon;
    } else {
        valid = false;
    }

    if (!valid) {
        if (clampedOrInvalid) *clampedOrInvalid = true;
        return hwIsa;
    }
    if (!tierSupportedUnderHardware(parsed, hwIsa)) {
        if (clampedOrInvalid) *clampedOrInvalid = true;
        return hwIsa;
    }
    return parsed;
}

SimdIsa hardwareSimdIsa() noexcept {
    static const SimdIsa kHw = detectHardwareSimdIsa();
    return kHw;
}

bool isSimdIsaSupported(SimdIsa isa) noexcept {
    return tierSupportedUnderHardware(isa, hardwareSimdIsa());
}

SimdIsa activeSimdIsa() noexcept {
    const std::uint8_t ov = g_testOverride.load(std::memory_order_relaxed);
    if (ov != kNoOverride) {
        return static_cast<SimdIsa>(ov);
    }
    static const SimdIsa kDefault = detectDefaultActiveSimdIsa();
    return kDefault;
}

SimdIsa setSimdIsaOverrideForTest(SimdIsa requested) noexcept {
    const SimdIsa prev = activeSimdIsa();
    const SimdIsa safe = isSimdIsaSupported(requested) ? requested : hardwareSimdIsa();
    g_testOverride.store(static_cast<std::uint8_t>(safe), std::memory_order_relaxed);
    return prev;
}

void clearSimdIsaOverrideForTest() noexcept {
    g_testOverride.store(kNoOverride, std::memory_order_relaxed);
}

}  // namespace janus::base
