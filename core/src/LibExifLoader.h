#pragma once

#if JANUS_HAS_LIBEXIF
#include <libexif/exif-data.h>
#include <libexif/exif-loader.h>

#include <QByteArray>
#include <QFile>
#include <QString>

namespace janus::core::detail {

// Feed ExifLoader without scanning multi-megabyte compressed pixel payloads:
// - PNG / WebP containers are delegated directly to readContainerImageMetadata.
// - JPEG headers are walked via QFile::seek() up to SOS (0xDA) / EOI (0xD9); if no
//   Exif APP1 segment exists before SOS, *authoritativeEmptyOut is set so callers
//   do not re-open or re-read the file.
inline ExifData* loadExifFromFile(const QString& filePath, bool* authoritativeEmptyOut = nullptr) {
    if (authoritativeEmptyOut) *authoritativeEmptyOut = false;
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (authoritativeEmptyOut) *authoritativeEmptyOut = true;
        return nullptr;
    }

    const qint64 fileSize = f.size();
    const QByteArray hdr = f.read(16);
    if (hdr.size() < 4) {
        if (authoritativeEmptyOut) *authoritativeEmptyOut = true;
        return nullptr;
    }

    static constexpr unsigned char kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (hdr.size() >= 8 && std::memcmp(hdr.constData(), kPngSig, 8) == 0) {
        return nullptr;  // Handled by readContainerImageMetadata seek parser
    }
    if (hdr.size() >= 12
        && std::memcmp(hdr.constData(), "RIFF", 4) == 0
        && std::memcmp(hdr.constData() + 8, "WEBP", 4) == 0) {
        return nullptr;  // Handled by readContainerImageMetadata seek parser
    }

    // JPEG: walk markers up to SOS/EOI and feed only the APP1 Exif segment to libexif.
    if (static_cast<unsigned char>(hdr[0]) == 0xFFU
        && static_cast<unsigned char>(hdr[1]) == 0xD8U) {
        if (!f.seek(2)) {
            if (authoritativeEmptyOut) *authoritativeEmptyOut = true;
            return nullptr;
        }
        constexpr int kMaxJpegSegments = 16384;
        for (int seg = 0; seg < kMaxJpegSegments && f.pos() < fileSize; ++seg) {
            char b = 0;
            if (!f.getChar(&b) || static_cast<unsigned char>(b) != 0xFFU) break;
            unsigned char marker = 0xFFU;
            int fillGuard = 0;
            while (marker == 0xFFU && fillGuard < 4096 && f.getChar(&b)) {
                marker = static_cast<unsigned char>(b);
                ++fillGuard;
            }
            if (marker == 0xFFU || marker == 0xD9U || marker == 0xDAU) break;
            if (marker == 0x01U || (marker >= 0xD0U && marker <= 0xD7U)) continue;
            const QByteArray lenBuf = f.read(2);
            if (lenBuf.size() != 2) break;
            const quint16 segLen = static_cast<quint16>(
                (static_cast<unsigned int>(static_cast<unsigned char>(lenBuf[0])) << 8)
                | static_cast<unsigned int>(static_cast<unsigned char>(lenBuf[1])));
            if (segLen < 2) break;
            const qint64 payloadBytes = qint64(segLen) - 2;
            if (f.pos() + payloadBytes > fileSize) break;
            if (marker == 0xE1U && payloadBytes >= 6) {
                const QByteArray payload = f.read(payloadBytes);
                if (payload.size() != payloadBytes) break;
                if (std::memcmp(payload.constData(), "Exif\0\0", 6) == 0) {
                    ExifLoader* loader = exif_loader_new();
                    if (!loader) return nullptr;
                    static constexpr unsigned char kSoiApp1[2] = {0xFFU, 0xD8U};
                    const unsigned char app1Hdr[2] = {0xFFU, 0xE1U};
                    exif_loader_write(loader, const_cast<unsigned char*>(kSoiApp1), 2);
                    exif_loader_write(loader, const_cast<unsigned char*>(app1Hdr), 2);
                    exif_loader_write(loader,
                                      reinterpret_cast<unsigned char*>(const_cast<char*>(lenBuf.constData())),
                                      2);
                    exif_loader_write(loader,
                                      reinterpret_cast<unsigned char*>(const_cast<char*>(payload.constData())),
                                      static_cast<unsigned int>(payload.size()));
                    ExifData* data = exif_loader_get_data(loader);
                    exif_loader_unref(loader);
                    if (!data && authoritativeEmptyOut) *authoritativeEmptyOut = true;
                    return data;
                }
            } else if (!f.seek(f.pos() + payloadBytes)) {
                break;
            }
        }
        if (authoritativeEmptyOut) *authoritativeEmptyOut = true;
        return nullptr;
    }

    if (!f.seek(0)) {
        if (authoritativeEmptyOut) *authoritativeEmptyOut = true;
        return nullptr;
    }
    ExifLoader* loader = exif_loader_new();
    if (!loader) return nullptr;

    constexpr qint64 kChunk = 64 * 1024;
    QByteArray chunk;
    while (!(chunk = f.read(kChunk)).isEmpty()) {
        const auto more = exif_loader_write(
            loader, reinterpret_cast<unsigned char*>(chunk.data()),
            static_cast<unsigned int>(chunk.size()));
        if (more == 0) break;
    }

    ExifData* data = exif_loader_get_data(loader);
    exif_loader_unref(loader);
    if (!data && authoritativeEmptyOut) *authoritativeEmptyOut = true;
    return data;
}

}  // namespace janus::core::detail
#endif
