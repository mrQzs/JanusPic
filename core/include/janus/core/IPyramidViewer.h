#pragma once

#include "janus/core/janus_core_export.h"

#include <QPointF>
#include <QSize>

namespace janus::core {

// Skeleton interface — the actual pyramid renderer + LRU tile cache are
// future work (see docs §2.1 "渲染引擎"). The interface is declared now so
// the rest of the system can depend on it without churning.
class JANUS_CORE_API IPyramidViewer {
public:
    virtual ~IPyramidViewer() = default;

    virtual QSize   imageSize() const noexcept = 0;
    virtual qreal   zoom() const noexcept = 0;
    virtual void    setZoom(qreal factor) = 0;
    virtual QPointF center() const noexcept = 0;
    virtual void    setCenter(QPointF pt) = 0;
};

}  // namespace janus::core
