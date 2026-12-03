#pragma once

#include <QImage>
#include <QPoint>
#include <QPointF>

class QWidget;

namespace janus::uikit {

class ICanvasViewportService {
public:
    static constexpr const char* kInterfaceId = "janus.uikit.ICanvasViewportService";

    virtual ~ICanvasViewportService() = default;

    virtual QWidget* viewportWidget() const = 0;
    virtual QImage   displayedImage() const = 0;
    virtual QPointF  mapViewportToImage(const QPoint& viewportPos) const = 0;
};

}  // namespace janus::uikit
