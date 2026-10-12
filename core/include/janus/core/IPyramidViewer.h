#pragma once

#include "janus/core/janus_core_export.h"

#include <QPointF>
#include <QSize>

namespace janus::core {

// View geometry shared by the pixmap and asynchronous pyramid tile renderers.
//
// Note: intentionally NOT JANUS_CORE_API. This is a pure abstract interface
// implemented outside janus-core (currently janus-ui's ImageView) and consumed
// only through its vtable, so no symbols need to be exported from the core DLL.
// Marking it dllexport would demand core emit a ctor/dtor/vtable it never does
// (nothing in core implements it), breaking the link in every consumer DLL.
class IPyramidViewer {
public:
    virtual ~IPyramidViewer() = default;

    virtual QSize   imageSize() const noexcept = 0;
    virtual qreal   zoom() const noexcept = 0;
    virtual void    setZoom(qreal factor) = 0;
    virtual QPointF center() const noexcept = 0;
    virtual void    setCenter(QPointF pt) = 0;
};

}  // namespace janus::core
