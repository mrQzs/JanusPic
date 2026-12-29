#pragma once

#include <QByteArray>
#include <QImage>
#include <QWidget>
#include <memory>

namespace janus::uikit {

// Parametric + 1D-curve real-time GPU color grading descriptor evaluated at 120Hz
// directly inside QRhi residency.frag without re-uploading source textures.
struct GpuLiveGradingParams {
    bool  enabled        = false;
    bool  curveEnabled   = false;
    int   viewMode       = 2;     // 0 = Before (ungraded), 1 = Split (left raw / right graded), 2 = After
    float splitRatio     = 0.5f;
    bool  clipOverlay    = false;

    float rGain          = 1.0f;
    float gGain          = 1.0f;
    float bGain          = 1.0f;
    float brightnessBias = 0.0f;

    float highlights     = 0.0f;
    float shadows        = 0.0f;
    float whites         = 0.0f;
    float blacks         = 0.0f;

    float contrast       = 1.0f;
    float saturation     = 1.0f;
    float vibrance       = 0.0f;
    float invGamma       = 1.0f;

    // Optional 256x1 RGBA16F (256 * 4 * sizeof(qfloat16) = 2048 bytes) tone curve LUT
    // where R, G, B hold composed channel curves (curveChannel(curveRgb(x))).
    QByteArray curveRgba16f;
};

class IGpuGradingPreviewCanvas {
public:
    virtual ~IGpuGradingPreviewCanvas() = default;
    virtual QWidget* widget() = 0;
    virtual bool isHardwareReady() const noexcept = 0;
    virtual void setSourceImage(const QImage& source) = 0;
    virtual void setGradingParams(const GpuLiveGradingParams& params) = 0;
};

class IGpuGradingPreviewService {
public:
    static constexpr const char* kInterfaceId = "janus.uikit.IGpuGradingPreviewService";

    virtual ~IGpuGradingPreviewService() = default;
    virtual bool isGpuGradingAvailable() const noexcept = 0;
    virtual std::unique_ptr<IGpuGradingPreviewCanvas> createPreviewCanvas(QWidget* parent) = 0;
};

}  // namespace janus::uikit
