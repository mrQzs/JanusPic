#pragma once

#if JANUS_HAS_LIBEXIF
#include <libexif/exif-data.h>
#include <libexif/exif-loader.h>

#include <QByteArray>
#include <QFile>
#include <QString>

namespace janus::core::detail {

// Feed ExifLoader in 64 KiB chunks to support Unicode Windows paths and stop
// early once libexif has gathered the complete EXIF payload.
inline ExifData* loadExifFromFile(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;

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
    return data;
}

}  // namespace janus::core::detail
#endif
