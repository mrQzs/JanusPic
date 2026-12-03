#pragma once

#include "janus/core/janus_core_export.h"
#include <QImage>
#include <QSet>
#include <QString>
#include <QStringList>

namespace janus::core {

// Preserve non-pixel attributes when an operation creates a new image buffer:
// ICC colour space, physical resolution, device pixel ratio and text entries.
// Does not copy pixels, the indexed colour table, format, size or pixel offset.
// A caller using physical-pixel coordinates may override DPR after this call.
JANUS_CORE_API void copyImageAttributes(const QImage& source, QImage& target);

// Canonical 29 LibRaw RAW extensions (lowercase, without leading dot).
JANUS_CORE_API const QStringList& rawExtensions();
JANUS_CORE_API const QStringList& rawExtensionsUpper();
JANUS_CORE_API const QSet<QString>& rawExtensionSet();
JANUS_CORE_API bool isRawExtension(const QString& ext);

// Default supported image extensions (uppercase / lowercase fallbacks).
JANUS_CORE_API const QSet<QString>& defaultImageExtensionsUpper();
JANUS_CORE_API const QSet<QString>& commonBrowseImageExtensionsUpper();
JANUS_CORE_API const QSet<QString>& defaultFallbackExtensionsLower();

// Canonical path normalization key for deduplication across core and ui.
JANUS_CORE_API QString normalizePathKey(const QString& path);

} // namespace janus::core
