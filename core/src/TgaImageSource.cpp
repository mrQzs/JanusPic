#include "TgaImageSource.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"

#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRgb>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace janus::core {
namespace {

constexpr qint64 kMaxTgaFileBytes = 512LL * 1024 * 1024;  // 512 MiB cap

struct TgaHeader {
    quint8  idLength     = 0;
    quint8  colorMapType = 0;
    quint8  imageType    = 0;
    quint16 cmFirstEntry = 0;
    quint16 cmLength     = 0;
    quint8  cmEntrySize  = 0;
    quint16 width        = 0;
    quint16 height       = 0;
    quint8  pixelDepth   = 0;
    quint8  descriptor   = 0;

    bool isColorMapped() const noexcept { return imageType == 1 || imageType == 9; }
    bool isTrueColor()   const noexcept { return imageType == 2 || imageType == 10; }
    bool isGrayscale()   const noexcept { return imageType == 3 || imageType == 11; }
    bool isRle()         const noexcept { return imageType == 9 || imageType == 10 || imageType == 11; }
    int  alphaBits()     const noexcept { return int(descriptor & 0x0FU); }
    bool rightToLeft()   const noexcept { return (descriptor & 0x10U) != 0; }
    bool topToBottom()   const noexcept { return (descriptor & 0x20U) != 0; }
    int  bytesPerPixel() const noexcept { return (int(pixelDepth) + 7) / 8; }
    int  cmEntryBytes()  const noexcept { return (int(cmEntrySize) + 7) / 8; }
};

inline quint16 loadLe16(const unsigned char* p) noexcept {
    return quint16(quint16(p[0]) | (quint16(p[1]) << 8));
}

inline int expand5To8(int v) noexcept {
    return (v << 3) | (v >> 2);
}

inline QRgb decodeColorEntry(const unsigned char* p, int depth, int alphaBits) noexcept {
    switch (depth) {
    case 15:
    case 16: {
        const quint16 v = loadLe16(p);
        const int b = expand5To8(int(v & 0x1FU));
        const int g = expand5To8(int((v >> 5) & 0x1FU));
        const int r = expand5To8(int((v >> 10) & 0x1FU));
        const int a = (depth == 16 && alphaBits == 1) ? ((v & 0x8000U) ? 255 : 0) : 255;
        return qRgba(r, g, b, a);
    }
    case 24:
        return qRgba(p[2], p[1], p[0], 255);
    case 32:
        return qRgba(p[2], p[1], p[0], p[3]);
    default:
        return qRgba(0, 0, 0, 255);
    }
}

bool parseTgaHeader(QFile& f, TgaHeader& hdr, qint64& dataOffset) {
    const qint64 fileSize = f.size();
    if (fileSize < 18 || fileSize > kMaxTgaFileBytes) return false;

    unsigned char raw[18];
    if (f.read(reinterpret_cast<char*>(raw), 18) != 18) return false;

    hdr.idLength     = raw[0];
    hdr.colorMapType = raw[1];
    hdr.imageType    = raw[2];
    hdr.cmFirstEntry = loadLe16(raw + 3);
    hdr.cmLength     = loadLe16(raw + 5);
    hdr.cmEntrySize  = raw[7];
    hdr.width        = loadLe16(raw + 12);
    hdr.height       = loadLe16(raw + 14);
    hdr.pixelDepth   = raw[16];
    hdr.descriptor   = raw[17];

    if (hdr.width == 0 || hdr.height == 0) return false;
    if (hdr.colorMapType != 0 && hdr.colorMapType != 1) return false;
    // Reject obsolete interleaved TGA descriptors (bits 6..7 != 0).
    if ((hdr.descriptor & 0xC0U) != 0) return false;

    if (hdr.isColorMapped()) {
        if (hdr.colorMapType != 1 || hdr.cmLength == 0) return false;
        if (hdr.pixelDepth != 8 && hdr.pixelDepth != 16) return false;
        if (hdr.cmEntrySize != 15 && hdr.cmEntrySize != 16
            && hdr.cmEntrySize != 24 && hdr.cmEntrySize != 32) {
            return false;
        }
    } else if (hdr.isTrueColor()) {
        if (hdr.pixelDepth != 15 && hdr.pixelDepth != 16
            && hdr.pixelDepth != 24 && hdr.pixelDepth != 32) {
            return false;
        }
    } else if (hdr.isGrayscale()) {
        if (hdr.pixelDepth != 8 && hdr.pixelDepth != 16) return false;
    } else {
        return false;
    }

    const QSize imgSize(int(hdr.width), int(hdr.height));
    const qint64 pixels = qint64(hdr.width) * qint64(hdr.height);
    if (pixels > kHardMaxDecodePixels) return false;

    const qint64 cmBytes = hdr.colorMapType == 1
                               ? qint64(hdr.cmLength) * qint64(hdr.cmEntryBytes())
                               : 0;
    dataOffset = 18 + qint64(hdr.idLength) + cmBytes;
    if (dataOffset > fileSize) return false;

    // Peak working set: decoded ARGB32 output (4 Bpp) + file payload buffer.
    const qint64 payloadBytes = fileSize - dataOffset;
    if (!fitsDecodeWorkingSet(imgSize, 4, payloadBytes)) return false;

    return true;
}

class TgaImageStream final : public IImageStream {
public:
    TgaImageStream(QString filePath, TgaHeader header, qint64 dataOffset)
        : m_filePath(std::move(filePath)), m_header(header), m_dataOffset(dataOffset) {}

    QSize size() const noexcept override {
        return QSize(int(m_header.width), int(m_header.height));
    }
    int frameCount() const noexcept override { return 1; }

    QImage readFrame(int index) override {
        if (index != 0) return {};
        janus::base::HeavyWorkPermit permit;

        QFile f(m_filePath);
        if (!f.open(QIODevice::ReadOnly)) return {};
        const qint64 fileSize = f.size();
        if (fileSize > kMaxTgaFileBytes || m_dataOffset > fileSize) return {};

        std::vector<QRgb> palette;
        if (m_header.colorMapType == 1) {
            const qint64 cmOffset = 18 + qint64(m_header.idLength);
            const qint64 cmBytes = qint64(m_header.cmLength) * qint64(m_header.cmEntryBytes());
            if (cmOffset + cmBytes > fileSize || !f.seek(cmOffset)) return {};
            const QByteArray rawCm = f.read(cmBytes);
            if (rawCm.size() != cmBytes) return {};
            if (m_header.isColorMapped()) {
                palette.resize(m_header.cmLength);
                const auto* cmPtr = reinterpret_cast<const unsigned char*>(rawCm.constData());
                const int entryBytes = m_header.cmEntryBytes();
                for (quint16 i = 0; i < m_header.cmLength; ++i) {
                    palette[i] = decodeColorEntry(cmPtr + size_t(i) * size_t(entryBytes),
                                                  m_header.cmEntrySize, m_header.alphaBits());
                }
            }
        }

        if (!f.seek(m_dataOffset)) return {};
        const QByteArray payload = f.readAll();
        const auto* src = reinterpret_cast<const unsigned char*>(payload.constData());
        const size_t srcLen = size_t(payload.size());

        const int w = int(m_header.width);
        const int h = int(m_header.height);
        const size_t totalPixels = size_t(w) * size_t(h);
        const int bpp = m_header.bytesPerPixel();

        QImage image(w, h, QImage::Format_ARGB32);
        if (image.isNull()) return {};

        const bool topDown = m_header.topToBottom();
        const bool rtl = m_header.rightToLeft();

        auto writePixel = [&](size_t linearIndex, QRgb color) noexcept {
            const int row = int(linearIndex / size_t(w));
            const int col = int(linearIndex % size_t(w));
            const int dstY = topDown ? row : (h - 1 - row);
            const int dstX = rtl ? (w - 1 - col) : col;
            reinterpret_cast<QRgb*>(image.scanLine(dstY))[dstX] = color;
        };

        bool anyNonZeroAlpha = false;
        auto decodeOnePixel = [&](const unsigned char* p, QRgb& out) noexcept -> bool {
            if (m_header.isColorMapped()) {
                const quint32 idx = (m_header.pixelDepth == 16) ? quint32(loadLe16(p)) : quint32(p[0]);
                if (idx < m_header.cmFirstEntry) return false;
                const quint32 rel = idx - m_header.cmFirstEntry;
                if (rel >= palette.size()) return false;
                out = palette[rel];
                if (qAlpha(out) != 0) anyNonZeroAlpha = true;
                return true;
            }
            if (m_header.isGrayscale()) {
                const int l = p[0];
                const int a = (m_header.pixelDepth == 16) ? int(p[1]) : 255;
                if (a != 0) anyNonZeroAlpha = true;
                out = qRgba(l, l, l, a);
                return true;
            }
            out = decodeColorEntry(p, m_header.pixelDepth, m_header.alphaBits());
            if (qAlpha(out) != 0) anyNonZeroAlpha = true;
            return true;
        };

        if (!m_header.isRle()) {
            const size_t needed = totalPixels * size_t(bpp);
            if (srcLen < needed) return {};
            for (size_t i = 0; i < totalPixels; ++i) {
                QRgb c = 0;
                if (!decodeOnePixel(src + i * size_t(bpp), c)) return {};
                writePixel(i, c);
            }
        } else {
            size_t si = 0;
            size_t px = 0;
            while (px < totalPixels) {
                if (si >= srcLen) return {};
                const unsigned char pkt = src[si++];
                const size_t count = size_t(pkt & 0x7FU) + 1;
                if (px + count > totalPixels) return {};

                if ((pkt & 0x80U) != 0) {
                    if (si + size_t(bpp) > srcLen) return {};
                    QRgb c = 0;
                    if (!decodeOnePixel(src + si, c)) return {};
                    si += size_t(bpp);
                    for (size_t k = 0; k < count; ++k) writePixel(px++, c);
                } else {
                    const size_t rawBytes = count * size_t(bpp);
                    if (si + rawBytes > srcLen) return {};
                    for (size_t k = 0; k < count; ++k) {
                        QRgb c = 0;
                        if (!decodeOnePixel(src + si, c)) return {};
                        si += size_t(bpp);
                        writePixel(px++, c);
                    }
                }
            }
        }

        // Legacy 32-bit TGA files often set alphaBits==0 with zeroed attribute bytes;
        // treat all-zero alpha with alphaBits==0 as opaque rather than fully invisible.
        const bool mayHaveUnusedAlpha =
            (m_header.isTrueColor() && m_header.pixelDepth == 32 && m_header.alphaBits() == 0)
            || (m_header.isColorMapped() && m_header.cmEntrySize == 32 && m_header.alphaBits() == 0);
        if (mayHaveUnusedAlpha && !anyNonZeroAlpha) {
            for (int y = 0; y < h; ++y) {
                auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
                for (int x = 0; x < w; ++x) line[x] |= 0xFF000000U;
            }
        }

        image.setColorSpace(QColorSpace::SRgb);
        return image;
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
        QImage scaled = full.scaled(bounded, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return scaled.isNull() ? full : scaled;
    }

private:
    QString   m_filePath;
    TgaHeader m_header;
    qint64    m_dataOffset = 18;
};

}  // namespace

bool TgaImageSource::canHandle(const QByteArray& magicHeader,
                               const QString&     filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext != QLatin1String("tga")) return false;
    // Allow disguised standard formats with a .tga suffix to fall through.
    if (magicHeader.startsWith("\x89PNG") || magicHeader.startsWith("\xFF\xD8\xFF")
        || magicHeader.startsWith("GIF8") || magicHeader.startsWith("BM")
        || magicHeader.startsWith("RIFF") || magicHeader.startsWith("8BPS")
        || magicHeader.startsWith("DDS ") || magicHeader.startsWith("\x76\x2F\x31\x01")) {
        return false;
    }
    return true;
}

std::unique_ptr<IImageStream> TgaImageSource::open(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;
    TgaHeader hdr;
    qint64 dataOffset = 0;
    if (!parseTgaHeader(f, hdr, dataOffset)) return nullptr;
    return std::make_unique<TgaImageStream>(filePath, hdr, dataOffset);
}

QStringList TgaImageSource::supportedExtensions() const {
    return {QStringLiteral("tga")};
}

}  // namespace janus::core
