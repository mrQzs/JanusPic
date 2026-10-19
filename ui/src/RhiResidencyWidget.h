#pragma once

#include <QImage>
#include <QColor>
#include <QTransform>
#include <QWidget>
#include <QString>
#include <memory>

#include "janus/ui/janus_ui_export.h"

namespace janus::ui {

// A QRhi texture renderer. Backend
// textures can belong to a software device; hardwareAccelerated() distinguishes
// hardware adapters from Null/WARP. Null is useful for resource tests.
class JANUS_UI_API RhiResidencyWidget final : public QWidget {
    Q_OBJECT
public:
    enum class Backend {
        Null,
        OpenGL,
        Metal,
        Vulkan,
        Direct3D11,
        Direct3D12,
    };
    Q_ENUM(Backend)

    enum class ResidencyState {
        CpuFallback,
        UploadPending,
        TextureResident,
        DeviceLost,
    };
    Q_ENUM(ResidencyState)

    enum class ReadbackSource {
        None,
        CpuFallback,
        RhiTexture,
    };
    Q_ENUM(ReadbackSource)

    struct ReadbackResult {
        enum class Status { Completed, Canceled, Failed };
        ReadbackSource source = ReadbackSource::None;
        QImage image;
        QString error;
        Status status = Status::Failed;
        bool succeeded() const noexcept { return status == Status::Completed && !image.isNull(); }
    };

    explicit RhiResidencyWidget(QWidget *parent = nullptr);
    ~RhiResidencyWidget() override;

    Backend backend() const noexcept;
    // Backend selection is only permitted before initialization/showing.
    bool setBackend(Backend backend);
    QString activeBackendName() const;
    QString adapterName() const;
    bool hardwareAccelerated() const noexcept;

    // Conservative admission bounds for one RGBA8 source texture. The 64 MiB
    // bound excludes the retained CPU source and Qt's viewport render targets.
    // Before device initialization the dimension limit is conservatively 8192;
    // afterward it is capped by the actual device's texture limit too.
    static qint64 maximumSourceBytes() noexcept;
    int maximumTextureDimension() const noexcept;
    bool supportsSourceSize(const QSize &size) const noexcept;

    // Uploads one RGBA8 tile. A CPU copy is retained for resource-loss recovery;
    // GPU-only image ownership and high-depth rendering are later integration.
    void setTile(const QImage &tile);
    // Source pixels -> this widget's logical coordinates (no DPR multiplier).
    // Only finite, float-representable invertible affine transforms are accepted; invalid input
    // leaves the previous presentation unchanged. Default is aspect-fit.
    bool setSourceToViewportTransform(const QTransform &transform);
    void resetSourceToViewportTransform();
    quint64 presentationRevision() const noexcept;
    // Default QRhiWidget composition punches a hole in its raster parent.
    // Production therefore renders the parent's stage/checker colors here,
    // leaving ordinary QWidget overlays above the image. Checker coordinates
    // are logical viewport coordinates and the caller owns their shared style.
    // Colors are made opaque; checker is confined to the transformed image.
    void setCanvasBackground(const QColor &stage, bool checkerEnabled,
                             const QColor &checkerA, const QColor &checkerB,
                             qreal checkerSide, const QPointF &checkerOrigin = {});
    void resetCanvasBackground();
    QImage cpuTile() const;
    ReadbackResult readbackTile() const;
    // Completion is asynchronous through the event loop. QRhiWidget itself
    // ends an offscreen frame per paint and can wait for the GPU internally;
    // this API does not promise overlapped/nonblocking GPU transfers.
    // Hidden/uninitialized widgets return an explicit CPU fallback.
    quint64 requestReadback();
    void cancelReadback(quint64 requestId);
    int pendingReadbackCount() const noexcept;
    // Actual output of an initialized visible widget, for snapshots/validation
    // (empty while hidden). Synchronous, not the source-image export API above.
    QImage grabRenderedImage();

    ResidencyState residencyState() const noexcept;
    quint64 generation() const noexcept;

signals:
    void residencyStateChanged(ResidencyState state);
    void tileUploaded(quint64 generation);
    // Queued after the top-level has actually submitted a composition frame.
    // Captured IDs identify the rendered source/presentation; stale deliveries
    // are discarded after a source, transform, background, or size change.
    void frameSubmitted(quint64 generation, quint64 presentationRevision);
    void renderFailed(quint64 generation, const QString &reason);
    void deviceResetToCpu();
    void readbackFinished(quint64 requestId, quint64 generation, const ReadbackResult &result);

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace janus::ui

Q_DECLARE_METATYPE(janus::ui::RhiResidencyWidget::ReadbackResult)
