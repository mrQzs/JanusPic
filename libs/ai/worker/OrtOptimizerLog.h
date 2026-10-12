#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace janus::ai::detail {

inline constexpr const char* kInpaintOptimizerLogEnvironment = "JANUS_PERF_INPAINT_ORT_OPTIMIZERS";
inline constexpr std::size_t kOptimizerLogMaxBytes = 512;
inline constexpr std::size_t kOptimizerNameMaxBytes = 96;

constexpr bool optimizerObservationEnabled(int protocol, bool diagnostics,
                                          std::string_view flag) noexcept {
    return protocol == 3 && diagnostics && flag == "1";
}

// Stable unsigned FNV-1a32, represented exactly by JSON numbers. The offline
// source-derived dictionary must reject collisions and preserve unknown IDs.
constexpr std::uint32_t optimizerNameId(std::string_view name) noexcept {
    std::uint32_t value = 2166136261u;
    for (const unsigned char ch : name) value = (value ^ ch) * 16777619u;
    return value;
}

enum class OptimizerLogKind { Ignored, Begin, ImplEnd, StepBegin, StepEnd, OuterLoop, Invalid, Truncated, Milestone, ExecutionFallback };
// Stable IDs for exact ORT 1.31 LOGS messages. These are observed boundaries,
// not independently timed functions: in particular the last interval also
// includes kernel creation, optional prepacking and final session bookkeeping.
enum class SessionMilestone {
    None = 0, Initializing = 1, NameMappingBegin = 2, NameMappingEnd = 3,
    DevicePartition = 4, InitializedTensorsBegin = 5,
    InitializedTensorsEnd = 6, Initialized = 7
};
struct OptimizerLogEvent {
    OptimizerLogKind kind = OptimizerLogKind::Ignored;
    std::uint32_t nameId = 0;
    int step = 0;
    int level = 0;
    bool modified = false;
    bool succeeded = false;
    SessionMilestone milestone = SessionMilestone::None;
};

namespace optimizer_log {
inline bool consume(std::string_view& text, std::string_view prefix) noexcept {
    if (text.substr(0, prefix.size()) != prefix) return false;
    text.remove_prefix(prefix.size());
    return true;
}
inline bool number(std::string_view& text, int& value) noexcept {
    value = 0;
    std::size_t count = 0;
    while (count < text.size() && text[count] >= '0' && text[count] <= '9') {
        if (count == 6) return false;
        value = value * 10 + text[count++] - '0';
    }
    text.remove_prefix(count);
    return count != 0;
}
inline bool validName(std::string_view name) noexcept {
    if (name.empty() || name.size() > kOptimizerNameMaxBytes) return false;
    for (const char ch : name)
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
              || (ch >= '0' && ch <= '9') || ch == '_')) return false;
    return true;
}
} // namespace optimizer_log

// Accept only audited ORT 1.31 control-message grammars. Never retain/emit the
// message text: other ORT logs can include model names or filesystem paths.
inline OptimizerLogEvent parseOptimizerLog(const char* message) noexcept {
    using namespace optimizer_log;
    if (!message) return {};
    std::size_t length = 0;
    while (length < kOptimizerLogMaxBytes && message[length]) ++length;
    if (length == kOptimizerLogMaxBytes) return {OptimizerLogKind::Truncated};
    std::string_view text(message, length);
    if (text == "Failed to create the inter-op thread pool for the parallel executor, setting ExecutionMode to SEQUENTIAL")
        return {OptimizerLogKind::ExecutionFallback};
    // Do not accept prefixes: neighboring ORT logs contain graph/node names.
    constexpr std::array<std::string_view, 7> milestones{
        "Initializing session.", "SaveMLValueNameIndexMapping",
        "Done saving OrtValue mappings.", "Use DeviceBasedPartition as default",
        "Saving initialized tensors.", "Done saving initialized tensors",
        "Session successfully initialized."
    };
    for (std::size_t i = 0; i < milestones.size(); ++i) {
        if (text == milestones[i]) {
            OptimizerLogEvent event{OptimizerLogKind::Milestone};
            event.milestone = static_cast<SessionMilestone>(i + 1);
            return event;
        }
    }
    OptimizerLogEvent result{OptimizerLogKind::Invalid};
    if (consume(text, "Applying graph transformer ")) {
        const auto end = text.find(" on step ");
        if (end == std::string_view::npos || !validName(text.substr(0, end))) return result;
        result.nameId = optimizerNameId(text.substr(0, end));
        text.remove_prefix(end + 9);
        if (!number(text, result.step) || result.step <= 0 || text != ".") return result;
        result.kind = OptimizerLogKind::Begin;
    } else if (consume(text, "GraphTransformer ")) {
        const auto end = text.find(" modified: ");
        if (end == std::string_view::npos || !validName(text.substr(0, end))) return result;
        result.nameId = optimizerNameId(text.substr(0, end));
        text.remove_prefix(end + 11);
        if (text.empty() || (text.front() != '0' && text.front() != '1')) return result;
        result.modified = text.front() == '1';
        text.remove_prefix(1);
        if (!consume(text, " with status: ") || text.empty()) return result;
        result.succeeded = text == "OK";
        result.kind = OptimizerLogKind::ImplEnd;
    } else if (consume(text, "Graph transformer step ")) {
        int totalSteps = 0;
        if (!number(text, result.step) || !consume(text, " of ") || !number(text, totalSteps)
            || !consume(text, " for level ") || !number(text, result.level)
            || result.step <= 0 || totalSteps < result.step) return result;
        if (text == " started.") result.kind = OptimizerLogKind::StepBegin;
        else if (consume(text, " completed. graph_changed: ") && (text == "0." || text == "1.")) {
            result.modified = text == "1.";
            result.kind = OptimizerLogKind::StepEnd;
        }
    } else if (consume(text, "Running graph optimizations in loop ")) {
        if (!number(text, result.step) || !consume(text, " time/s (Graph Optimizations Loop Level : ")
            || !number(text, result.level) || text != ")" || result.step <= 0) return result;
        result.kind = OptimizerLogKind::OuterLoop;
    } else result.kind = OptimizerLogKind::Ignored;
    return result;
}

struct OptimizerLogFrame {
    std::uint32_t nameId = 0;
    std::uint64_t operationId = 0;
    std::uint64_t parentId = 0;
};
class OptimizerLogStack final {
public:
    static constexpr std::size_t capacity = 8;
    bool push(OptimizerLogFrame frame) noexcept {
        // Once overflow occurs, ambiguous repeated names cannot be safely
        // paired. Keep all unresolved frames for the final incomplete marker.
        if (m_poisoned || m_size == capacity) { m_poisoned = true; return false; }
        m_frames[m_size++] = frame;
        return true;
    }
    std::optional<OptimizerLogFrame> pop(std::uint32_t nameId) noexcept {
        if (m_poisoned || !m_size || m_frames[m_size - 1].nameId != nameId) return {};
        return m_frames[--m_size];
    }
    std::size_t size() const noexcept { return m_size; }
private:
    std::array<OptimizerLogFrame, capacity> m_frames{};
    std::size_t m_size = 0;
    bool m_poisoned = false;
};

} // namespace janus::ai::detail
