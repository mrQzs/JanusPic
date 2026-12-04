#pragma once

#include "janus/core/IImagePyramid.h"
#include <QString>

namespace janus::core {
struct TiffPage {
    quint64 offset = 0;
    QSize size;
    std::shared_ptr<const IImagePyramid> pyramid;
};

// Header-only indexing: no image pixels are decoded. An empty result denotes
// an invalid index or an unavailable first-page codec. Reduced IFDs are levels,
// not document pages; unsupported pixel layouts retain their full-frame path.
JANUS_CORE_API QList<TiffPage> indexTiffPages(const QString& path);
} // namespace janus::core
