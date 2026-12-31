#pragma once

#include <cstddef>
#include <cstdint>

namespace janus::imgkernel::simd {

// Resample 8U (ARGB32_Premultiplied) horizontal & vertical ring-buffer passes.
// Ring buffer layout per pixel is 4 contiguous int32 in native little-endian byte order [B, G, R, A]
// on little-endian SIMD architectures (matching scalar bit-for-bit).
void resampleHPass8(const std::uint32_t* sline, int srcWidth, int dstWidth, int tapsX,
                    const int* startsX, const int* weightsFixedX, std::int32_t* dstRingRow) noexcept;

void resampleVPass8(const std::int32_t* const* ringRows, int dstWidth, int tapsY,
                    const int* weightsFixedY, std::uint32_t* dstLine) noexcept;

// Resample 16U (RGBA64_Premultiplied) horizontal & vertical ring-buffer passes.
void resampleHPass16(const std::uint16_t* slineRgba16, int srcWidth, int dstWidth, int tapsX,
                     const int* startsX, const float* weightsFloatX, float* dstRingRow) noexcept;

void resampleVPass16(const float* const* ringRows, int dstWidth, int tapsY,
                     const float* weightsFloatY, std::uint16_t* dstLineRgba16) noexcept;

// Warp 8x8 Lanczos4 row gather kernels (ARGB32 & RGBA64).
void warpRotateRow8(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                    int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                    const float* phaseTab, std::uint32_t* dstLine) noexcept;

void warpRotateRow16(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                     int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                     const float* phaseTab, std::uint16_t* dstLineRgba16) noexcept;

// Batch 4 (P2): CLAHE Lab luminance quantization & Lab->sRGB reconstruction row kernels,
// plus Retinex ln(origPlus1 / max(blurred, 1.0f)) + min/max reduction row kernel.
void claheQuantizeLRow(const std::uint32_t* sline, const float* srgbToLin256,
                       std::uint8_t* dstLq, int width) noexcept;

void claheApplyLabRow(const std::uint32_t* sline, const float* srgbToLin256,
                      const float* newFyRow, const float* srgbThresholds256,
                      const std::uint8_t* fineLut1025, const std::uint8_t* coarseLut4097,
                      std::uint32_t* dstLine, int width) noexcept;

void retinexLogRatioRow(const float* origPlus1, const float* blurred, float* dst,
                        int width, float& ioMin, float& ioMax) noexcept;

// M3 Scroll Long Screenshot row kernels (Format_RGBA8888 straight 4-byte pixels [R, G, B, A]):
// Bit-exact integer reductions across Scalar, SSE4.2, AVX2, and NEON.
void scrollRowSignatureRgba8(const std::uint8_t* rowRgba, int xStart, int xEnd,
                             std::uint32_t& outLumaSum, std::uint32_t& outGradSum) noexcept;

std::uint64_t scrollRowSadRgba8(const std::uint8_t* rowA, const std::uint8_t* rowB,
                                int xStart, int xEnd) noexcept;

#if defined(__x86_64__) || defined(_M_X64)
namespace sse42 {
void resampleHPass8(const std::uint32_t* sline, int srcWidth, int dstWidth, int tapsX,
                    const int* startsX, const int* weightsFixedX, std::int32_t* dstRingRow) noexcept;
void resampleVPass8(const std::int32_t* const* ringRows, int dstWidth, int tapsY,
                    const int* weightsFixedY, std::uint32_t* dstLine) noexcept;
void resampleHPass16(const std::uint16_t* slineRgba16, int srcWidth, int dstWidth, int tapsX,
                     const int* startsX, const float* weightsFloatX, float* dstRingRow) noexcept;
void resampleVPass16(const float* const* ringRows, int dstWidth, int tapsY,
                     const float* weightsFloatY, std::uint16_t* dstLineRgba16) noexcept;
void warpRotateRow8(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                    int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                    const float* phaseTab, std::uint32_t* dstLine) noexcept;
void warpRotateRow16(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                     int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                     const float* phaseTab, std::uint16_t* dstLineRgba16) noexcept;
void claheQuantizeLRow(const std::uint32_t* sline, const float* srgbToLin256,
                       std::uint8_t* dstLq, int width) noexcept;
void claheApplyLabRow(const std::uint32_t* sline, const float* srgbToLin256,
                      const float* newFyRow, const float* srgbThresholds256,
                      const std::uint8_t* fineLut1025, const std::uint8_t* coarseLut4097,
                      std::uint32_t* dstLine, int width) noexcept;
void retinexLogRatioRow(const float* origPlus1, const float* blurred, float* dst,
                        int width, float& ioMin, float& ioMax) noexcept;
void scrollRowSignatureRgba8(const std::uint8_t* rowRgba, int xStart, int xEnd,
                             std::uint32_t& outLumaSum, std::uint32_t& outGradSum) noexcept;
std::uint64_t scrollRowSadRgba8(const std::uint8_t* rowA, const std::uint8_t* rowB,
                                int xStart, int xEnd) noexcept;
}  // namespace sse42

namespace avx2 {
void resampleHPass8(const std::uint32_t* sline, int srcWidth, int dstWidth, int tapsX,
                    const int* startsX, const int* weightsFixedX, std::int32_t* dstRingRow) noexcept;
void resampleVPass8(const std::int32_t* const* ringRows, int dstWidth, int tapsY,
                    const int* weightsFixedY, std::uint32_t* dstLine) noexcept;
void resampleHPass16(const std::uint16_t* slineRgba16, int srcWidth, int dstWidth, int tapsX,
                     const int* startsX, const float* weightsFloatX, float* dstRingRow) noexcept;
void resampleVPass16(const float* const* ringRows, int dstWidth, int tapsY,
                     const float* weightsFloatY, std::uint16_t* dstLineRgba16) noexcept;
void warpRotateRow8(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                    int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                    const float* phaseTab, std::uint32_t* dstLine) noexcept;
void warpRotateRow16(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                     int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                     const float* phaseTab, std::uint16_t* dstLineRgba16) noexcept;
void claheQuantizeLRow(const std::uint32_t* sline, const float* srgbToLin256,
                       std::uint8_t* dstLq, int width) noexcept;
void claheApplyLabRow(const std::uint32_t* sline, const float* srgbToLin256,
                      const float* newFyRow, const float* srgbThresholds256,
                      const std::uint8_t* fineLut1025, const std::uint8_t* coarseLut4097,
                      std::uint32_t* dstLine, int width) noexcept;
void retinexLogRatioRow(const float* origPlus1, const float* blurred, float* dst,
                        int width, float& ioMin, float& ioMax) noexcept;
void scrollRowSignatureRgba8(const std::uint8_t* rowRgba, int xStart, int xEnd,
                             std::uint32_t& outLumaSum, std::uint32_t& outGradSum) noexcept;
std::uint64_t scrollRowSadRgba8(const std::uint8_t* rowA, const std::uint8_t* rowB,
                                int xStart, int xEnd) noexcept;
}  // namespace avx2
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
namespace neon {
void resampleHPass8(const std::uint32_t* sline, int srcWidth, int dstWidth, int tapsX,
                    const int* startsX, const int* weightsFixedX, std::int32_t* dstRingRow) noexcept;
void resampleVPass8(const std::int32_t* const* ringRows, int dstWidth, int tapsY,
                    const int* weightsFixedY, std::uint32_t* dstLine) noexcept;
void resampleHPass16(const std::uint16_t* slineRgba16, int srcWidth, int dstWidth, int tapsX,
                     const int* startsX, const float* weightsFloatX, float* dstRingRow) noexcept;
void resampleVPass16(const float* const* ringRows, int dstWidth, int tapsY,
                     const float* weightsFloatY, std::uint16_t* dstLineRgba16) noexcept;
void warpRotateRow8(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                    int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                    const float* phaseTab, std::uint32_t* dstLine) noexcept;
void warpRotateRow16(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                     int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                     const float* phaseTab, std::uint16_t* dstLineRgba16) noexcept;
void claheQuantizeLRow(const std::uint32_t* sline, const float* srgbToLin256,
                       std::uint8_t* dstLq, int width) noexcept;
void claheApplyLabRow(const std::uint32_t* sline, const float* srgbToLin256,
                      const float* newFyRow, const float* srgbThresholds256,
                      const std::uint8_t* fineLut1025, const std::uint8_t* coarseLut4097,
                      std::uint32_t* dstLine, int width) noexcept;
void retinexLogRatioRow(const float* origPlus1, const float* blurred, float* dst,
                        int width, float& ioMin, float& ioMax) noexcept;
void scrollRowSignatureRgba8(const std::uint8_t* rowRgba, int xStart, int xEnd,
                             std::uint32_t& outLumaSum, std::uint32_t& outGradSum) noexcept;
std::uint64_t scrollRowSadRgba8(const std::uint8_t* rowA, const std::uint8_t* rowB,
                                int xStart, int xEnd) noexcept;
}  // namespace neon
#endif

}  // namespace janus::imgkernel::simd
