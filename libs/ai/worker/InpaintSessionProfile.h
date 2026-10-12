#pragma once

#include <onnxruntime_c_api.h>
#include <QByteArray>

namespace janus::ai::detail {

inline constexpr const char* kInpaintSessionProfileEnvironment =
    "JANUS_PERF_INPAINT_SESSION_PROFILE";

// Values are also emitted as ai.inpaint.session_profile. Model bytes never
// change. Inpainting uses the measured parallel+inter-op-2 strategy by default;
// the other protocols retain sequential+1. The older graph/prepack experiments
// keep their original sequential settings so their identities remain stable.
enum class InpaintSessionProfile {
    Invalid = -1,
    Default = 0,
    Extended = 1,
    Basic = 2,
    NoPrepacking = 3,
    ParallelMinimal = 4,
    SequentialBaseline = 5,
};

struct InpaintSessionConfig {
    InpaintSessionProfile profile = InpaintSessionProfile::Default;
    GraphOptimizationLevel graphLevel = ORT_ENABLE_ALL;
    bool disablePrepacking = false;
    ExecutionMode executionMode = ORT_SEQUENTIAL;
    int interOpThreads = 1;

    bool valid() const noexcept { return profile != InpaintSessionProfile::Invalid; }
};

inline InpaintSessionConfig selectInpaintSessionProfile(
    int protocol, bool diagnosticsEnabled, const QByteArray& value) {
    // A stale experiment environment must not affect everyday inference or
    // either of the other model protocols, including an invalid value.
    const InpaintSessionConfig defaults = protocol == 3
        ? InpaintSessionConfig{InpaintSessionProfile::Default, ORT_ENABLE_ALL, false, ORT_PARALLEL, 2}
        : InpaintSessionConfig{};
    if (!diagnosticsEnabled || protocol != 3 || value.isEmpty() || value == "default")
        return defaults;
    if (value == "extended")
        return {InpaintSessionProfile::Extended, ORT_ENABLE_EXTENDED, false};
    if (value == "basic")
        return {InpaintSessionProfile::Basic, ORT_ENABLE_BASIC, false};
    if (value == "no-prepacking")
        return {InpaintSessionProfile::NoPrepacking, ORT_ENABLE_ALL, true};
    if (value == "parallel-minimal")
        return {InpaintSessionProfile::ParallelMinimal, ORT_ENABLE_ALL, false, ORT_PARALLEL, 2};
    if (value == "sequential-baseline")
        return {InpaintSessionProfile::SequentialBaseline, ORT_ENABLE_ALL, false, ORT_SEQUENTIAL, 1};
    return {InpaintSessionProfile::Invalid, ORT_ENABLE_ALL, false};
}

} // namespace janus::ai::detail
