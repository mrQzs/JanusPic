#pragma once

#include "janus/core/DisplayColor.h"
#include "janus/core/janus_core_export.h"

#include <QByteArray>
#include <QColorSpace>
#include <QSize>

namespace janus::core {

// Bakes (source colorSpace + HDR PQ/HLG/LinearFloat tone map + monitor ICC) into a
// hardware-ready 33^3 3D LUT unpacked as a padded 2D strip texture (width = 35 * 33 = 1155,
// height = 33, RGBA16F qfloat16). Each Z-slice has 1 duplicated border texel at X=0 and X=34
// so hardware 2D bilinear sampling never bleeds across neighboring B-slices under GPU fixed-point UV.
struct JANUS_CORE_API DisplayLut3DPayload {
    static constexpr int kEdgeSize     = 33;
    static constexpr int kSliceStrideX = 35; // [dup0, 0..32, dup32]
    static constexpr int kStripWidth   = kSliceStrideX * kEdgeSize; // 1155
    static constexpr int kStripHeight  = kEdgeSize;                 // 33

    int        edgeSize   = kEdgeSize;
    bool       isIdentity = true;
    quint64    cacheToken = 0;
    QByteArray rgba16fBytes; // kStripWidth * kStripHeight * 8 bytes (4 * qfloat16 per texel)

    [[nodiscard]] QSize stripTextureSize() const noexcept {
        return {kStripWidth, kStripHeight};
    }
};

JANUS_CORE_API DisplayLut3DPayload bakeDisplayColorLut3D(
    const QColorSpace& sourceSpace,
    HdrTransfer transfer,
    const DisplayColorSettings& settings,
    const DisplayProfileInfo& monitor,
    const FloatPreviewOptions& floatOpts = {});

// Reference CPU trilinear evaluator matching the GPU fragment shader 1:1 (for unit tests).
JANUS_CORE_API void evalDisplayLut3DTrilinear(
    const DisplayLut3DPayload& lut,
    float r, float g, float b,
    float* outR, float* outG, float* outB) noexcept;

}  // namespace janus::core
