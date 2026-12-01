#include "DdsImageSource.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"

#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRgb>
#include <QRgba64>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace janus::core {
namespace {

constexpr quint32 kDdpfAlphaPixels = 0x00000001U;
constexpr quint32 kDdpfAlpha       = 0x00000002U;
constexpr quint32 kDdpfFourCC      = 0x00000004U;
constexpr quint32 kDdpfRgb         = 0x00000040U;
constexpr quint32 kDdpfLuminance   = 0x00020000U;

constexpr quint32 makeFourCC(char a, char b, char c, char d) noexcept {
    return quint32(quint8(a))
         | (quint32(quint8(b)) << 8)
         | (quint32(quint8(c)) << 16)
         | (quint32(quint8(d)) << 24);
}

constexpr quint32 kFourCcDxt1 = makeFourCC('D', 'X', 'T', '1');
constexpr quint32 kFourCcDxt2 = makeFourCC('D', 'X', 'T', '2');
constexpr quint32 kFourCcDxt3 = makeFourCC('D', 'X', 'T', '3');
constexpr quint32 kFourCcDxt4 = makeFourCC('D', 'X', 'T', '4');
constexpr quint32 kFourCcDxt5 = makeFourCC('D', 'X', 'T', '5');
constexpr quint32 kFourCcAti1 = makeFourCC('A', 'T', 'I', '1');
constexpr quint32 kFourCcBc4U = makeFourCC('B', 'C', '4', 'U');
constexpr quint32 kFourCcBc4S = makeFourCC('B', 'C', '4', 'S');
constexpr quint32 kFourCcAti2 = makeFourCC('A', 'T', 'I', '2');
constexpr quint32 kFourCcBc5U = makeFourCC('B', 'C', '5', 'U');
constexpr quint32 kFourCcBc5S = makeFourCC('B', 'C', '5', 'S');
constexpr quint32 kFourCcDx10 = makeFourCC('D', 'X', '1', '0');

// Legacy D3DFORMAT numeric FourCC codes used by DirectX9 float/16-bit DDS files.
constexpr quint32 kD3dFmtA16B16G16R16  = 36U;
constexpr quint32 kD3dFmtR16F          = 111U;
constexpr quint32 kD3dFmtG16R16F       = 112U;
constexpr quint32 kD3dFmtA16B16G16R16F = 113U;
constexpr quint32 kD3dFmtR32F          = 114U;
constexpr quint32 kD3dFmtG32R32F       = 115U;
constexpr quint32 kD3dFmtA32B32G32A32F = 116U;

enum class DdsKind {
    Unsupported,
    Bc1,
    Bc2,
    Bc3,
    Bc4Unorm,
    Bc4Snorm,
    Bc5Unorm,
    Bc5Snorm,
    BitMask,
    Rgba16Unorm,
    R16Float,
    Rg16Float,
    Rgba16Float,
    R32Float,
    Rg32Float,
    Rgba32Float,
};

struct MaskChannel {
    quint32 mask  = 0;
    int     shift = 0;
    int     bits  = 0;
};

MaskChannel analyzeMask(quint32 mask) noexcept {
    if (mask == 0) return {};
    int shift = 0;
    quint32 m = mask;
    while ((m & 1U) == 0) {
        m >>= 1;
        ++shift;
    }
    int bits = 0;
    while ((m & 1U) != 0) {
        m >>= 1;
        ++bits;
    }
    return {mask, shift, bits};
}

inline int extractMaskedChannel(quint32 value, const MaskChannel& ch, int fallback) noexcept {
    if (ch.mask == 0 || ch.bits <= 0) return fallback;
    const quint32 shifted = (value & ch.mask) >> ch.shift;
    const quint32 raw = (ch.bits >= 32) ? shifted : (shifted & ((1U << ch.bits) - 1U));
    if (ch.bits >= 8) return int((raw >> (ch.bits - 8)) & 0xFFU);
    const quint32 maxVal = (1U << ch.bits) - 1U;
    return maxVal == 0 ? 0 : std::clamp(int((raw * 255U + maxVal / 2U) / maxVal), 0, 255);
}

struct DdsHeader {
    quint32 width       = 0;
    quint32 height      = 0;
    qint64  dataOffset  = 128;
    DdsKind kind        = DdsKind::Unsupported;
    bool    isSrgb      = false;
    bool    premulAlpha = false;
    bool    isLuminance = false;
    int     bitCount    = 0;
    MaskChannel rMask, gMask, bMask, aMask;
};

inline quint16 loadLe16(const unsigned char* p) noexcept {
    return quint16(quint16(p[0]) | (quint16(p[1]) << 8));
}

inline quint32 loadLe32(const unsigned char* p) noexcept {
    return quint32(p[0])
         | (quint32(p[1]) << 8)
         | (quint32(p[2]) << 16)
         | (quint32(p[3]) << 24);
}

inline quint64 loadLe64(const unsigned char* p) noexcept {
    quint64 v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | quint64(p[i]);
    return v;
}

float halfToFloat(quint16 h) noexcept {
    const quint32 sign = quint32(h & 0x8000U) << 16;
    quint32 exp = (h >> 10) & 0x1FU;
    quint32 mant = h & 0x03FFU;
    quint32 bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 127 - 14;
            while ((mant & 0x0400U) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFU;
            bits = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000U | (mant << 13);
    } else {
        bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

float sanitizeFloat(float v) noexcept {
    if (std::isnan(v)) return 0.0f;
    if (std::isinf(v)) return v > 0.0f ? 65504.0f : 0.0f;
    return v;
}

bool isBlockCompressed(DdsKind k) noexcept {
    switch (k) {
    case DdsKind::Bc1:
    case DdsKind::Bc2:
    case DdsKind::Bc3:
    case DdsKind::Bc4Unorm:
    case DdsKind::Bc4Snorm:
    case DdsKind::Bc5Unorm:
    case DdsKind::Bc5Snorm:
        return true;
    default:
        return false;
    }
}

bool isFloatKind(DdsKind k) noexcept {
    switch (k) {
    case DdsKind::R16Float:
    case DdsKind::Rg16Float:
    case DdsKind::Rgba16Float:
    case DdsKind::R32Float:
    case DdsKind::Rg32Float:
    case DdsKind::Rgba32Float:
        return true;
    default:
        return false;
    }
}

quint64 level0PayloadBytes(const DdsHeader& hdr) noexcept {
    if (isBlockCompressed(hdr.kind)) {
        const quint64 bx = (quint64(hdr.width) + 3ULL) / 4ULL;
        const quint64 by = (quint64(hdr.height) + 3ULL) / 4ULL;
        const quint64 blockBytes =
            (hdr.kind == DdsKind::Bc1 || hdr.kind == DdsKind::Bc4Unorm || hdr.kind == DdsKind::Bc4Snorm)
                ? 8ULL : 16ULL;
        return bx * by * blockBytes;
    }
    quint64 bpp = 0;
    switch (hdr.kind) {
    case DdsKind::BitMask:     bpp = quint64(hdr.bitCount / 8); break;
    case DdsKind::Rgba16Unorm: bpp = 8; break;
    case DdsKind::R16Float:    bpp = 2; break;
    case DdsKind::Rg16Float:   bpp = 4; break;
    case DdsKind::Rgba16Float: bpp = 8; break;
    case DdsKind::R32Float:    bpp = 4; break;
    case DdsKind::Rg32Float:   bpp = 8; break;
    case DdsKind::Rgba32Float: bpp = 16; break;
    default:                   return 0;
    }
    return quint64(hdr.width) * quint64(hdr.height) * bpp;
}

qint64 outputBytesPerPixel(DdsKind k) noexcept {
    if (isFloatKind(k)) return 16;
    if (k == DdsKind::Rgba16Unorm) return 8;
    return 4;
}

bool mapDxgiFormat(quint32 dxgi, DdsHeader& hdr) noexcept {
    switch (dxgi) {
    case 2:   // DXGI_FORMAT_R32G32B32A32_FLOAT
        hdr.kind = DdsKind::Rgba32Float;
        return true;
    case 10:  // DXGI_FORMAT_R16G16B16A16_FLOAT
        hdr.kind = DdsKind::Rgba16Float;
        return true;
    case 11:  // DXGI_FORMAT_R16G16B16A16_UNORM
        hdr.kind = DdsKind::Rgba16Unorm;
        return true;
    case 16:  // DXGI_FORMAT_R32G32_FLOAT
        hdr.kind = DdsKind::Rg32Float;
        return true;
    case 27:  // R8G8B8A8_TYPELESS
    case 28:  // R8G8B8A8_UNORM
    case 29:  // R8G8B8A8_UNORM_SRGB
        hdr.kind = DdsKind::BitMask;
        hdr.bitCount = 32;
        hdr.rMask = analyzeMask(0x000000FFU);
        hdr.gMask = analyzeMask(0x0000FF00U);
        hdr.bMask = analyzeMask(0x00FF0000U);
        hdr.aMask = analyzeMask(0xFF000000U);
        hdr.isSrgb = (dxgi == 29);
        return true;
    case 34:  // R16G16_FLOAT
        hdr.kind = DdsKind::Rg16Float;
        return true;
    case 41:  // R32_FLOAT
        hdr.kind = DdsKind::R32Float;
        return true;
    case 49:  // R8G8_UNORM
        hdr.kind = DdsKind::BitMask;
        hdr.bitCount = 16;
        hdr.rMask = analyzeMask(0x00FFU);
        hdr.gMask = analyzeMask(0xFF00U);
        return true;
    case 54:  // R16_FLOAT
        hdr.kind = DdsKind::R16Float;
        return true;
    case 61:  // R8_UNORM
        hdr.kind = DdsKind::BitMask;
        hdr.bitCount = 8;
        hdr.isLuminance = true;
        hdr.rMask = analyzeMask(0xFFU);
        return true;
    case 70:  // BC1_TYPELESS
    case 71:  // BC1_UNORM
    case 72:  // BC1_UNORM_SRGB
        hdr.kind = DdsKind::Bc1;
        hdr.isSrgb = (dxgi == 72);
        return true;
    case 73:  // BC2_TYPELESS
    case 74:  // BC2_UNORM
    case 75:  // BC2_UNORM_SRGB
        hdr.kind = DdsKind::Bc2;
        hdr.isSrgb = (dxgi == 75);
        return true;
    case 76:  // BC3_TYPELESS
    case 77:  // BC3_UNORM
    case 78:  // BC3_UNORM_SRGB
        hdr.kind = DdsKind::Bc3;
        hdr.isSrgb = (dxgi == 78);
        return true;
    case 79:  // BC4_TYPELESS
    case 80:  // BC4_UNORM
        hdr.kind = DdsKind::Bc4Unorm;
        return true;
    case 81:  // BC4_SNORM
        hdr.kind = DdsKind::Bc4Snorm;
        return true;
    case 82:  // BC5_TYPELESS
    case 83:  // BC5_UNORM
        hdr.kind = DdsKind::Bc5Unorm;
        return true;
    case 84:  // BC5_SNORM
        hdr.kind = DdsKind::Bc5Snorm;
        return true;
    case 85:  // B5G6R5_UNORM
        hdr.kind = DdsKind::BitMask;
        hdr.bitCount = 16;
        hdr.rMask = analyzeMask(0xF800U);
        hdr.gMask = analyzeMask(0x07E0U);
        hdr.bMask = analyzeMask(0x001FU);
        return true;
    case 86:  // B5G5R5A1_UNORM
        hdr.kind = DdsKind::BitMask;
        hdr.bitCount = 16;
        hdr.rMask = analyzeMask(0x7C00U);
        hdr.gMask = analyzeMask(0x03E0U);
        hdr.bMask = analyzeMask(0x001FU);
        hdr.aMask = analyzeMask(0x8000U);
        return true;
    case 87:  // B8G8R8A8_UNORM
    case 90:  // B8G8R8A8_TYPELESS
    case 91:  // B8G8R8A8_UNORM_SRGB
        hdr.kind = DdsKind::BitMask;
        hdr.bitCount = 32;
        hdr.rMask = analyzeMask(0x00FF0000U);
        hdr.gMask = analyzeMask(0x0000FF00U);
        hdr.bMask = analyzeMask(0x000000FFU);
        hdr.aMask = analyzeMask(0xFF000000U);
        hdr.isSrgb = (dxgi == 91);
        return true;
    case 88:  // B8G8R8X8_UNORM
    case 92:  // B8G8R8X8_TYPELESS
    case 93:  // B8G8R8X8_UNORM_SRGB
        hdr.kind = DdsKind::BitMask;
        hdr.bitCount = 32;
        hdr.rMask = analyzeMask(0x00FF0000U);
        hdr.gMask = analyzeMask(0x0000FF00U);
        hdr.bMask = analyzeMask(0x000000FFU);
        hdr.isSrgb = (dxgi == 93);
        return true;
    default:
        return false;
    }
}

bool parseDdsHeader(QFile& f, DdsHeader& hdr) {
    const qint64 fileSize = f.size();
    if (fileSize < 128) return false;

    unsigned char raw[128];
    if (f.read(reinterpret_cast<char*>(raw), 128) != 128) return false;
    if (std::memcmp(raw, "DDS ", 4) != 0) return false;

    const quint32 headerSize = loadLe32(raw + 4);
    if (headerSize != 124U) return false;

    hdr.height = loadLe32(raw + 12);
    hdr.width  = loadLe32(raw + 16);
    if (hdr.width == 0 || hdr.height == 0) return false;
    if (hdr.width > quint32(std::numeric_limits<int>::max())
        || hdr.height > quint32(std::numeric_limits<int>::max())) {
        return false;
    }

    const qint64 pixels = qint64(hdr.width) * qint64(hdr.height);
    if (pixels > kHardMaxDecodePixels) return false;

    const quint32 pfSize = loadLe32(raw + 76);
    if (pfSize != 32U) return false;
    const quint32 pfFlags = loadLe32(raw + 80);
    const quint32 fourCc  = loadLe32(raw + 84);
    const quint32 bitCnt  = loadLe32(raw + 88);
    const quint32 rMask   = loadLe32(raw + 92);
    const quint32 gMask   = loadLe32(raw + 96);
    const quint32 bMask   = loadLe32(raw + 100);
    const quint32 aMask   = loadLe32(raw + 104);

    hdr.dataOffset = 128;

    if ((pfFlags & kDdpfFourCC) != 0) {
        if (fourCc == kFourCcDx10) {
            if (fileSize < 148) return false;
            unsigned char dx10[20];
            if (f.read(reinterpret_cast<char*>(dx10), 20) != 20) return false;
            const quint32 dxgiFormat = loadLe32(dx10 + 0);
            const quint32 dim        = loadLe32(dx10 + 4);
            const quint32 miscFlags2 = loadLe32(dx10 + 16);
            // Accept Texture1D (2) and Texture2D (3) — reject 3D volume textures.
            if (dim != 2U && dim != 3U) return false;
            if (!mapDxgiFormat(dxgiFormat, hdr)) return false;
            if ((miscFlags2 & 0x7U) == 2U) hdr.premulAlpha = true;
            hdr.dataOffset = 148;
        } else {
            switch (fourCc) {
            case kFourCcDxt1: hdr.kind = DdsKind::Bc1; break;
            case kFourCcDxt2: hdr.kind = DdsKind::Bc2; hdr.premulAlpha = true; break;
            case kFourCcDxt3: hdr.kind = DdsKind::Bc2; break;
            case kFourCcDxt4: hdr.kind = DdsKind::Bc3; hdr.premulAlpha = true; break;
            case kFourCcDxt5: hdr.kind = DdsKind::Bc3; break;
            case kFourCcAti1:
            case kFourCcBc4U: hdr.kind = DdsKind::Bc4Unorm; break;
            case kFourCcBc4S: hdr.kind = DdsKind::Bc4Snorm; break;
            case kFourCcAti2:
            case kFourCcBc5U: hdr.kind = DdsKind::Bc5Unorm; break;
            case kFourCcBc5S: hdr.kind = DdsKind::Bc5Snorm; break;
            case kD3dFmtA16B16G16R16:  hdr.kind = DdsKind::Rgba16Unorm; break;
            case kD3dFmtR16F:          hdr.kind = DdsKind::R16Float; break;
            case kD3dFmtG16R16F:       hdr.kind = DdsKind::Rg16Float; break;
            case kD3dFmtA16B16G16R16F: hdr.kind = DdsKind::Rgba16Float; break;
            case kD3dFmtR32F:          hdr.kind = DdsKind::R32Float; break;
            case kD3dFmtG32R32F:       hdr.kind = DdsKind::Rg32Float; break;
            case kD3dFmtA32B32G32A32F: hdr.kind = DdsKind::Rgba32Float; break;
            default: return false;
            }
        }
    } else if ((pfFlags & (kDdpfRgb | kDdpfLuminance | kDdpfAlpha)) != 0) {
        if (bitCnt != 8U && bitCnt != 16U && bitCnt != 24U && bitCnt != 32U) return false;
        if ((rMask | gMask | bMask | aMask) == 0) return false;
        hdr.kind        = DdsKind::BitMask;
        hdr.bitCount    = int(bitCnt);
        hdr.isLuminance = (pfFlags & kDdpfLuminance) != 0 && (pfFlags & kDdpfRgb) == 0;
        hdr.rMask       = analyzeMask(rMask);
        hdr.gMask       = analyzeMask(gMask);
        hdr.bMask       = analyzeMask(bMask);
        hdr.aMask       = ((pfFlags & (kDdpfAlphaPixels | kDdpfAlpha)) != 0)
                              ? analyzeMask(aMask) : MaskChannel{};
    } else {
        return false;
    }

    const quint64 payloadBytes = level0PayloadBytes(hdr);
    if (payloadBytes == 0 || payloadBytes > quint64(kMaxDecodeWorkingSetBytes)) return false;

    const QSize imgSize(int(hdr.width), int(hdr.height));
    if (!fitsDecodeWorkingSet(imgSize, outputBytesPerPixel(hdr.kind), qint64(payloadBytes))) {
        return false;
    }

    return true;
}

inline void decodeRgb565(quint16 c, int& r, int& g, int& b) noexcept {
    const int r5 = int((c >> 11) & 0x1FU);
    const int g6 = int((c >> 5) & 0x3FU);
    const int b5 = int(c & 0x1FU);
    r = (r5 << 3) | (r5 >> 2);
    g = (g6 << 2) | (g6 >> 4);
    b = (b5 << 3) | (b5 >> 2);
}

void decodeBc1ColorBlock(const unsigned char* blk, bool allowTransparent,
                         std::array<QRgb, 16>& out) noexcept {
    const quint16 c0 = loadLe16(blk + 0);
    const quint16 c1 = loadLe16(blk + 2);
    int r[4], g[4], b[4], a[4] = {255, 255, 255, 255};
    decodeRgb565(c0, r[0], g[0], b[0]);
    decodeRgb565(c1, r[1], g[1], b[1]);

    if (!allowTransparent || c0 > c1) {
        r[2] = (2 * r[0] + r[1] + 1) / 3;
        g[2] = (2 * g[0] + g[1] + 1) / 3;
        b[2] = (2 * b[0] + b[1] + 1) / 3;
        r[3] = (r[0] + 2 * r[1] + 1) / 3;
        g[3] = (g[0] + 2 * g[1] + 1) / 3;
        b[3] = (b[0] + 2 * b[1] + 1) / 3;
    } else {
        r[2] = (r[0] + r[1]) / 2;
        g[2] = (g[0] + g[1]) / 2;
        b[2] = (b[0] + b[1]) / 2;
        r[3] = 0;
        g[3] = 0;
        b[3] = 0;
        a[3] = 0;
    }

    const quint32 indices = loadLe32(blk + 4);
    for (int i = 0; i < 16; ++i) {
        const quint32 idx = (indices >> (2 * i)) & 0x3U;
        out[size_t(i)] = qRgba(r[idx], g[idx], b[idx], a[idx]);
    }
}

void decodeBc4UnormBlock(const unsigned char* blk, std::array<quint8, 16>& out) noexcept {
    int table[8];
    table[0] = blk[0];
    table[1] = blk[1];
    if (table[0] > table[1]) {
        for (int i = 1; i <= 6; ++i) {
            table[i + 1] = ((7 - i) * table[0] + i * table[1] + 3) / 7;
        }
    } else {
        for (int i = 1; i <= 4; ++i) {
            table[i + 1] = ((5 - i) * table[0] + i * table[1] + 2) / 5;
        }
        table[6] = 0;
        table[7] = 255;
    }
    quint64 bits = 0;
    for (int i = 5; i >= 0; --i) bits = (bits << 8) | quint64(blk[2 + i]);
    for (int i = 0; i < 16; ++i) {
        out[size_t(i)] = quint8(table[(bits >> (3 * i)) & 0x7ULL]);
    }
}

void decodeBc4SnormBlock(const unsigned char* blk, std::array<quint8, 16>& out) noexcept {
    int table[8];
    table[0] = std::max<int>(-127, static_cast<int8_t>(blk[0]));
    table[1] = std::max<int>(-127, static_cast<int8_t>(blk[1]));
    if (table[0] > table[1]) {
        for (int i = 1; i <= 6; ++i) {
            table[i + 1] = ((7 - i) * table[0] + i * table[1]) / 7;
        }
    } else {
        for (int i = 1; i <= 4; ++i) {
            table[i + 1] = ((5 - i) * table[0] + i * table[1]) / 5;
        }
        table[6] = -127;
        table[7] = 127;
    }
    quint64 bits = 0;
    for (int i = 5; i >= 0; --i) bits = (bits << 8) | quint64(blk[2 + i]);
    for (int i = 0; i < 16; ++i) {
        const int s = table[(bits >> (3 * i)) & 0x7ULL];
        out[size_t(i)] = quint8(std::clamp((s + 127) * 255 / 254, 0, 255));
    }
}

QImage downsampleFloatRgba(const QImage& full, const QSize& dstSize) {
    QImage scaled(dstSize, QImage::Format_RGBA32FPx4);
    if (scaled.isNull()) return full;
    const int sw = full.width();
    const int sh = full.height();
    const int dw = dstSize.width();
    const int dh = dstSize.height();
    const double sxScale = double(sw) / double(dw);
    const double syScale = double(sh) / double(dh);
    for (int dy = 0; dy < dh; ++dy) {
        const double fy = (dy + 0.5) * syScale - 0.5;
        const int y0 = std::clamp(int(std::floor(fy)), 0, sh - 1);
        const int y1 = std::clamp(y0 + 1, 0, sh - 1);
        const float wy = float(std::clamp(fy - y0, 0.0, 1.0));
        const auto* r0 = reinterpret_cast<const float*>(full.constScanLine(y0));
        const auto* r1 = reinterpret_cast<const float*>(full.constScanLine(y1));
        auto* dst = reinterpret_cast<float*>(scaled.scanLine(dy));
        for (int dx = 0; dx < dw; ++dx) {
            const double fx = (dx + 0.5) * sxScale - 0.5;
            const int x0 = std::clamp(int(std::floor(fx)), 0, sw - 1);
            const int x1 = std::clamp(x0 + 1, 0, sw - 1);
            const float wx = float(std::clamp(fx - x0, 0.0, 1.0));
            const float* p00 = r0 + size_t(x0) * 4;
            const float* p10 = r0 + size_t(x1) * 4;
            const float* p01 = r1 + size_t(x0) * 4;
            const float* p11 = r1 + size_t(x1) * 4;
            float* outPx = dst + size_t(dx) * 4;
            for (int c = 0; c < 4; ++c) {
                const float top = p00[c] + (p10[c] - p00[c]) * wx;
                const float bot = p01[c] + (p11[c] - p01[c]) * wx;
                outPx[c] = top + (bot - top) * wy;
            }
        }
    }
    scaled.setColorSpace(full.colorSpace());
    return scaled;
}

class DdsImageStream final : public IImageStream {
public:
    DdsImageStream(QString filePath, DdsHeader header)
        : m_filePath(std::move(filePath)), m_header(header) {}

    QSize size() const noexcept override {
        return QSize(int(m_header.width), int(m_header.height));
    }
    int frameCount() const noexcept override { return 1; }

    QImage readFrame(int index) override {
        if (index != 0) return {};
        janus::base::HeavyWorkPermit permit;

        QFile f(m_filePath);
        if (!f.open(QIODevice::ReadOnly)) return {};
        const quint64 required = level0PayloadBytes(m_header);
        if (m_header.dataOffset < 0 || quint64(f.size()) < quint64(m_header.dataOffset) + required) {
            return {};
        }
        if (!f.seek(m_header.dataOffset)) return {};
        const QByteArray payload = f.read(qint64(required));
        if (quint64(payload.size()) != required) return {};

        const auto* src = reinterpret_cast<const unsigned char*>(payload.constData());
        const int w = int(m_header.width);
        const int h = int(m_header.height);

        if (isFloatKind(m_header.kind)) {
            QImage out(w, h, QImage::Format_RGBA32FPx4);
            if (out.isNull()) return {};
            for (int y = 0; y < h; ++y) {
                auto* dst = reinterpret_cast<float*>(out.scanLine(y));
                for (int x = 0; x < w; ++x) {
                    const size_t px = size_t(y) * size_t(w) + size_t(x);
                    float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;
                    switch (m_header.kind) {
                    case DdsKind::R16Float: {
                        const float v = sanitizeFloat(halfToFloat(loadLe16(src + px * 2)));
                        r = g = b = v;
                        break;
                    }
                    case DdsKind::Rg16Float: {
                        const auto* p = src + px * 4;
                        r = sanitizeFloat(halfToFloat(loadLe16(p)));
                        g = sanitizeFloat(halfToFloat(loadLe16(p + 2)));
                        break;
                    }
                    case DdsKind::Rgba16Float: {
                        const auto* p = src + px * 8;
                        r = sanitizeFloat(halfToFloat(loadLe16(p)));
                        g = sanitizeFloat(halfToFloat(loadLe16(p + 2)));
                        b = sanitizeFloat(halfToFloat(loadLe16(p + 4)));
                        a = std::clamp(sanitizeFloat(halfToFloat(loadLe16(p + 6))), 0.0f, 1.0f);
                        break;
                    }
                    case DdsKind::R32Float: {
                        float v = 0.0f;
                        std::memcpy(&v, src + px * 4, 4);
                        r = g = b = sanitizeFloat(v);
                        break;
                    }
                    case DdsKind::Rg32Float: {
                        float vr = 0.0f, vg = 0.0f;
                        std::memcpy(&vr, src + px * 8, 4);
                        std::memcpy(&vg, src + px * 8 + 4, 4);
                        r = sanitizeFloat(vr);
                        g = sanitizeFloat(vg);
                        break;
                    }
                    case DdsKind::Rgba32Float: {
                        float v[4]{};
                        std::memcpy(v, src + px * 16, 16);
                        r = sanitizeFloat(v[0]);
                        g = sanitizeFloat(v[1]);
                        b = sanitizeFloat(v[2]);
                        a = std::clamp(sanitizeFloat(v[3]), 0.0f, 1.0f);
                        break;
                    }
                    default:
                        break;
                    }
                    dst[size_t(x) * 4 + 0] = r;
                    dst[size_t(x) * 4 + 1] = g;
                    dst[size_t(x) * 4 + 2] = b;
                    dst[size_t(x) * 4 + 3] = a;
                }
            }
            out.setColorSpace(QColorSpace::SRgbLinear);
            return out;
        }

        if (m_header.kind == DdsKind::Rgba16Unorm) {
            QImage out(w, h, QImage::Format_RGBA64);
            if (out.isNull()) return {};
            for (int y = 0; y < h; ++y) {
                auto* dst = reinterpret_cast<QRgba64*>(out.scanLine(y));
                const auto* row = src + size_t(y) * size_t(w) * 8;
                for (int x = 0; x < w; ++x) {
                    const auto* p = row + size_t(x) * 8;
                    dst[x] = qRgba64(loadLe16(p), loadLe16(p + 2), loadLe16(p + 4), loadLe16(p + 6));
                }
            }
            out.setColorSpace(QColorSpace::SRgb);
            return out;
        }

        const QImage::Format fmt = m_header.premulAlpha
                                       ? QImage::Format_ARGB32_Premultiplied
                                       : QImage::Format_ARGB32;
        QImage out(w, h, fmt);
        if (out.isNull()) return {};

        if (m_header.kind == DdsKind::BitMask) {
            const int bpp = m_header.bitCount / 8;
            for (int y = 0; y < h; ++y) {
                auto* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
                const auto* row = src + size_t(y) * size_t(w) * size_t(bpp);
                for (int x = 0; x < w; ++x) {
                    const auto* p = row + size_t(x) * size_t(bpp);
                    quint32 val = 0;
                    for (int k = 0; k < bpp; ++k) val |= quint32(p[k]) << (8 * k);
                    int r = 0, g = 0, b = 0;
                    const int a = extractMaskedChannel(val, m_header.aMask, 255);
                    if (m_header.isLuminance) {
                        r = g = b = extractMaskedChannel(val, m_header.rMask, 0);
                    } else if (m_header.rMask.mask == 0 && m_header.gMask.mask == 0
                               && m_header.bMask.mask == 0) {
                        // Alpha-only DDS surface.
                        r = g = b = 255;
                    } else {
                        r = extractMaskedChannel(val, m_header.rMask, 0);
                        g = extractMaskedChannel(val, m_header.gMask, 0);
                        b = extractMaskedChannel(val, m_header.bMask, 0);
                    }
                    dst[x] = qRgba(r, g, b, a);
                }
            }
            out.setColorSpace(QColorSpace::SRgb);
            return out;
        }

        // Block-compressed BC1..BC5
        const int bxCount = (w + 3) / 4;
        const int byCount = (h + 3) / 4;
        const size_t blockStride =
            (m_header.kind == DdsKind::Bc1 || m_header.kind == DdsKind::Bc4Unorm
             || m_header.kind == DdsKind::Bc4Snorm)
                ? 8 : 16;

        std::array<QRgb, 16> colors{};
        std::array<quint8, 16> ch0{};
        std::array<quint8, 16> ch1{};

        for (int by = 0; by < byCount; ++by) {
            for (int bx = 0; bx < bxCount; ++bx) {
                const auto* blk = src + (size_t(by) * size_t(bxCount) + size_t(bx)) * blockStride;
                switch (m_header.kind) {
                case DdsKind::Bc1:
                    decodeBc1ColorBlock(blk, true, colors);
                    break;
                case DdsKind::Bc2: {
                    const quint64 alphaBits = loadLe64(blk);
                    decodeBc1ColorBlock(blk + 8, false, colors);
                    for (int i = 0; i < 16; ++i) {
                        const int a4 = int((alphaBits >> (4 * i)) & 0xFULL);
                        const int a8 = (a4 << 4) | a4;
                        colors[size_t(i)] = (colors[size_t(i)] & 0x00FFFFFFU) | (quint32(a8) << 24);
                    }
                    break;
                }
                case DdsKind::Bc3: {
                    decodeBc4UnormBlock(blk, ch0);
                    decodeBc1ColorBlock(blk + 8, false, colors);
                    for (int i = 0; i < 16; ++i) {
                        colors[size_t(i)] = (colors[size_t(i)] & 0x00FFFFFFU)
                                          | (quint32(ch0[size_t(i)]) << 24);
                    }
                    break;
                }
                case DdsKind::Bc4Unorm:
                case DdsKind::Bc4Snorm: {
                    if (m_header.kind == DdsKind::Bc4Unorm) decodeBc4UnormBlock(blk, ch0);
                    else decodeBc4SnormBlock(blk, ch0);
                    for (int i = 0; i < 16; ++i) {
                        const int v = ch0[size_t(i)];
                        colors[size_t(i)] = qRgba(v, v, v, 255);
                    }
                    break;
                }
                case DdsKind::Bc5Unorm:
                case DdsKind::Bc5Snorm: {
                    if (m_header.kind == DdsKind::Bc5Unorm) {
                        decodeBc4UnormBlock(blk, ch0);
                        decodeBc4UnormBlock(blk + 8, ch1);
                    } else {
                        decodeBc4SnormBlock(blk, ch0);
                        decodeBc4SnormBlock(blk + 8, ch1);
                    }
                    for (int i = 0; i < 16; ++i) {
                        colors[size_t(i)] = qRgba(ch0[size_t(i)], ch1[size_t(i)], 0, 255);
                    }
                    break;
                }
                default:
                    break;
                }

                for (int py = 0; py < 4; ++py) {
                    const int y = by * 4 + py;
                    if (y >= h) break;
                    auto* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
                    for (int px = 0; px < 4; ++px) {
                        const int x = bx * 4 + px;
                        if (x >= w) break;
                        dst[x] = colors[size_t(py * 4 + px)];
                    }
                }
            }
        }

        out.setColorSpace(QColorSpace::SRgb);
        return out;
    }

    QImage readFrameScaled(int index, const QSize& targetSize) override {
        QImage full = readFrame(index);
        if (full.isNull() || targetSize.isEmpty()
            || (full.width() <= targetSize.width() && full.height() <= targetSize.height())) {
            return full;
        }
        QSize bounded = full.size().scaled(targetSize, Qt::KeepAspectRatio).boundedTo(full.size());
        if (bounded.width() < 1) bounded.setWidth(1);
        if (bounded.height() < 1) bounded.setHeight(1);
        if (full.format() == QImage::Format_RGBA32FPx4) {
            return downsampleFloatRgba(full, bounded);
        }
        QImage scaled = full.scaled(bounded, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return scaled.isNull() ? full : scaled;
    }

private:
    QString   m_filePath;
    DdsHeader m_header;
};

}  // namespace

bool DdsImageSource::canHandle(const QByteArray& magicHeader,
                               const QString&     filePath) const {
    if (magicHeader.startsWith("DDS ")) return true;
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext != QLatin1String("dds")) return false;
    if (magicHeader.startsWith("\x89PNG") || magicHeader.startsWith("\xFF\xD8\xFF")
        || magicHeader.startsWith("GIF8") || magicHeader.startsWith("BM")
        || magicHeader.startsWith("RIFF") || magicHeader.startsWith("8BPS")) {
        return false;
    }
    return true;
}

std::unique_ptr<IImageStream> DdsImageSource::open(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;
    DdsHeader hdr;
    if (!parseDdsHeader(f, hdr)) return nullptr;
    return std::make_unique<DdsImageStream>(filePath, hdr);
}

QStringList DdsImageSource::supportedExtensions() const {
    return {QStringLiteral("dds")};
}

}  // namespace janus::core
