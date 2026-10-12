#pragma once

#include "janus/core/janus_core_export.h"
#include <QImage>

namespace janus::core {

// Preserve non-pixel attributes when an operation creates a new image buffer:
// ICC colour space, physical resolution, device pixel ratio and text entries.
// Does not copy pixels, the indexed colour table, format, size or pixel offset.
// A caller using physical-pixel coordinates may override DPR after this call.
JANUS_CORE_API void copyImageAttributes(const QImage& source, QImage& target);

} // namespace janus::core
