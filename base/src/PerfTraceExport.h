#pragma once

#include "janus/base/PerfTrace.h"

namespace janus::base::perf_detail {
// Streaming conversion; the raw trace is never loaded as a whole.
void exportTrace(PerfReport& report, qint64 maxOutputBytes,
                 bool compressedTimeline = false) noexcept;
} // namespace janus::base::perf_detail
