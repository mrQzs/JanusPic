#pragma once

#include "janus/core/janus_core_export.h"

#include <QByteArray>
#include <QImage>
#include <QString>

namespace janus::core {

enum class ScreenshotArchiveFormat {
    LosslessJxl,
    Png,
};

enum class JxlCodecStatus {
    Ok = 0,
    InvalidInput,
    Unavailable,
    EncodeFailed,
    DecodeFailed,
    IoFailed,
};

struct JxlEncodeOptions {
    int  effort = 2;              // 1..9; Modular thunder (2) maximizes low-latency background throughput with strong lossless ratio
    bool keepInvisibleRgb = true; // Preserve RGB values even where alpha == 0
};

struct ScreenshotEncodeResult {
    JxlCodecStatus          status = JxlCodecStatus::Ok;
    ScreenshotArchiveFormat actualFormat = ScreenshotArchiveFormat::LosslessJxl;
    QByteArray              bytes;
    bool                    hasAlpha = false;
    bool                    fellBackToPng = false;
    QString                 error;

    bool ok() const noexcept { return status == JxlCodecStatus::Ok; }
};

struct ScreenshotDiskWriteResult {
    JxlCodecStatus          status = JxlCodecStatus::Ok;
    ScreenshotArchiveFormat actualFormat = ScreenshotArchiveFormat::LosslessJxl;
    QString                 finalPath;
    qint64                  fileSize = 0;
    QString                 sha256Hex;
    bool                    hasAlpha = false;
    bool                    fellBackToPng = false;
    QString                 error;

    bool ok() const noexcept { return status == JxlCodecStatus::Ok; }
};

// Clean-room BSD-3-Clause libjxl Modular lossless encoder/decoder + atomic PNG fallback.
// Preserves straight 4-channel RGBA (8-bit & 16-bit), invisible RGB under A==0, and ICC profiles.
class JANUS_CORE_API JxlLosslessCodec final {
public:
    static bool isJxlEncoderAvailable() noexcept;

    // Returns true if the image contains at least one pixel whose alpha channel is translucent/transparent.
    static bool detectEffectiveAlpha(const QImage& image) noexcept;

    // Converts any QImage format to straight (non-premultiplied) Format_RGBA8888 or Format_RGBA64
    // without clobbering RGB under A==0, preserving QColorSpace and devicePixelRatio.
    static QImage normalizeToStraightRgba(const QImage& source);

    static JxlCodecStatus encodeLosslessJxl(const QImage& image,
                                            QByteArray& outBytes,
                                            const JxlEncodeOptions& options = {},
                                            QString* errorOut = nullptr);

    static JxlCodecStatus decodeJxlToRgba(const QByteArray& jxlBytes,
                                          QImage& outImage,
                                          QString* errorOut = nullptr);

    static JxlCodecStatus encodeLosslessPng(const QImage& image,
                                            QByteArray& outPngBytes,
                                            int compressionQuality = 50,
                                            QString* errorOut = nullptr);

    static JxlCodecStatus decodePngToRgba(const QByteArray& pngBytes,
                                          QImage& outImage,
                                          QString* errorOut = nullptr);

    // Encodes according to preferredFormat; if LosslessJxl is unavailable or fails,
    // automatically falls back to lossless PNG when allowPngFallback is true.
    static ScreenshotEncodeResult encodeForArchive(
        const QImage& image,
        ScreenshotArchiveFormat preferredFormat = ScreenshotArchiveFormat::LosslessJxl,
        const JxlEncodeOptions& options = {},
        bool allowPngFallback = true);

    // Atomically writes <basePathWithoutExt>.jxl (or .png on fallback/preference) via QSaveFile
    // and computes SHA-256 over the exact archived bytes.
    static ScreenshotDiskWriteResult writeArchiveAtomically(
        const QImage& image,
        const QString& basePathWithoutExt,
        ScreenshotArchiveFormat preferredFormat = ScreenshotArchiveFormat::LosslessJxl,
        const JxlEncodeOptions& options = {},
        bool allowPngFallback = true);

    // Reads an archived .jxl or .png file from disk and exports it atomically as .png/.jpg/.webp.
    static JxlCodecStatus exportArchivedFile(const QString& archivedPath,
                                             const QString& targetExportPath,
                                             const char* formatName = "PNG",
                                             int quality = -1,
                                             QString* errorOut = nullptr);
};

}  // namespace janus::core
