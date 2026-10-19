#pragma once

#include <QImage>
#include <QWidget>
#include <QString>
#include <memory>

#include "janus/ui/janus_ui_export.h"

namespace janus::ui {

// A deliberately isolated QRhiWidget host for residency experiments.  The
// wrapper keeps QRhi types out of the janus-ui public header and is not wired
// into ImageView/MainWindow yet.  The default Null backend gives tests a
// deterministic upload/readback path without requiring a graphics device.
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
        GpuResident,
        DeviceLost,
    };
    Q_ENUM(ResidencyState)

    enum class ReadbackSource {
        None,
        CpuFallback,
        GpuResident,
    };
    Q_ENUM(ReadbackSource)

    struct ReadbackResult {
        ReadbackSource source = ReadbackSource::None;
        QImage image;
        QString error;
        bool succeeded() const noexcept { return !image.isNull(); }
    };

    explicit RhiResidencyWidget(QWidget *parent = nullptr);
    ~RhiResidencyWidget() override;

    Backend backend() const noexcept;
    void setBackend(Backend backend);

    // Uploads one RGBA8 tile to the isolated host.  A CPU copy is retained so
    // device loss/releaseResources always has a bounded fallback.
    void setTile(const QImage &tile);
    QImage cpuTile() const;
    ReadbackResult readbackTile() const;

    ResidencyState residencyState() const noexcept;
    quint64 generation() const noexcept;

signals:
    void residencyStateChanged(ResidencyState state);
    void tileUploaded(quint64 generation);
    void deviceResetToCpu();

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace janus::ui
