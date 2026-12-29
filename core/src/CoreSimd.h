#pragma once

#include "PyramidSampling.h"

#include <QImage>
#include <QRect>
#include <QSize>

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace janus::core::simd {

// Precision.cpp vectorized row converters & alpha scanners.
void readNormalizedRowArgb32(const std::uint32_t* src, int width, float* dstRgba) noexcept;
void readNormalizedRowRgba64(const std::uint16_t* srcRgba16, int width, float* dstRgba) noexcept;
void writeNormalizedRowArgb32(const float* srcRgba, int width, std::uint32_t* dst) noexcept;
void writeNormalizedRowRgba64(const float* srcRgba, int width, std::uint16_t* dstRgba16) noexcept;

void readCodeValueRowArgb32(const std::uint32_t* src, int width, int* dstRgba) noexcept;
void readCodeValueRowRgba64(const std::uint16_t* srcRgba16, int width, int* dstRgba) noexcept;
void writeCodeValueRowArgb32(const int* srcRgba, int width, std::uint32_t* dst) noexcept;
void writeCodeValueRowRgba64(const int* srcRgba, int width, std::uint16_t* dstRgba16) noexcept;

bool hasNonOpaqueAlphaArgb32(const std::uint32_t* row, int width) noexcept;
bool hasNonOpaqueAlphaRgba8888(const std::uint8_t* row, int width) noexcept;
bool hasNonOpaqueAlphaRgba64(const std::uint16_t* rowRgba16, int width) noexcept;
bool hasNonOpaqueAlpha8(const std::uint8_t* row, int width) noexcept;

// ImagePyramid area-filter fast path (returns true if format is handled by SIMD
// or clean cancel/non-finite termination; sets `okOut = false` if cancelled or
// non-finite float encountered so caller returns empty QImage{} identically).
bool tryAreaRegionSimd(const QImage& source,
                       QImage& output,
                       QSize targetSize,
                       const QRect& region,
                       const detail::AreaFootprint* columns,
                       const std::atomic_bool* cancel,
                       bool& okOut) noexcept;

// Exact integer division parameters for `sum / win` (`win` odd in [3, 32767]):
// `(uint64_t(sum) * mul32) >> (32 + shiftExtra)` == `sum / win` for all `sum <= 65535 * win`.
struct ExactDivU32 {
    std::uint32_t win = 1;
    std::uint32_t mul32 = 0;
    int shiftExtra = 0;  // total right shift = 32 + shiftExtra
    bool exactFast = false;
};

ExactDivU32 makeExactDivU32(std::uint32_t win) noexcept;

void boxBlurHRow8(const std::uint32_t* inRow, std::uint32_t* outRow, int width, int radius, const ExactDivU32& div) noexcept;
void boxBlurHRow16(const std::uint16_t* inRgba16, std::uint16_t* outRgba16, int width, int radius, const ExactDivU32& div) noexcept;
void boxBlurVStep8(std::uint32_t* colSums4, const std::uint32_t* addRow, const std::uint32_t* subRow,
                   std::uint32_t* outRow, int x0, int x1, const ExactDivU32& div) noexcept;
void boxBlurVStep16(std::uint32_t* colSums4, const std::uint16_t* addRgba16, const std::uint16_t* subRgba16,
                    std::uint16_t* outRgba16, int x0, int x1, const ExactDivU32& div) noexcept;

void trilinearLut3DRow(const float* nodesRgbaF32, int lutSize, float strength, float* rowRgba, int width) noexcept;

#if defined(__x86_64__) || defined(_M_X64)
namespace sse42 {
void readNormalizedRowArgb32(const std::uint32_t* src, int width, float* dstRgba) noexcept;
void readNormalizedRowRgba64(const std::uint16_t* srcRgba16, int width, float* dstRgba) noexcept;
void writeNormalizedRowArgb32(const float* srcRgba, int width, std::uint32_t* dst) noexcept;
void writeNormalizedRowRgba64(const float* srcRgba, int width, std::uint16_t* dstRgba16) noexcept;
void readCodeValueRowArgb32(const std::uint32_t* src, int width, int* dstRgba) noexcept;
void readCodeValueRowRgba64(const std::uint16_t* srcRgba16, int width, int* dstRgba) noexcept;
void writeCodeValueRowArgb32(const int* srcRgba, int width, std::uint32_t* dst) noexcept;
void writeCodeValueRowRgba64(const int* srcRgba, int width, std::uint16_t* dstRgba16) noexcept;
bool hasNonOpaqueAlphaArgb32(const std::uint32_t* row, int width) noexcept;
bool hasNonOpaqueAlphaRgba8888(const std::uint8_t* row, int width) noexcept;
bool hasNonOpaqueAlphaRgba64(const std::uint16_t* rowRgba16, int width) noexcept;
bool hasNonOpaqueAlpha8(const std::uint8_t* row, int width) noexcept;
bool tryAreaRegion(const QImage& source, QImage& output, QSize targetSize, const QRect& region,
                   const detail::AreaFootprint* columns, const std::atomic_bool* cancel, bool& okOut) noexcept;
void boxBlurVStep8(std::uint32_t* colSums4, const std::uint32_t* addRow, const std::uint32_t* subRow,
                   std::uint32_t* outRow, int x0, int x1, const ExactDivU32& div) noexcept;
void boxBlurVStep16(std::uint32_t* colSums4, const std::uint16_t* addRgba16, const std::uint16_t* subRgba16,
                    std::uint16_t* outRgba16, int x0, int x1, const ExactDivU32& div) noexcept;
void trilinearLut3DRow(const float* nodesRgbaF32, int lutSize, float strength, float* rowRgba, int width) noexcept;
}  // namespace sse42

namespace avx2 {
void readNormalizedRowArgb32(const std::uint32_t* src, int width, float* dstRgba) noexcept;
void readNormalizedRowRgba64(const std::uint16_t* srcRgba16, int width, float* dstRgba) noexcept;
void writeNormalizedRowArgb32(const float* srcRgba, int width, std::uint32_t* dst) noexcept;
void writeNormalizedRowRgba64(const float* srcRgba, int width, std::uint16_t* dstRgba16) noexcept;
void readCodeValueRowArgb32(const std::uint32_t* src, int width, int* dstRgba) noexcept;
void readCodeValueRowRgba64(const std::uint16_t* srcRgba16, int width, int* dstRgba) noexcept;
void writeCodeValueRowArgb32(const int* srcRgba, int width, std::uint32_t* dst) noexcept;
void writeCodeValueRowRgba64(const int* srcRgba, int width, std::uint16_t* dstRgba16) noexcept;
bool hasNonOpaqueAlphaArgb32(const std::uint32_t* row, int width) noexcept;
bool hasNonOpaqueAlphaRgba8888(const std::uint8_t* row, int width) noexcept;
bool hasNonOpaqueAlphaRgba64(const std::uint16_t* rowRgba16, int width) noexcept;
bool hasNonOpaqueAlpha8(const std::uint8_t* row, int width) noexcept;
bool tryAreaRegion(const QImage& source, QImage& output, QSize targetSize, const QRect& region,
                   const detail::AreaFootprint* columns, const std::atomic_bool* cancel, bool& okOut) noexcept;
void boxBlurVStep8(std::uint32_t* colSums4, const std::uint32_t* addRow, const std::uint32_t* subRow,
                   std::uint32_t* outRow, int x0, int x1, const ExactDivU32& div) noexcept;
void boxBlurVStep16(std::uint32_t* colSums4, const std::uint16_t* addRgba16, const std::uint16_t* subRgba16,
                    std::uint16_t* outRgba16, int x0, int x1, const ExactDivU32& div) noexcept;
void trilinearLut3DRow(const float* nodesRgbaF32, int lutSize, float strength, float* rowRgba, int width) noexcept;
}  // namespace avx2
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
namespace neon {
void readNormalizedRowArgb32(const std::uint32_t* src, int width, float* dstRgba) noexcept;
void readNormalizedRowRgba64(const std::uint16_t* srcRgba16, int width, float* dstRgba) noexcept;
void writeNormalizedRowArgb32(const float* srcRgba, int width, std::uint32_t* dst) noexcept;
void writeNormalizedRowRgba64(const float* srcRgba, int width, std::uint16_t* dstRgba16) noexcept;
void readCodeValueRowArgb32(const std::uint32_t* src, int width, int* dstRgba) noexcept;
void readCodeValueRowRgba64(const std::uint16_t* srcRgba16, int width, int* dstRgba) noexcept;
void writeCodeValueRowArgb32(const int* srcRgba, int width, std::uint32_t* dst) noexcept;
void writeCodeValueRowRgba64(const int* srcRgba, int width, std::uint16_t* dstRgba16) noexcept;
bool hasNonOpaqueAlphaArgb32(const std::uint32_t* row, int width) noexcept;
bool hasNonOpaqueAlphaRgba8888(const std::uint8_t* row, int width) noexcept;
bool hasNonOpaqueAlphaRgba64(const std::uint16_t* rowRgba16, int width) noexcept;
bool hasNonOpaqueAlpha8(const std::uint8_t* row, int width) noexcept;
bool tryAreaRegion(const QImage& source, QImage& output, QSize targetSize, const QRect& region,
                   const detail::AreaFootprint* columns, const std::atomic_bool* cancel, bool& okOut) noexcept;
void boxBlurVStep8(std::uint32_t* colSums4, const std::uint32_t* addRow, const std::uint32_t* subRow,
                   std::uint32_t* outRow, int x0, int x1, const ExactDivU32& div) noexcept;
void boxBlurVStep16(std::uint32_t* colSums4, const std::uint16_t* addRgba16, const std::uint16_t* subRgba16,
                    std::uint16_t* outRgba16, int x0, int x1, const ExactDivU32& div) noexcept;
void trilinearLut3DRow(const float* nodesRgbaF32, int lutSize, float strength, float* rowRgba, int width) noexcept;
}  // namespace neon
#endif

}  // namespace janus::core::simd
