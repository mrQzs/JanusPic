#include "ExrImageSource.h"

#include "BinaryCodecUtils.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"

#include <QByteArray>
#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImage>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#if defined(JANUS_SVG_HAS_ZLIB)
#include <zlib.h>
#endif

namespace janus::core {
namespace {

constexpr quint8 kExrCompNone = 0;
constexpr quint8 kExrCompRle  = 1;
constexpr quint8 kExrCompZips = 2;
constexpr quint8 kExrCompZip  = 3;

constexpr qint32 kExrPixelUint  = 0;
constexpr qint32 kExrPixelHalf  = 1;
constexpr qint32 kExrPixelFloat = 2;

constexpr qint64 kMaxBlockBytes = 64LL * 1024 * 1024;
constexpr float  kMaxFiniteHalf = 65504.0f;

struct ExrChannel {
    QString name;
    qint32  pixelType = kExrPixelHalf;
    qint32  xSampling = 1;
    qint32  ySampling = 1;

    size_t bytesPerSample() const noexcept {
        return pixelType == kExrPixelHalf ? 2 : 4;
    }
};

struct ExrHeader {
    bool    isTiled = false;
    quint8  compression = kExrCompNone;
    qint32  xMin = 0, yMin = 0, xMax = -1, yMax = -1;
    quint32 tileXSize = 0, tileYSize = 0;
    quint8  tileMode = 0;
    qint64  offsetTablePos = 0;
    std::vector<ExrChannel> channels;

    int width() const noexcept { return int(qint64(xMax) - qint64(xMin) + 1); }
    int height() const noexcept { return int(qint64(yMax) - qint64(yMin) + 1); }
};

using detail::halfToFloat;
using detail::loadLe16;
using detail::loadLe32;
using detail::readLe32;
using detail::readLe32s;
using detail::readLe64;

bool readCString(QFile& f, QByteArray& out, int maxLen = 256) {
    out.clear();
    char ch = 0;
    while (out.size() <= maxLen) {
        if (f.read(&ch, 1) != 1) return false;
        if (ch == '\0') return true;
        out.append(ch);
    }
    return false;
}

float sanitizeExrSample(float v) noexcept {
    if (std::isnan(v)) return 0.0f;
    if (std::isinf(v)) return v > 0.0f ? kMaxFiniteHalf : 0.0f;
    return v;
}

float readSampleAsFloat(const unsigned char* p, qint32 pixelType) noexcept {
    if (pixelType == kExrPixelHalf) {
        return sanitizeExrSample(halfToFloat(loadLe16(p)));
    }
    if (pixelType == kExrPixelFloat) {
        const quint32 bits = loadLe32(p);
        float v = 0.0f;
        std::memcpy(&v, &bits, sizeof(v));
        return sanitizeExrSample(v);
    }
    // UINT channel normalized into [0, 1].
    const quint32 u = loadLe32(p);
    return float(double(u) / double(std::numeric_limits<quint32>::max()));
}

// OpenEXR predictor & byte de-interleaver (shared by RLE, ZIPS, and ZIP).
void exrReconstructPredictorAndDeinterleave(std::vector<unsigned char>& raw) {
    const size_t n = raw.size();
    if (n <= 1) return;
    // Undo delta predictor.
    for (size_t i = 1; i < n; ++i) {
        const int d = int(raw[i - 1]) + int(raw[i]) - 128;
        raw[i] = static_cast<unsigned char>(d & 0xFF);
    }
    // Undo even/odd byte split.
    std::vector<unsigned char> out(n);
    const size_t half = (n + 1) / 2;
    size_t t1 = 0;
    size_t t2 = half;
    size_t s = 0;
    while (s < n) {
        out[s++] = raw[t1++];
        if (s < n) out[s++] = raw[t2++];
    }
    raw.swap(out);
}

bool exrDecompressRle(const unsigned char* src, size_t srcLen,
                      std::vector<unsigned char>& out, size_t expectedLen) {
    if (expectedLen == 0) {
        out.clear();
        return true;
    }
    if (!src || srcLen == 0 || expectedLen > size_t(kMaxBlockBytes)) return false;
    out.clear();
    out.reserve(expectedLen);
    size_t i = 0;
    while (i < srcLen) {
        const int8_t count = static_cast<int8_t>(src[i++]);
        if (count < 0) {
            const size_t lit = size_t(-int(count));
            if (i + lit > srcLen || out.size() + lit > expectedLen) return false;
            out.insert(out.end(), src + i, src + i + lit);
            i += lit;
        } else {
            const size_t run = size_t(count) + 1;
            if (i >= srcLen || out.size() + run > expectedLen) return false;
            out.insert(out.end(), run, src[i++]);
        }
    }
    if (out.size() != expectedLen) return false;
    exrReconstructPredictorAndDeinterleave(out);
    return true;
}

bool exrDecompressZlib(const unsigned char* src, size_t srcLen,
                       std::vector<unsigned char>& out, size_t expectedLen) {
    if (expectedLen == 0) {
        out.clear();
        return true;
    }
    if (!src || srcLen == 0 || expectedLen > size_t(kMaxBlockBytes)) return false;
#if defined(JANUS_SVG_HAS_ZLIB)
    out.resize(expectedLen);
    uLongf dstLen = static_cast<uLongf>(expectedLen);
    const int rc = uncompress(out.data(), &dstLen, src, static_cast<uLong>(srcLen));
    if (rc != Z_OK || size_t(dstLen) != expectedLen) return false;
#else
    // Qt's qUncompress expects a 4-byte big-endian uncompressed length prefix
    // followed by a standard RFC 1950 zlib stream (identical to OpenEXR ZIP/ZIPS).
    QByteArray prefixed;
    prefixed.resize(int(srcLen + 4));
    detail::writeU32(reinterpret_cast<unsigned char*>(prefixed.data()), quint32(expectedLen), false);
    std::memcpy(prefixed.data() + 4, src, srcLen);
    const QByteArray inflated = qUncompress(prefixed);
    if (size_t(inflated.size()) != expectedLen) return false;
    out.assign(reinterpret_cast<const unsigned char*>(inflated.constData()),
               reinterpret_cast<const unsigned char*>(inflated.constData()) + expectedLen);
#endif
    exrReconstructPredictorAndDeinterleave(out);
    return true;
}

QString compressionTag(quint8 c) {
    switch (c) {
    case kExrCompNone: return QStringLiteral("NONE");
    case kExrCompRle:  return QStringLiteral("RLE");
    case kExrCompZips: return QStringLiteral("ZIPS");
    case kExrCompZip:  return QStringLiteral("ZIP");
    default:           return QStringLiteral("OTHER");
    }
}

QString pixelTypeTag(qint32 t) {
    switch (t) {
    case kExrPixelHalf:  return QStringLiteral("HALF");
    case kExrPixelFloat: return QStringLiteral("FLOAT");
    case kExrPixelUint:  return QStringLiteral("UINT");
    default:             return QStringLiteral("UNKNOWN");
    }
}

struct ChannelMapping {
    int r = -1;
    int g = -1;
    int b = -1;
    int a = -1;
    int y = -1;
};

ChannelMapping resolveChannelMapping(const std::vector<ExrChannel>& channels) {
    ChannelMapping m;
    const auto suffixMatches = [](const QString& name, const char* target) {
        return name.compare(QLatin1String(target), Qt::CaseInsensitive) == 0
            || name.endsWith(QLatin1Char('.') + QLatin1String(target), Qt::CaseInsensitive);
    };
    for (int i = 0; i < int(channels.size()); ++i) {
        const QString& n = channels[size_t(i)].name;
        if (n == QLatin1String("R")) m.r = i;
        else if (n == QLatin1String("G")) m.g = i;
        else if (n == QLatin1String("B")) m.b = i;
        else if (n == QLatin1String("A")) m.a = i;
        else if (n == QLatin1String("Y")) m.y = i;
    }
    if (m.r < 0 && m.g < 0 && m.b < 0 && m.y < 0) {
        for (int i = 0; i < int(channels.size()); ++i) {
            const QString& n = channels[size_t(i)].name;
            if (m.r < 0 && suffixMatches(n, "R")) m.r = i;
            else if (m.g < 0 && suffixMatches(n, "G")) m.g = i;
            else if (m.b < 0 && suffixMatches(n, "B")) m.b = i;
            else if (m.a < 0 && suffixMatches(n, "A")) m.a = i;
            else if (m.y < 0 && suffixMatches(n, "Y")) m.y = i;
        }
    }
    if (m.r < 0 && m.g < 0 && m.b < 0 && m.y < 0 && !channels.empty()) {
        if (channels.size() == 1) {
            m.y = 0;
        } else {
            m.r = 0;
            m.g = int(std::min<size_t>(1, channels.size() - 1));
            m.b = int(std::min<size_t>(2, channels.size() - 1));
            if (channels.size() >= 4) m.a = 3;
        }
    }
    return m;
}

bool parseExrHeader(QFile& f, ExrHeader& hdr, QString& error) {
    const qint64 fileSize = f.size();
    if (fileSize < 16) {
        error = qtTrId("OpenEXR 文件头不完整或已损坏。");
        return false;
    }
    quint32 magic = 0;
    quint32 verField = 0;
    if (!readLe32(f, magic) || magic != 0x01312F76U) {
        error = qtTrId("文件不是有效的 OpenEXR 格式。");
        return false;
    }
    if (!readLe32(f, verField)) {
        error = qtTrId("OpenEXR 文件头不完整或已损坏。");
        return false;
    }
    const quint32 version = verField & 0xFFU;
    if (version != 2U) {
        error = qtTrId("不支持的 OpenEXR 版本（仅支持 v2）。");
        return false;
    }
    if ((verField & 0x800U) != 0) {
        error = qtTrId("暂不支持 Deep OpenEXR 深度图像。");
        return false;
    }
    if ((verField & 0x1000U) != 0) {
        error = qtTrId("暂不支持多段（Multi-Part）OpenEXR 文件。");
        return false;
    }
    hdr.isTiled = (verField & 0x200U) != 0;

    bool hasChannels = false;
    bool hasCompression = false;
    bool hasDataWindow = false;
    bool hasTiles = false;

    bool headerTerminated = false;
    int attrCount = 0;
    while (attrCount < 2048) {
        QByteArray attrName;
        if (!readCString(f, attrName)) {
            error = qtTrId("OpenEXR 文件头属性损坏或未正常结束。");
            return false;
        }
        if (attrName.isEmpty()) {
            headerTerminated = true;
            break;   // End of header attributes.
        }
        ++attrCount;
        QByteArray attrType;
        if (!readCString(f, attrType)) {
            error = qtTrId("OpenEXR 文件头属性损坏或未正常结束。");
            return false;
        }
        qint32 attrSize = 0;
        if (!readLe32s(f, attrSize) || attrSize < 0 || f.pos() + attrSize > fileSize) {
            error = qtTrId("OpenEXR 属性长度无效或文件已截断。");
            return false;
        }
        const qint64 valueStart = f.pos();
        const qint64 valueEnd = valueStart + attrSize;

        if (attrName == "channels" && attrType == "chlist") {
            hdr.channels.clear();
            constexpr size_t kMaxExrChannels = 1024;
            while (f.pos() < valueEnd) {
                QByteArray chName;
                if (!readCString(f, chName) || f.pos() > valueEnd) {
                    error = qtTrId("OpenEXR 通道列表损坏。");
                    return false;
                }
                if (chName.isEmpty()) break;
                if (hdr.channels.size() >= kMaxExrChannels) {
                    error = qtTrId("OpenEXR 通道数量超出上限。");
                    return false;
                }
                qint32 ptype = 0, xs = 1, ys = 1;
                char pLinearAndReserved[4];
                if (f.pos() + 16 > valueEnd
                    || !readLe32s(f, ptype) || f.read(pLinearAndReserved, 4) != 4
                    || !readLe32s(f, xs) || !readLe32s(f, ys)) {
                    error = qtTrId("OpenEXR 通道列表已截断。");
                    return false;
                }
                if (ptype < kExrPixelUint || ptype > kExrPixelFloat || xs != 1 || ys != 1) {
                    error = qtTrId("暂不支持子采样或未知像素类型的 OpenEXR 通道。");
                    return false;
                }
                hdr.channels.push_back({QString::fromUtf8(chName), ptype, xs, ys});
            }
            hasChannels = !hdr.channels.empty();
        } else if (attrName == "compression" && attrType == "compression" && attrSize == 1) {
            char comp = 0;
            if (f.read(&comp, 1) == 1) {
                hdr.compression = quint8(comp);
                hasCompression = true;
            }
        } else if (attrName == "dataWindow" && attrType == "box2i" && attrSize == 16) {
            if (readLe32s(f, hdr.xMin) && readLe32s(f, hdr.yMin)
                && readLe32s(f, hdr.xMax) && readLe32s(f, hdr.yMax))
                hasDataWindow = true;
        } else if (attrName == "tiles" && attrType == "tiledesc" && attrSize == 9) {
            char mode = 0;
            if (readLe32(f, hdr.tileXSize) && readLe32(f, hdr.tileYSize)
                && f.read(&mode, 1) == 1) {
                hdr.tileMode = quint8(mode);
                hasTiles = true;
            }
        }

        if (!f.seek(valueEnd)) {
            error = qtTrId("OpenEXR 文件头定位失败。");
            return false;
        }
    }

    if (!headerTerminated) {
        error = qtTrId("OpenEXR 文件头属性过多或缺少结束标记。");
        return false;
    }
    if (!hasChannels || !hasCompression || !hasDataWindow) {
        error = qtTrId("OpenEXR 缺少必要的图像头属性（channels / compression / dataWindow）。");
        return false;
    }
    if (hdr.compression != kExrCompNone && hdr.compression != kExrCompRle
        && hdr.compression != kExrCompZips && hdr.compression != kExrCompZip) {
        error = qtTrId("暂不支持此 OpenEXR 压缩方式（当前支持无压缩、RLE、ZIPS、ZIP）。");
        return false;
    }
    const qint64 w64 = qint64(hdr.xMax) - qint64(hdr.xMin) + 1;
    const qint64 h64 = qint64(hdr.yMax) - qint64(hdr.yMin) + 1;
    if (w64 <= 0 || h64 <= 0 || w64 > 65536 || h64 > 65536) {
        error = qtTrId("OpenEXR 图像尺寸无效。");
        return false;
    }
    if (!fitsDecodeWorkingSet(QSize(int(w64), int(h64)), 16)) {
        error = qtTrId("OpenEXR 图像超出浮点解码内存预算，已中止解码。");
        return false;
    }
    if (hdr.isTiled && (!hasTiles || hdr.tileXSize == 0 || hdr.tileYSize == 0
                        || hdr.tileXSize > 65536U || hdr.tileYSize > 65536U)) {
        error = qtTrId("OpenEXR 瓦片描述信息无效。");
        return false;
    }
    hdr.offsetTablePos = f.pos();
    return true;
}

QImage initExrFloatCanvas(int w, int h, QString& error) {
    QImage image(w, h, QImage::Format_RGBA32FPx4);
    if (image.isNull()) {
        error = qtTrId("OpenEXR 浮点画布分配内存失败。");
        return {};
    }
    // Initialize default RGBA = (0, 0, 0, 1).
    for (int y = 0; y < h; ++y) {
        auto* dst = reinterpret_cast<float*>(image.scanLine(y));
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = 0.0f;
            dst[x * 4 + 1] = 0.0f;
            dst[x * 4 + 2] = 0.0f;
            dst[x * 4 + 3] = 1.0f;
        }
    }
    return image;
}

bool readExrOffsetTable(QFile& f, qint64 count, qint64 fileSize,
                        std::vector<quint64>& offsets, const QString& errMsg, QString& error) {
    offsets.resize(static_cast<size_t>(count));
    for (qint64 i = 0; i < count; ++i) {
        if (!readLe64(f, offsets[size_t(i)]) || offsets[size_t(i)] >= quint64(fileSize)) {
            error = errMsg;
            return false;
        }
    }
    return true;
}

bool decompressExrBlock(quint8 compression, const std::vector<unsigned char>& packed,
                        size_t expectedLen, std::vector<unsigned char>& raw) {
    if (compression == kExrCompNone || packed.size() == expectedLen) {
        if (packed.size() != expectedLen) return false;
        raw = packed;
        return true;
    }
    if (compression == kExrCompRle)
        return exrDecompressRle(packed.data(), packed.size(), raw, expectedLen);
    if (compression == kExrCompZips || compression == kExrCompZip)
        return exrDecompressZlib(packed.data(), packed.size(), raw, expectedLen);
    return false;
}

void unpackExrBlock(const unsigned char* raw, const ExrHeader& header, const ChannelMapping& cmap,
                    int dstX, int dstY, int bw, int bh, QImage& image, float& peakColor) {
    const int w = image.width();
    const int h = image.height();
    // OpenEXR stores block scanlines sequentially; within each scanline,
    // channels are stored planar in header order.
    size_t pos = 0;
    for (int row = 0; row < bh; ++row) {
        const int iy = dstY + row;
        auto* dst = (iy >= 0 && iy < h)
            ? reinterpret_cast<float*>(image.scanLine(iy)) : nullptr;
        for (int ci = 0; ci < int(header.channels.size()); ++ci) {
            const auto& ch = header.channels[size_t(ci)];
            const size_t bps = ch.bytesPerSample();
            const bool wanted = (ci == cmap.r || ci == cmap.g || ci == cmap.b
                              || ci == cmap.a || ci == cmap.y);
            if (dst && wanted) {
                for (int col = 0; col < bw; ++col) {
                    const int ix = dstX + col;
                    if (ix < 0 || ix >= w) continue;
                    const float v = readSampleAsFloat(raw + pos + size_t(col) * bps,
                                                      ch.pixelType);
                    float* px = dst + qsizetype(ix) * 4;
                    if (ci == cmap.y) {
                        px[0] = px[1] = px[2] = v;
                        peakColor = std::max(peakColor, v);
                    } else {
                        if (ci == cmap.r) { px[0] = v; peakColor = std::max(peakColor, v); }
                        if (ci == cmap.g) { px[1] = v; peakColor = std::max(peakColor, v); }
                        if (ci == cmap.b) { px[2] = v; peakColor = std::max(peakColor, v); }
                        if (ci == cmap.a) { px[3] = std::clamp(v, 0.0f, 1.0f); }
                    }
                }
            }
            pos += size_t(bw) * bps;
        }
    }
}

bool decodeExrScanlines(QFile& f, qint64 fileSize, const ExrHeader& header,
                        const ChannelMapping& cmap, size_t bytesPerPixelAllCh,
                        QImage& image, float& peakColor, QString& error) {
    const int w = header.width();
    const int h = header.height();
    const int linesPerBlock = (header.compression == kExrCompZip) ? 16 : 1;
    const int blockCount = (h + linesPerBlock - 1) / linesPerBlock;
    std::vector<quint64> offsets;
    if (!readExrOffsetTable(f, blockCount, fileSize, offsets,
                            qtTrId("OpenEXR 扫描线偏移表已截断或越界。"), error)) {
        return false;
    }
    std::vector<unsigned char> packed;
    std::vector<unsigned char> raw;
    for (int bi = 0; bi < blockCount; ++bi) {
        if (!f.seek(qint64(offsets[size_t(bi)]))) {
            error = qtTrId("OpenEXR 扫描线块定位失败。");
            return false;
        }
        qint32 yCoord = 0;
        qint32 packedSize = 0;
        if (!readLe32s(f, yCoord) || !readLe32s(f, packedSize)
            || packedSize < 0 || packedSize > kMaxBlockBytes
            || f.pos() + packedSize > fileSize) {
            error = qtTrId("OpenEXR 扫描线块已损坏或截断。");
            return false;
        }
        const int relY = int(qint64(yCoord) - qint64(header.yMin));
        if (relY < 0 || relY >= h) {
            error = qtTrId("OpenEXR 扫描线坐标越界。");
            return false;
        }
        const int bh = std::min(linesPerBlock, h - relY);
        if (bh <= 0
            || quint64(w) * quint64(bh) > quint64(kMaxBlockBytes) / std::max<size_t>(1, bytesPerPixelAllCh)) {
            error = qtTrId("OpenEXR 扫描线块超出单块内存上限。");
            return false;
        }
        const size_t expectedLen = size_t(w) * size_t(bh) * bytesPerPixelAllCh;
        packed.resize(size_t(packedSize));
        if (packedSize > 0
            && f.read(reinterpret_cast<char*>(packed.data()), packedSize) != packedSize) {
            error = qtTrId("OpenEXR 扫描线像素数据已截断。");
            return false;
        }
        if (!decompressExrBlock(header.compression, packed, expectedLen, raw)) {
            error = qtTrId("OpenEXR 扫描线解压失败，文件可能已损坏。");
            return false;
        }
        unpackExrBlock(raw.data(), header, cmap, 0, relY, w, bh, image, peakColor);
    }
    return true;
}

bool decodeExrTiles(QFile& f, qint64 fileSize, const ExrHeader& header,
                    const ChannelMapping& cmap, size_t bytesPerPixelAllCh,
                    QImage& image, float& peakColor, QString& error) {
    const int w = header.width();
    const int h = header.height();
    const qint64 tileW = qint64(header.tileXSize);
    const qint64 tileH = qint64(header.tileYSize);
    const qint64 numTilesX = (qint64(w) + tileW - 1) / tileW;
    const qint64 numTilesY = (qint64(h) + tileH - 1) / tileH;
    const qint64 level0Tiles = numTilesX * numTilesY;
    if (numTilesX <= 0 || numTilesY <= 0 || level0Tiles <= 0 || level0Tiles > 1'000'000) {
        error = qtTrId("OpenEXR 瓦片数量异常。");
        return false;
    }
    std::vector<quint64> offsets;
    if (!readExrOffsetTable(f, level0Tiles, fileSize, offsets,
                            qtTrId("OpenEXR 瓦片偏移表已截断或越界。"), error)) {
        return false;
    }
    std::vector<unsigned char> packed;
    std::vector<unsigned char> raw;
    for (qint64 ti = 0; ti < level0Tiles; ++ti) {
        if (!f.seek(qint64(offsets[size_t(ti)]))) {
            error = qtTrId("OpenEXR 瓦片定位失败。");
            return false;
        }
        qint32 tx = 0, ty = 0, lx = 0, ly = 0, packedSize = 0;
        if (!readLe32s(f, tx) || !readLe32s(f, ty) || !readLe32s(f, lx)
            || !readLe32s(f, ly) || !readLe32s(f, packedSize)
            || packedSize < 0 || packedSize > kMaxBlockBytes
            || f.pos() + packedSize > fileSize) {
            error = qtTrId("OpenEXR 瓦片块已损坏或截断。");
            return false;
        }
        if (lx != 0 || ly != 0) continue;
        if (tx < 0 || ty < 0 || qint64(tx) >= numTilesX || qint64(ty) >= numTilesY) {
            error = qtTrId("OpenEXR 瓦片坐标越界。");
            return false;
        }
        const qint64 dstX64 = qint64(tx) * tileW;
        const qint64 dstY64 = qint64(ty) * tileH;
        if (dstX64 < 0 || dstY64 < 0 || dstX64 >= w || dstY64 >= h) {
            error = qtTrId("OpenEXR 瓦片坐标越界。");
            return false;
        }
        const int dstX = int(dstX64);
        const int dstY = int(dstY64);
        const int bw = int(std::min<qint64>(tileW, qint64(w) - dstX64));
        const int bh = int(std::min<qint64>(tileH, qint64(h) - dstY64));
        if (bw <= 0 || bh <= 0
            || quint64(bw) * quint64(bh) > quint64(kMaxBlockBytes) / std::max<size_t>(1, bytesPerPixelAllCh)) {
            error = qtTrId("OpenEXR 瓦片块超出单块内存上限。");
            return false;
        }
        const size_t expectedLen = size_t(bw) * size_t(bh) * bytesPerPixelAllCh;
        packed.resize(size_t(packedSize));
        if (packedSize > 0
            && f.read(reinterpret_cast<char*>(packed.data()), packedSize) != packedSize) {
            error = qtTrId("OpenEXR 瓦片像素数据已截断。");
            return false;
        }
        if (!decompressExrBlock(header.compression, packed, expectedLen, raw)) {
            error = qtTrId("OpenEXR 瓦片解压失败，文件可能已损坏。");
            return false;
        }
        unpackExrBlock(raw.data(), header, cmap, dstX, dstY, bw, bh, image, peakColor);
    }
    return true;
}

void attachExrImageMetadata(QImage& image, const ExrHeader& header,
                            const ChannelMapping& cmap, float peakColor) {
    image.setColorSpace(QColorSpace::SRgbLinear);
    QStringList chNames;
    for (const auto& ch : header.channels) chNames << ch.name;
    image.setText(QStringLiteral("janus:proFormat"), QStringLiteral("EXR"));
    image.setText(QStringLiteral("janus:hdrLinear"), QStringLiteral("true"));
    image.setText(QStringLiteral("janus:exrChannels"), chNames.join(QLatin1Char(',')));
    image.setText(QStringLiteral("janus:exrHasAlpha"),
                  cmap.a >= 0 ? QStringLiteral("true") : QStringLiteral("false"));
    image.setText(QStringLiteral("janus:exrCompression"), compressionTag(header.compression));
    image.setText(QStringLiteral("janus:exrPixelType"),
                  pixelTypeTag(header.channels.front().pixelType));
    image.setText(QStringLiteral("janus:exrPeak"), QString::number(double(peakColor), 'f', 2));
}

class ExrImageStream final : public IImageStream, public IDiagnosticImageStream {
public:
    ExrImageStream(QString filePath, ExrHeader header)
        : m_filePath(std::move(filePath)), m_header(std::move(header)) {}

    QSize   size() const noexcept override { return QSize(m_header.width(), m_header.height()); }
    int     frameCount() const noexcept override { return 1; }
    QString lastError() const override { return m_error; }

    QImage readFrame(int index) override {
        if (index != 0) return {};
        janus::base::HeavyWorkPermit permit;
        QFile f(m_filePath);
        if (!f.open(QIODevice::ReadOnly) || !f.seek(m_header.offsetTablePos)) {
            m_error = qtTrId("无法读取 OpenEXR 像素数据。");
            return {};
        }

        QImage image = initExrFloatCanvas(m_header.width(), m_header.height(), m_error);
        if (image.isNull()) return {};

        const ChannelMapping cmap = resolveChannelMapping(m_header.channels);
        size_t bytesPerPixelAllCh = 0;
        for (const auto& ch : m_header.channels) bytesPerPixelAllCh += ch.bytesPerSample();
        float peakColor = 0.0f;

        const qint64 fileSize = f.size();
        const bool ok = m_header.isTiled
            ? decodeExrTiles(f, fileSize, m_header, cmap, bytesPerPixelAllCh, image, peakColor, m_error)
            : decodeExrScanlines(f, fileSize, m_header, cmap, bytesPerPixelAllCh, image, peakColor, m_error);
        if (!ok) return {};

        attachExrImageMetadata(image, m_header, cmap, peakColor);
        return image;
    }

    QImage readFrameScaled(int index, const QSize& targetSize) override {
        QImage full = readFrame(index);
        if (full.isNull() || targetSize.isEmpty()
            || (full.width() <= targetSize.width() && full.height() <= targetSize.height())) {
            return full;
        }
        const QSize dstSize = full.size().scaled(targetSize, Qt::KeepAspectRatio);
        if (dstSize.isEmpty()) return full;
        return detail::downsampleFloatRgba(full, dstSize);
    }

private:
    QString   m_filePath;
    ExrHeader m_header;
    QString   m_error;
};

}  // namespace

bool ExrImageSource::canHandle(const QByteArray& magicHeader, const QString& filePath) const {
    if (magicHeader.size() >= 4
        && quint8(magicHeader[0]) == 0x76U && quint8(magicHeader[1]) == 0x2FU
        && quint8(magicHeader[2]) == 0x31U && quint8(magicHeader[3]) == 0x01U) {
        return true;
    }
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext != QLatin1String("exr")) return false;
    if (magicHeader.startsWith("\x89PNG") || magicHeader.startsWith("\xFF\xD8\xFF")
        || magicHeader.startsWith("8BPS"))
        return false;
    return true;
}

std::unique_ptr<IImageStream> ExrImageSource::open(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;
    ExrHeader hdr;
    QString error;
    if (!parseExrHeader(f, hdr, error))
        return std::make_unique<detail::DiagnosticImageStream>(error);
    return std::make_unique<ExrImageStream>(filePath, std::move(hdr));
}

QStringList ExrImageSource::supportedExtensions() const {
    return {QStringLiteral("exr")};
}

}  // namespace janus::core
