#include "PsdImageSource.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRgb>
#include <QRgba64>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace janus::core {
namespace {

constexpr quint16 kPsdColorGrayscale = 1;
constexpr quint16 kPsdColorRgb       = 3;
constexpr quint16 kPsdColorCmyk      = 4;

constexpr quint16 kPsdResIccProfile  = 0x040F;
constexpr quint16 kPsdResVersionInfo = 0x0421;

struct PsdHeader {
    quint16 version = 0;   // 1 = PSD, 2 = PSB
    quint16 channels = 0;
    quint32 height = 0;
    quint32 width = 0;
    quint16 depth = 0;
    quint16 colorMode = 0;
    qint64  imageDataOffset = 0;
    bool    hasRealMergedData = true;
    bool    hasMergedTransparency = false;
    int     layerCount = 0;
    QByteArray iccProfile;
};

class PsdDiagnosticStream final : public IImageStream, public IDiagnosticImageStream {
public:
    explicit PsdDiagnosticStream(QString error, QSize size = {})
        : m_error(std::move(error)), m_size(size) {}

    QSize   size() const noexcept override { return m_size; }
    int     frameCount() const noexcept override { return 1; }
    QImage  readFrame(int) override { return {}; }
    QString lastError() const override { return m_error; }

private:
    QString m_error;
    QSize   m_size;
};

bool readBe16(QFile& f, quint16& out) {
    unsigned char buf[2];
    if (f.read(reinterpret_cast<char*>(buf), 2) != 2) return false;
    out = quint16((quint16(buf[0]) << 8) | quint16(buf[1]));
    return true;
}

bool readBe32(QFile& f, quint32& out) {
    unsigned char buf[4];
    if (f.read(reinterpret_cast<char*>(buf), 4) != 4) return false;
    out = (quint32(buf[0]) << 24) | (quint32(buf[1]) << 16)
        | (quint32(buf[2]) << 8) | quint32(buf[3]);
    return true;
}

bool readBe64(QFile& f, quint64& out) {
    unsigned char buf[8];
    if (f.read(reinterpret_cast<char*>(buf), 8) != 8) return false;
    out = 0;
    for (int i = 0; i < 8; ++i) out = (out << 8) | quint64(buf[i]);
    return true;
}

bool skipBytes(QFile& f, quint64 count, qint64 fileSize) {
    const qint64 pos = f.pos();
    if (pos < 0 || pos > fileSize || count > quint64(fileSize - pos)) return false;
    return f.seek(pos + qint64(count));
}

bool decodePackBitsRow(const unsigned char* src, size_t srcLen,
                       unsigned char* dst, size_t dstLen) {
    size_t si = 0;
    size_t di = 0;
    while (di < dstLen) {
        if (si >= srcLen) return false;
        const int8_t hdr = static_cast<int8_t>(src[si++]);
        if (hdr >= 0) {
            const size_t run = size_t(hdr) + 1;
            if (si + run > srcLen || di + run > dstLen) return false;
            std::memcpy(dst + di, src + si, run);
            si += run;
            di += run;
        } else if (hdr != -128) {
            const size_t run = size_t(1 - int(hdr));
            if (si >= srcLen || di + run > dstLen) return false;
            std::memset(dst + di, src[si++], run);
            di += run;
        }
    }
    return true;
}

QString colorModeTag(quint16 mode) {
    switch (mode) {
    case kPsdColorGrayscale: return QStringLiteral("Grayscale");
    case kPsdColorRgb:       return QStringLiteral("RGB");
    case kPsdColorCmyk:      return QStringLiteral("CMYK");
    default:                 return QStringLiteral("Other");
    }
}

bool parsePsdHeader(QFile& f, PsdHeader& hdr, QString& error) {
    const qint64 fileSize = f.size();
    if (fileSize < 26) {
        error = qtTrId("PSD/PSB 文件头不完整或已损坏。");
        return false;
    }
    char sig[4];
    if (f.read(sig, 4) != 4 || std::memcmp(sig, "8BPS", 4) != 0) {
        error = qtTrId("文件不是有效的 PSD/PSB 格式。");
        return false;
    }
    if (!readBe16(f, hdr.version) || (hdr.version != 1 && hdr.version != 2)) {
        error = qtTrId("不支持的 PSD/PSB 文件版本。");
        return false;
    }
    char reserved[6];
    if (f.read(reserved, 6) != 6) {
        error = qtTrId("PSD/PSB 文件头不完整或已损坏。");
        return false;
    }
    if (!readBe16(f, hdr.channels) || !readBe32(f, hdr.height) || !readBe32(f, hdr.width)
        || !readBe16(f, hdr.depth) || !readBe16(f, hdr.colorMode)) {
        error = qtTrId("PSD/PSB 文件头不完整或已损坏。");
        return false;
    }
    if (hdr.width == 0 || hdr.height == 0 || hdr.channels == 0 || hdr.channels > 56) {
        error = qtTrId("PSD/PSB 图像尺寸或通道数无效。");
        return false;
    }
    const quint32 maxSide = hdr.version == 2 ? 300000U : 30000U;
    if (hdr.width > maxSide || hdr.height > maxSide) {
        error = qtTrId("PSD/PSB 图像尺寸超出规范上限。");
        return false;
    }
    if (hdr.depth != 8 && hdr.depth != 16) {
        error = qtTrId("暂不支持 %1 位 PSD/PSB 预览（当前支持 8/16 位合成预览）。").arg(hdr.depth);
        return false;
    }
    const int minCh = hdr.colorMode == kPsdColorGrayscale ? 1
                    : hdr.colorMode == kPsdColorRgb       ? 3
                    : hdr.colorMode == kPsdColorCmyk      ? 4 : 0;
    if (minCh == 0 || hdr.channels < minCh) {
        error = qtTrId("暂不支持此 PSD/PSB 颜色模式的合成预览（当前支持 RGB、灰度、CMYK）。");
        return false;
    }
    const qint64 bytesPerSample = hdr.depth == 16 ? 2 : 1;
    const qint64 peakBpp = qint64(std::min<quint16>(hdr.channels, 5)) * bytesPerSample
                         + (hdr.depth == 16 ? 8 : 4);
    // Account for worst-case PSB RLE scanline byte-count table (channels * height * 4 bytes).
    const qint64 rleTableBytes = qint64(hdr.channels) * qint64(hdr.height) * 4;
    if (!fitsDecodeWorkingSet(QSize(int(hdr.width), int(hdr.height)), peakBpp, rleTableBytes)) {
        error = qtTrId("PSD/PSB 合成预览超出内存预算，已中止解码。");
        return false;
    }

    // Section 2: Color Mode Data
    quint32 colorDataLen = 0;
    if (!readBe32(f, colorDataLen) || !skipBytes(f, colorDataLen, fileSize)) {
        error = qtTrId("PSD/PSB 色彩数据区已截断。");
        return false;
    }

    // Section 3: Image Resources (check 0x0421 VersionInfo & 0x040F ICC Profile)
    quint32 resLen = 0;
    if (!readBe32(f, resLen)) {
        error = qtTrId("PSD/PSB 资源区已截断。");
        return false;
    }
    const qint64 resStart = f.pos();
    const qint64 resEnd = resStart + qint64(resLen);
    if (resEnd > fileSize) {
        error = qtTrId("PSD/PSB 资源区已截断。");
        return false;
    }
    while (f.pos() + 12 <= resEnd) {
        char resSig[4];
        if (f.read(resSig, 4) != 4 || std::memcmp(resSig, "8BIM", 4) != 0) break;
        quint16 resId = 0;
        if (!readBe16(f, resId)) break;
        char nameLenCh = 0;
        if (f.read(&nameLenCh, 1) != 1) break;
        const quint32 nameLen = quint8(nameLenCh);
        // Pascal string padded to even total length including the length byte.
        const quint32 paddedNameSkip = nameLen + ((nameLen + 1) % 2);
        if (!skipBytes(f, paddedNameSkip, resEnd)) break;
        quint32 blockSize = 0;
        if (!readBe32(f, blockSize)) break;
        const qint64 blockStart = f.pos();
        const quint64 paddedBlock = quint64(blockSize) + (blockSize & 1U);
        if (blockStart + qint64(blockSize) > resEnd) break;
        if (resId == kPsdResVersionInfo && blockSize >= 5) {
            quint32 ver = 0;
            char mergedFlag = 1;
            if (readBe32(f, ver) && f.read(&mergedFlag, 1) == 1)
                hdr.hasRealMergedData = (mergedFlag != 0);
        } else if (resId == kPsdResIccProfile && blockSize > 0 && blockSize <= 4 * 1024 * 1024) {
            hdr.iccProfile = f.read(qint64(blockSize));
        }
        if (!f.seek(blockStart) || !skipBytes(f, paddedBlock, resEnd)) break;
    }
    if (!f.seek(resEnd)) {
        error = qtTrId("PSD/PSB 资源区定位失败。");
        return false;
    }

    // Section 4: Layer and Mask Information (read layer count only, skip payload)
    quint64 layerMaskLen = 0;
    if (hdr.version == 2) {
        if (!readBe64(f, layerMaskLen)) {
            error = qtTrId("PSD/PSB 图层区已截断。");
            return false;
        }
    } else {
        quint32 len32 = 0;
        if (!readBe32(f, len32)) {
            error = qtTrId("PSD/PSB 图层区已截断。");
            return false;
        }
        layerMaskLen = len32;
    }
    const qint64 layerStart = f.pos();
    if (layerMaskLen > quint64(fileSize - layerStart)) {
        error = qtTrId("PSD/PSB 图层区已截断。");
        return false;
    }
    if (layerMaskLen >= (hdr.version == 2 ? 10ULL : 6ULL)) {
        quint64 layerInfoLen = 0;
        bool okLen = false;
        if (hdr.version == 2) okLen = readBe64(f, layerInfoLen);
        else {
            quint32 l32 = 0;
            okLen = readBe32(f, l32);
            layerInfoLen = l32;
        }
        if (okLen && layerInfoLen >= 2) {
            quint16 rawCount = 0;
            if (readBe16(f, rawCount)) {
                const int16_t signedCount = static_cast<int16_t>(rawCount);
                hdr.hasMergedTransparency = signedCount < 0;
                hdr.layerCount = std::abs(int(signedCount));
            }
        }
    }
    if (!f.seek(layerStart + qint64(layerMaskLen))) {
        error = qtTrId("PSD/PSB 图层区定位失败。");
        return false;
    }

    if (!hdr.hasRealMergedData) {
        error = qtTrId("该 PSD/PSB 文件未启用「最大兼容」，不包含合成预览图像。");
        return false;
    }
    if (f.pos() + 2 > fileSize) {
        error = qtTrId("PSD/PSB 缺少合成预览数据或文件已截断。");
        return false;
    }
    hdr.imageDataOffset = f.pos();
    return true;
}

class PsdImageStream final : public IImageStream, public IDiagnosticImageStream {
public:
    PsdImageStream(QString filePath, PsdHeader header)
        : m_filePath(std::move(filePath)), m_header(std::move(header)) {}

    QSize size() const noexcept override {
        return QSize(int(m_header.width), int(m_header.height));
    }
    int frameCount() const noexcept override { return 1; }
    QString lastError() const override { return m_error; }

    QImage readFrame(int index) override {
        if (index != 0) return {};
        janus::base::HeavyWorkPermit permit;
        QFile f(m_filePath);
        if (!f.open(QIODevice::ReadOnly) || !f.seek(m_header.imageDataOffset)) {
            m_error = qtTrId("无法读取 PSD/PSB 合成预览数据。");
            return {};
        }
        quint16 compression = 0;
        if (!readBe16(f, compression)) {
            m_error = qtTrId("PSD/PSB 合成预览数据已截断。");
            return {};
        }
        if (compression != 0 && compression != 1) {
            m_error = qtTrId("暂不支持 ZIP 压缩的 PSD/PSB 合成数据。");
            return {};
        }

        const int w = int(m_header.width);
        const int h = int(m_header.height);
        const int colorCh = m_header.colorMode == kPsdColorGrayscale ? 1
                          : m_header.colorMode == kPsdColorRgb       ? 3 : 4;
        const bool hasAlpha = m_header.channels > colorCh
            && (m_header.hasMergedTransparency || m_header.channels == colorCh + 1);
        const int neededCh = hasAlpha ? (colorCh + 1) : colorCh;
        const int totalCh = int(m_header.channels);
        const size_t bytesPerSample = m_header.depth == 16 ? 2 : 1;
        const size_t rowBytes = size_t(w) * bytesPerSample;

        std::vector<std::vector<unsigned char>> planes(static_cast<size_t>(neededCh));
        for (auto& plane : planes) plane.resize(rowBytes * size_t(h));

        if (compression == 0) {
            for (int c = 0; c < neededCh; ++c) {
                const qint64 want = qint64(planes[size_t(c)].size());
                if (f.read(reinterpret_cast<char*>(planes[size_t(c)].data()), want) != want) {
                    m_error = qtTrId("PSD/PSB 原始合成像素数据不完整。");
                    return {};
                }
            }
        } else {
            const size_t totalRows = size_t(totalCh) * size_t(h);
            std::vector<quint32> byteCounts(totalRows);
            for (size_t i = 0; i < totalRows; ++i) {
                if (m_header.version == 2) {
                    if (!readBe32(f, byteCounts[i])) {
                        m_error = qtTrId("PSB RLE 行长度表已截断。");
                        return {};
                    }
                } else {
                    quint16 c16 = 0;
                    if (!readBe16(f, c16)) {
                        m_error = qtTrId("PSD RLE 行长度表已截断。");
                        return {};
                    }
                    byteCounts[i] = c16;
                }
                // Worst-case PackBits expansion for a single scanline is <= 2*rowBytes + 64.
                if (byteCounts[i] > rowBytes * 2 + 128) {
                    m_error = qtTrId("PSD/PSB RLE 行压缩长度异常。");
                    return {};
                }
            }
            std::vector<unsigned char> packed;
            for (int c = 0; c < neededCh; ++c) {
                auto& dstPlane = planes[size_t(c)];
                for (int y = 0; y < h; ++y) {
                    const quint32 packedLen = byteCounts[size_t(c) * size_t(h) + size_t(y)];
                    packed.resize(packedLen);
                    if (packedLen > 0
                        && f.read(reinterpret_cast<char*>(packed.data()), qint64(packedLen))
                               != qint64(packedLen)) {
                        m_error = qtTrId("PSD/PSB RLE 压缩数据已截断。");
                        return {};
                    }
                    if (!decodePackBitsRow(packed.data(), packed.size(),
                                           dstPlane.data() + size_t(y) * rowBytes, rowBytes)) {
                        m_error = qtTrId("PSD/PSB RLE 压缩数据损坏。");
                        return {};
                    }
                }
            }
        }

        QImage image(w, h, m_header.depth == 16 ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
        if (image.isNull()) {
            m_error = qtTrId("PSD/PSB 合成预览分配内存失败。");
            return {};
        }

        const auto readU16Be = [](const unsigned char* p) noexcept -> quint16 {
            return quint16((quint16(p[0]) << 8) | quint16(p[1]));
        };

        if (m_header.depth == 8) {
            for (int y = 0; y < h; ++y) {
                auto* dst = reinterpret_cast<QRgb*>(image.scanLine(y));
                const size_t rowOff = size_t(y) * rowBytes;
                for (int x = 0; x < w; ++x) {
                    quint8 r = 0, g = 0, b = 0, a = 255;
                    if (m_header.colorMode == kPsdColorGrayscale) {
                        r = g = b = planes[0][rowOff + size_t(x)];
                        if (hasAlpha) a = planes[1][rowOff + size_t(x)];
                    } else if (m_header.colorMode == kPsdColorRgb) {
                        r = planes[0][rowOff + size_t(x)];
                        g = planes[1][rowOff + size_t(x)];
                        b = planes[2][rowOff + size_t(x)];
                        if (hasAlpha) a = planes[3][rowOff + size_t(x)];
                    } else {
                        // Adobe PSD CMYK stores inverted ink values (255 = 0% ink, 0 = 100% ink).
                        const float c = planes[0][rowOff + size_t(x)] / 255.0f;
                        const float m = planes[1][rowOff + size_t(x)] / 255.0f;
                        const float yv = planes[2][rowOff + size_t(x)] / 255.0f;
                        const float k = planes[3][rowOff + size_t(x)] / 255.0f;
                        r = quint8(std::clamp(int(std::lround(c * k * 255.0f)), 0, 255));
                        g = quint8(std::clamp(int(std::lround(m * k * 255.0f)), 0, 255));
                        b = quint8(std::clamp(int(std::lround(yv * k * 255.0f)), 0, 255));
                        if (hasAlpha) a = planes[4][rowOff + size_t(x)];
                    }
                    dst[x] = qRgba(r, g, b, a);
                }
            }
        } else {
            for (int y = 0; y < h; ++y) {
                auto* dst = reinterpret_cast<QRgba64*>(image.scanLine(y));
                const size_t rowOff = size_t(y) * rowBytes;
                for (int x = 0; x < w; ++x) {
                    const size_t pxOff = rowOff + size_t(x) * 2;
                    quint16 r = 0, g = 0, b = 0, a = 65535;
                    if (m_header.colorMode == kPsdColorGrayscale) {
                        r = g = b = readU16Be(planes[0].data() + pxOff);
                        if (hasAlpha) a = readU16Be(planes[1].data() + pxOff);
                    } else if (m_header.colorMode == kPsdColorRgb) {
                        r = readU16Be(planes[0].data() + pxOff);
                        g = readU16Be(planes[1].data() + pxOff);
                        b = readU16Be(planes[2].data() + pxOff);
                        if (hasAlpha) a = readU16Be(planes[3].data() + pxOff);
                    } else {
                        const float c = readU16Be(planes[0].data() + pxOff) / 65535.0f;
                        const float m = readU16Be(planes[1].data() + pxOff) / 65535.0f;
                        const float yv = readU16Be(planes[2].data() + pxOff) / 65535.0f;
                        const float k = readU16Be(planes[3].data() + pxOff) / 65535.0f;
                        r = quint16(std::clamp(int(std::lround(c * k * 65535.0f)), 0, 65535));
                        g = quint16(std::clamp(int(std::lround(m * k * 65535.0f)), 0, 65535));
                        b = quint16(std::clamp(int(std::lround(yv * k * 65535.0f)), 0, 65535));
                        if (hasAlpha) a = readU16Be(planes[4].data() + pxOff);
                    }
                    dst[x] = qRgba64(r, g, b, a);
                }
            }
        }

        if (m_header.colorMode != kPsdColorCmyk && !m_header.iccProfile.isEmpty()) {
            const QColorSpace cs = QColorSpace::fromIccProfile(m_header.iccProfile);
            if (cs.isValid()) image.setColorSpace(cs);
        }
        image.setText(QStringLiteral("janus:proFormat"),
                      m_header.version == 2 ? QStringLiteral("PSB") : QStringLiteral("PSD"));
        image.setText(QStringLiteral("janus:psdComposite"), QStringLiteral("true"));
        image.setText(QStringLiteral("janus:psdColorMode"), colorModeTag(m_header.colorMode));
        image.setText(QStringLiteral("janus:psdDepth"), QString::number(m_header.depth));
        image.setText(QStringLiteral("janus:psdLayerCount"), QString::number(m_header.layerCount));
        return image;
    }

    QImage readFrameScaled(int index, const QSize& targetSize) override {
        QImage full = readFrame(index);
        if (full.isNull() || targetSize.isEmpty()
            || (full.width() <= targetSize.width() && full.height() <= targetSize.height())) {
            return full;
        }
        QImage scaled = full.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (scaled.isNull()) return full;
        for (const QString& key : full.textKeys()) scaled.setText(key, full.text(key));
        return scaled;
    }

private:
    QString   m_filePath;
    PsdHeader m_header;
    QString   m_error;
};

}  // namespace

bool PsdImageSource::canHandle(const QByteArray& magicHeader, const QString& filePath) const {
    if (magicHeader.startsWith("8BPS")) return true;
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext != QLatin1String("psd") && ext != QLatin1String("psb")) return false;
    // Allow renamed standard formats (e.g. PNG/JPEG/EXR with .psd suffix) to fall through.
    if (magicHeader.startsWith("\x89PNG") || magicHeader.startsWith("\xFF\xD8\xFF")
        || magicHeader.startsWith("\x76\x2F\x31\x01"))
        return false;
    return true;
}

std::unique_ptr<IImageStream> PsdImageSource::open(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;
    PsdHeader hdr;
    QString error;
    if (!parsePsdHeader(f, hdr, error))
        return std::make_unique<PsdDiagnosticStream>(error);
    return std::make_unique<PsdImageStream>(filePath, std::move(hdr));
}

QStringList PsdImageSource::supportedExtensions() const {
    return {QStringLiteral("psd"), QStringLiteral("psb")};
}

}  // namespace janus::core
