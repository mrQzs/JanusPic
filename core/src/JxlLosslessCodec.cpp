#include "janus/core/JxlLosslessCodec.h"

#include "janus/base/ThreadPoolTuning.h"

#if defined(JANUS_HAS_LIBJXL_ENC) && JANUS_HAS_LIBJXL_ENC
#include <jxl/color_encoding.h>
#include <jxl/decode.h>
#include <jxl/encode.h>
#include <jxl/thread_parallel_runner.h>
#endif

#include <QBuffer>
#include <QColorSpace>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QRgba64>
#include <QSaveFile>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace janus::core {

namespace {

constexpr qint64 kMaxCodecPixels = 64LL * 1024LL * 1024LL;

bool isHighBitDepthFormat(QImage::Format fmt) noexcept {
    switch (fmt) {
    case QImage::Format_RGBX64:
    case QImage::Format_RGBA64:
    case QImage::Format_RGBA64_Premultiplied:
    case QImage::Format_Grayscale16:
    case QImage::Format_BGR30:
    case QImage::Format_A2BGR30_Premultiplied:
    case QImage::Format_RGB30:
    case QImage::Format_A2RGB30_Premultiplied:
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBA16FPx4_Premultiplied:
    case QImage::Format_RGBX16FPx4:
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBA32FPx4_Premultiplied:
    case QImage::Format_RGBX32FPx4:
        return true;
    default:
        return false;
    }
}

void copyImageMetadata(const QImage& src, QImage& dst) {
    if (src.colorSpace().isValid())
        dst.setColorSpace(src.colorSpace());
    if (src.devicePixelRatio() > 0.0)
        dst.setDevicePixelRatio(src.devicePixelRatio());
    if (src.dotsPerMeterX() > 0)
        dst.setDotsPerMeterX(src.dotsPerMeterX());
    if (src.dotsPerMeterY() > 0)
        dst.setDotsPerMeterY(src.dotsPerMeterY());
}

bool writeBytesAtomically(const QString& targetPath,
                          const QByteArray& bytes,
                          QString* errorOut) {
    const QFileInfo info(targetPath);
    QDir parentDir = info.dir();
    if (!parentDir.exists() && !parentDir.mkpath(QStringLiteral("."))) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to create parent directory: ") + parentDir.absolutePath();
        return false;
    }

    QSaveFile saveFile(targetPath);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = saveFile.errorString();
        return false;
    }
    const qint64 written = saveFile.write(bytes);
    if (written != bytes.size()) {
        saveFile.cancelWriting();
        if (errorOut)
            *errorOut = saveFile.errorString();
        return false;
    }
    if (!saveFile.commit()) {
        if (errorOut)
            *errorOut = saveFile.errorString();
        return false;
    }
    return true;
}

#if defined(JANUS_HAS_LIBJXL_ENC) && JANUS_HAS_LIBJXL_ENC
struct EncDeleter {
    void operator()(JxlEncoder* p) const noexcept { JxlEncoderDestroy(p); }
};
using EncPtr = std::unique_ptr<JxlEncoder, EncDeleter>;

struct DecDeleter {
    void operator()(JxlDecoder* p) const noexcept { JxlDecoderDestroy(p); }
};
using DecPtr = std::unique_ptr<JxlDecoder, DecDeleter>;

struct RunnerDeleter {
    void operator()(void* p) const noexcept { JxlThreadParallelRunnerDestroy(p); }
};
using RunnerPtr = std::unique_ptr<void, RunnerDeleter>;
#endif

}  // namespace

bool JxlLosslessCodec::isJxlEncoderAvailable() noexcept {
#if defined(JANUS_HAS_LIBJXL_ENC) && JANUS_HAS_LIBJXL_ENC
    return true;
#else
    return false;
#endif
}

bool JxlLosslessCodec::detectEffectiveAlpha(const QImage& image) noexcept {
    if (image.isNull() || !image.hasAlphaChannel())
        return false;

    const QImage rgba = normalizeToStraightRgba(image);
    if (rgba.isNull())
        return false;

    const int w = rgba.width();
    const int h = rgba.height();
    if (rgba.format() == QImage::Format_RGBA64) {
        for (int y = 0; y < h; ++y) {
            const auto* row = reinterpret_cast<const uint16_t*>(rgba.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                if (row[x * 4 + 3] < 65535u)
                    return true;
            }
        }
        return false;
    }

    for (int y = 0; y < h; ++y) {
        const uchar* row = rgba.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            if (row[x * 4 + 3] < 255u)
                return true;
        }
    }
    return false;
}

QImage JxlLosslessCodec::normalizeToStraightRgba(const QImage& source) {
    if (source.isNull() || source.width() <= 0 || source.height() <= 0)
        return {};
    const qint64 pixels = static_cast<qint64>(source.width()) * static_cast<qint64>(source.height());
    if (pixels <= 0 || pixels > kMaxCodecPixels)
        return {};

    if (source.format() == QImage::Format_RGBA8888 || source.format() == QImage::Format_RGBA64)
        return source;

    // Preserve exact RGB bytes even where A == 0 on straight Format_ARGB32 (native QRgb 0xAARRGGBB).
    if (source.format() == QImage::Format_ARGB32 || source.format() == QImage::Format_RGB32) {
        const bool opaque = (source.format() == QImage::Format_RGB32);
        QImage dst(source.size(), QImage::Format_RGBA8888);
        if (dst.isNull())
            return {};
        const int w = source.width();
        const int h = source.height();
        for (int y = 0; y < h; ++y) {
            const auto* srcRow = reinterpret_cast<const QRgb*>(source.constScanLine(y));
            uchar* dstRow = dst.scanLine(y);
            for (int x = 0; x < w; ++x) {
                const QRgb px = srcRow[x];
                dstRow[x * 4 + 0] = static_cast<uchar>(qRed(px));
                dstRow[x * 4 + 1] = static_cast<uchar>(qGreen(px));
                dstRow[x * 4 + 2] = static_cast<uchar>(qBlue(px));
                dstRow[x * 4 + 3] = opaque ? uchar(255) : static_cast<uchar>(qAlpha(px));
            }
        }
        copyImageMetadata(source, dst);
        return dst;
    }

    const QImage::Format targetFmt = isHighBitDepthFormat(source.format())
        ? QImage::Format_RGBA64
        : QImage::Format_RGBA8888;
    QImage converted = source.convertToFormat(targetFmt);
    if (!converted.isNull())
        copyImageMetadata(source, converted);
    return converted;
}

JxlCodecStatus JxlLosslessCodec::encodeLosslessJxl(const QImage& image,
                                                   QByteArray& outBytes,
                                                   const JxlEncodeOptions& options,
                                                   QString* errorOut) {
    outBytes.clear();
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Cannot encode null or empty image to JXL.");
        return JxlCodecStatus::InvalidInput;
    }

#if !(defined(JANUS_HAS_LIBJXL_ENC) && JANUS_HAS_LIBJXL_ENC)
    Q_UNUSED(options);
    if (errorOut) *errorOut = QStringLiteral("libjxl encoder is not compiled in this build.");
    return JxlCodecStatus::Unavailable;
#else
    const QImage rgba = normalizeToStraightRgba(image);
    if (rgba.isNull()) {
        if (errorOut) *errorOut = QStringLiteral("Image exceeds safety limits or failed RGBA normalization.");
        return JxlCodecStatus::InvalidInput;
    }

    const bool is16Bit = (rgba.format() == QImage::Format_RGBA64);
    const size_t width = static_cast<size_t>(rgba.width());
    const size_t height = static_cast<size_t>(rgba.height());
    const size_t bytesPerPixel = is16Bit ? 8u : 4u;
    const size_t rowBytes = width * bytesPerPixel;
    if (height > std::numeric_limits<size_t>::max() / rowBytes) {
        if (errorOut) *errorOut = QStringLiteral("Pixel buffer size overflow.");
        return JxlCodecStatus::InvalidInput;
    }
    const size_t totalBytes = rowBytes * height;

    std::vector<uint8_t> tightBuffer;
    const uint8_t* pixelPtr = nullptr;
    if (static_cast<size_t>(rgba.bytesPerLine()) == rowBytes) {
        pixelPtr = reinterpret_cast<const uint8_t*>(rgba.constBits());
    } else {
        tightBuffer.resize(totalBytes);
        for (size_t y = 0; y < height; ++y) {
            std::memcpy(tightBuffer.data() + y * rowBytes,
                        rgba.constScanLine(static_cast<int>(y)),
                        rowBytes);
        }
        pixelPtr = tightBuffer.data();
    }

    EncPtr enc(JxlEncoderCreate(nullptr));
    if (!enc) {
        if (errorOut) *errorOut = QStringLiteral("JxlEncoderCreate failed.");
        return JxlCodecStatus::EncodeFailed;
    }

    const size_t workerThreads = static_cast<size_t>(std::clamp(janus::base::nestedWorkerLimit(), 1, 8));
    RunnerPtr runner(JxlThreadParallelRunnerCreate(nullptr, workerThreads));
    if (runner) {
        if (JxlEncoderSetParallelRunner(enc.get(), JxlThreadParallelRunner, runner.get()) != JXL_ENC_SUCCESS) {
            if (errorOut) *errorOut = QStringLiteral("JxlEncoderSetParallelRunner failed.");
            return JxlCodecStatus::EncodeFailed;
        }
    }

    JxlBasicInfo basicInfo;
    JxlEncoderInitBasicInfo(&basicInfo);
    basicInfo.xsize = static_cast<uint32_t>(width);
    basicInfo.ysize = static_cast<uint32_t>(height);
    basicInfo.bits_per_sample = is16Bit ? 16u : 8u;
    basicInfo.exponent_bits_per_sample = 0u;
    basicInfo.num_color_channels = 3u;
    basicInfo.num_extra_channels = 1u;
    basicInfo.alpha_bits = is16Bit ? 16u : 8u;
    basicInfo.alpha_exponent_bits = 0u;
    basicInfo.alpha_premultiplied = JXL_FALSE;
    basicInfo.uses_original_profile = JXL_TRUE;

    if (JxlEncoderSetBasicInfo(enc.get(), &basicInfo) != JXL_ENC_SUCCESS) {
        if (errorOut) *errorOut = QStringLiteral("JxlEncoderSetBasicInfo failed.");
        return JxlCodecStatus::EncodeFailed;
    }

    JxlExtraChannelInfo alphaChannel;
    JxlEncoderInitExtraChannelInfo(JXL_CHANNEL_ALPHA, &alphaChannel);
    alphaChannel.bits_per_sample = basicInfo.alpha_bits;
    alphaChannel.alpha_premultiplied = JXL_FALSE;
    if (JxlEncoderSetExtraChannelInfo(enc.get(), 0, &alphaChannel) != JXL_ENC_SUCCESS) {
        if (errorOut) *errorOut = QStringLiteral("JxlEncoderSetExtraChannelInfo failed.");
        return JxlCodecStatus::EncodeFailed;
    }

    const QColorSpace cs = rgba.colorSpace();
    const bool isStandardSrgb = !cs.isValid() || (cs == QColorSpace(QColorSpace::SRgb));
    const QByteArray icc = isStandardSrgb ? QByteArray{} : cs.iccProfile();
    if (!icc.isEmpty()) {
        if (JxlEncoderSetICCProfile(enc.get(),
                                    reinterpret_cast<const uint8_t*>(icc.constData()),
                                    static_cast<size_t>(icc.size())) != JXL_ENC_SUCCESS) {
            if (errorOut) *errorOut = QStringLiteral("JxlEncoderSetICCProfile failed.");
            return JxlCodecStatus::EncodeFailed;
        }
    } else {
        JxlColorEncoding srgb{};
        JxlColorEncodingSetToSRGB(&srgb, JXL_FALSE);
        if (JxlEncoderSetColorEncoding(enc.get(), &srgb) != JXL_ENC_SUCCESS) {
            if (errorOut) *errorOut = QStringLiteral("JxlEncoderSetColorEncoding failed.");
            return JxlCodecStatus::EncodeFailed;
        }
    }

    JxlEncoderFrameSettings* frameOpts = JxlEncoderFrameSettingsCreate(enc.get(), nullptr);
    if (!frameOpts) {
        if (errorOut) *errorOut = QStringLiteral("JxlEncoderFrameSettingsCreate failed.");
        return JxlCodecStatus::EncodeFailed;
    }
    const int clampedEffort = std::clamp(options.effort, 1, 9);
    if (JxlEncoderSetFrameLossless(frameOpts, JXL_TRUE) != JXL_ENC_SUCCESS
        || JxlEncoderSetFrameDistance(frameOpts, 0.0f) != JXL_ENC_SUCCESS
        || JxlEncoderFrameSettingsSetOption(frameOpts, JXL_ENC_FRAME_SETTING_MODULAR, 1) != JXL_ENC_SUCCESS
        || JxlEncoderFrameSettingsSetOption(frameOpts, JXL_ENC_FRAME_SETTING_EFFORT,
                                            clampedEffort) != JXL_ENC_SUCCESS
        || JxlEncoderFrameSettingsSetOption(frameOpts, JXL_ENC_FRAME_SETTING_KEEP_INVISIBLE,
                                            options.keepInvisibleRgb ? 1 : 0) != JXL_ENC_SUCCESS) {
        if (errorOut) *errorOut = QStringLiteral("Failed to configure Modular lossless frame settings.");
        return JxlCodecStatus::EncodeFailed;
    }

    JxlPixelFormat pixelFormat{};
    pixelFormat.num_channels = 4u;
    pixelFormat.data_type = is16Bit ? JXL_TYPE_UINT16 : JXL_TYPE_UINT8;
    pixelFormat.endianness = JXL_NATIVE_ENDIAN;
    pixelFormat.align = 0u;

    if (JxlEncoderAddImageFrame(frameOpts, &pixelFormat, pixelPtr, totalBytes) != JXL_ENC_SUCCESS) {
        if (errorOut) *errorOut = QStringLiteral("JxlEncoderAddImageFrame failed.");
        return JxlCodecStatus::EncodeFailed;
    }
    JxlEncoderCloseInput(enc.get());

    QByteArray encoded;
    encoded.resize(65536);
    size_t offset = 0;
    for (;;) {
        uint8_t* nextOut = reinterpret_cast<uint8_t*>(encoded.data()) + offset;
        size_t availOut = static_cast<size_t>(encoded.size()) - offset;
        const JxlEncoderStatus status = JxlEncoderProcessOutput(enc.get(), &nextOut, &availOut);
        offset = static_cast<size_t>(nextOut - reinterpret_cast<uint8_t*>(encoded.data()));
        if (status == JXL_ENC_NEED_MORE_OUTPUT) {
            const qsizetype nextCap = std::max<qsizetype>(encoded.size() * 2, 131072);
            encoded.resize(nextCap);
            continue;
        }
        if (status == JXL_ENC_SUCCESS) {
            encoded.resize(static_cast<qsizetype>(offset));
            outBytes = std::move(encoded);
            return JxlCodecStatus::Ok;
        }
        if (errorOut) *errorOut = QStringLiteral("JxlEncoderProcessOutput returned error.");
        return JxlCodecStatus::EncodeFailed;
    }
#endif
}

JxlCodecStatus JxlLosslessCodec::decodeJxlToRgba(const QByteArray& jxlBytes,
                                                 QImage& outImage,
                                                 QString* errorOut) {
    outImage = {};
    if (jxlBytes.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Empty JXL byte stream.");
        return JxlCodecStatus::InvalidInput;
    }

#if !(defined(JANUS_HAS_LIBJXL_ENC) && JANUS_HAS_LIBJXL_ENC)
    if (errorOut) *errorOut = QStringLiteral("libjxl codec is not compiled in this build.");
    return JxlCodecStatus::Unavailable;
#else
    DecPtr dec(JxlDecoderCreate(nullptr));
    if (!dec) {
        if (errorOut) *errorOut = QStringLiteral("JxlDecoderCreate failed.");
        return JxlCodecStatus::DecodeFailed;
    }

    const size_t workerThreads = static_cast<size_t>(std::clamp(janus::base::nestedWorkerLimit(), 1, 8));
    RunnerPtr runner(JxlThreadParallelRunnerCreate(nullptr, workerThreads));
    if (runner) {
        if (JxlDecoderSetParallelRunner(dec.get(), JxlThreadParallelRunner, runner.get()) != JXL_DEC_SUCCESS) {
            if (errorOut) *errorOut = QStringLiteral("JxlDecoderSetParallelRunner failed.");
            return JxlCodecStatus::DecodeFailed;
        }
    }

    // Do not premultiply alpha on decode so A==0 RGB pixels survive untouched.
    if (JxlDecoderSetUnpremultiplyAlpha(dec.get(), JXL_TRUE) != JXL_DEC_SUCCESS) {
        // Ignore if source was already straight alpha; JxlBasicInfo governs below.
    }

    if (JxlDecoderSubscribeEvents(
            dec.get(),
            JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING | JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS) {
        if (errorOut) *errorOut = QStringLiteral("JxlDecoderSubscribeEvents failed.");
        return JxlCodecStatus::DecodeFailed;
    }

    if (JxlDecoderSetInput(dec.get(),
                           reinterpret_cast<const uint8_t*>(jxlBytes.constData()),
                           static_cast<size_t>(jxlBytes.size())) != JXL_DEC_SUCCESS) {
        if (errorOut) *errorOut = QStringLiteral("JxlDecoderSetInput failed.");
        return JxlCodecStatus::DecodeFailed;
    }
    JxlDecoderCloseInput(dec.get());

    JxlBasicInfo info{};
    bool haveBasicInfo = false;
    bool is16Bit = false;
    QByteArray iccProfile;
    QImage decoded;
    std::vector<uint8_t> tightOut;
    JxlPixelFormat pixFmt{};

    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.get());
        if (st == JXL_DEC_BASIC_INFO) {
            if (JxlDecoderGetBasicInfo(dec.get(), &info) != JXL_DEC_SUCCESS) {
                if (errorOut) *errorOut = QStringLiteral("JxlDecoderGetBasicInfo failed.");
                return JxlCodecStatus::DecodeFailed;
            }
            if (info.xsize == 0 || info.ysize == 0
                || static_cast<qint64>(info.xsize) * static_cast<qint64>(info.ysize) > kMaxCodecPixels) {
                if (errorOut) *errorOut = QStringLiteral("Decoded JXL dimensions invalid or exceed limit.");
                return JxlCodecStatus::DecodeFailed;
            }
            haveBasicInfo = true;
            is16Bit = info.bits_per_sample > 8 || info.alpha_bits > 8
                   || info.exponent_bits_per_sample > 0 || info.alpha_exponent_bits > 0;
            pixFmt.num_channels = 4u;
            pixFmt.data_type = is16Bit ? JXL_TYPE_UINT16 : JXL_TYPE_UINT8;
            pixFmt.endianness = JXL_NATIVE_ENDIAN;
            pixFmt.align = 0u;
        } else if (st == JXL_DEC_COLOR_ENCODING) {
            JxlColorEncoding encodedColor{};
            if (JxlDecoderGetColorAsEncodedProfile(
                    dec.get(), JXL_COLOR_PROFILE_TARGET_ORIGINAL, &encodedColor) == JXL_DEC_SUCCESS
                && encodedColor.color_space == JXL_COLOR_SPACE_RGB
                && encodedColor.primaries == JXL_PRIMARIES_SRGB
                && encodedColor.transfer_function == JXL_TRANSFER_FUNCTION_SRGB) {
                iccProfile.clear();
            } else {
                size_t iccSize = 0;
                if (JxlDecoderGetICCProfileSize(dec.get(), JXL_COLOR_PROFILE_TARGET_ORIGINAL, &iccSize) == JXL_DEC_SUCCESS
                    && iccSize > 0 && iccSize <= 16u * 1024u * 1024u) {
                    QByteArray candidate(static_cast<qsizetype>(iccSize), Qt::Uninitialized);
                    if (JxlDecoderGetColorAsICCProfile(
                            dec.get(), JXL_COLOR_PROFILE_TARGET_ORIGINAL,
                            reinterpret_cast<uint8_t*>(candidate.data()), iccSize) == JXL_DEC_SUCCESS) {
                        iccProfile = std::move(candidate);
                    }
                }
            }
        } else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            if (!haveBasicInfo) {
                if (errorOut) *errorOut = QStringLiteral("JXL requested output buffer before BASIC_INFO.");
                return JxlCodecStatus::DecodeFailed;
            }
            decoded = QImage(static_cast<int>(info.xsize), static_cast<int>(info.ysize),
                             is16Bit ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
            if (decoded.isNull()) {
                if (errorOut) *errorOut = QStringLiteral("Failed to allocate QImage for JXL output.");
                return JxlCodecStatus::DecodeFailed;
            }
            size_t requiredBytes = 0;
            if (JxlDecoderImageOutBufferSize(dec.get(), &pixFmt, &requiredBytes) != JXL_DEC_SUCCESS) {
                if (errorOut) *errorOut = QStringLiteral("JxlDecoderImageOutBufferSize failed.");
                return JxlCodecStatus::DecodeFailed;
            }
            const size_t rowBytes = static_cast<size_t>(info.xsize) * (is16Bit ? 8u : 4u);
            if (static_cast<size_t>(decoded.bytesPerLine()) == rowBytes
                && requiredBytes == rowBytes * static_cast<size_t>(info.ysize)) {
                if (JxlDecoderSetImageOutBuffer(dec.get(), &pixFmt, decoded.bits(), requiredBytes) != JXL_DEC_SUCCESS) {
                    if (errorOut) *errorOut = QStringLiteral("JxlDecoderSetImageOutBuffer failed.");
                    return JxlCodecStatus::DecodeFailed;
                }
            } else {
                tightOut.resize(requiredBytes);
                if (JxlDecoderSetImageOutBuffer(dec.get(), &pixFmt, tightOut.data(), requiredBytes) != JXL_DEC_SUCCESS) {
                    if (errorOut) *errorOut = QStringLiteral("JxlDecoderSetImageOutBuffer failed.");
                    return JxlCodecStatus::DecodeFailed;
                }
            }
        } else if (st == JXL_DEC_FULL_IMAGE) {
            if (!tightOut.empty()) {
                const size_t rowBytes = static_cast<size_t>(info.xsize) * (is16Bit ? 8u : 4u);
                for (uint32_t y = 0; y < info.ysize; ++y) {
                    std::memcpy(decoded.scanLine(static_cast<int>(y)),
                                tightOut.data() + static_cast<size_t>(y) * rowBytes,
                                rowBytes);
                }
            }
            if (!iccProfile.isEmpty()) {
                const QColorSpace cs = QColorSpace::fromIccProfile(iccProfile);
                if (cs.isValid())
                    decoded.setColorSpace(cs);
            } else {
                decoded.setColorSpace(QColorSpace::SRgb);
            }
            outImage = std::move(decoded);
            return JxlCodecStatus::Ok;
        } else if (st == JXL_DEC_SUCCESS) {
            if (!decoded.isNull()) {
                outImage = std::move(decoded);
                return JxlCodecStatus::Ok;
            }
            if (errorOut) *errorOut = QStringLiteral("JXL finished without producing a frame.");
            return JxlCodecStatus::DecodeFailed;
        } else {
            if (errorOut) *errorOut = QStringLiteral("JxlDecoderProcessInput failed or truncated.");
            return JxlCodecStatus::DecodeFailed;
        }
    }
#endif
}

JxlCodecStatus JxlLosslessCodec::encodeLosslessPng(const QImage& image,
                                                   QByteArray& outPngBytes,
                                                   int compressionQuality,
                                                   QString* errorOut) {
    outPngBytes.clear();
    const QImage rgba = normalizeToStraightRgba(image);
    if (rgba.isNull()) {
        if (errorOut) *errorOut = QStringLiteral("Cannot encode null or invalid image to PNG.");
        return JxlCodecStatus::InvalidInput;
    }

    QBuffer buffer(&outPngBytes);
    if (!buffer.open(QIODevice::WriteOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Failed to open memory buffer for PNG encoding.");
        return JxlCodecStatus::IoFailed;
    }

    QImageWriter writer(&buffer, QByteArrayLiteral("png"));
    if (compressionQuality >= 0)
        writer.setQuality(std::clamp(compressionQuality, 0, 100));
    if (!writer.write(rgba)) {
        if (errorOut) *errorOut = writer.errorString();
        outPngBytes.clear();
        return JxlCodecStatus::EncodeFailed;
    }
    return JxlCodecStatus::Ok;
}

JxlCodecStatus JxlLosslessCodec::decodePngToRgba(const QByteArray& pngBytes,
                                                 QImage& outImage,
                                                 QString* errorOut) {
    outImage = {};
    if (pngBytes.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Empty PNG byte stream.");
        return JxlCodecStatus::InvalidInput;
    }

    QBuffer buffer;
    buffer.setData(pngBytes);
    if (!buffer.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Failed to open memory buffer for PNG decoding.");
        return JxlCodecStatus::IoFailed;
    }

    QImageReader reader(&buffer, QByteArrayLiteral("png"));
    const QImage raw = reader.read();
    if (raw.isNull()) {
        if (errorOut) *errorOut = reader.errorString();
        return JxlCodecStatus::DecodeFailed;
    }
    outImage = normalizeToStraightRgba(raw);
    if (outImage.isNull()) {
        if (errorOut) *errorOut = QStringLiteral("Failed to normalize decoded PNG to straight RGBA.");
        return JxlCodecStatus::DecodeFailed;
    }
    return JxlCodecStatus::Ok;
}

ScreenshotEncodeResult JxlLosslessCodec::encodeForArchive(
    const QImage& image,
    ScreenshotArchiveFormat preferredFormat,
    const JxlEncodeOptions& options,
    bool allowPngFallback) {
    ScreenshotEncodeResult res;
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        res.status = JxlCodecStatus::InvalidInput;
        res.error = QStringLiteral("Cannot archive null or empty image.");
        return res;
    }

    const QImage rgba = normalizeToStraightRgba(image);
    if (rgba.isNull()) {
        res.status = JxlCodecStatus::InvalidInput;
        res.error = QStringLiteral("Image failed straight RGBA normalization.");
        return res;
    }
    res.hasAlpha = detectEffectiveAlpha(rgba);

    if (preferredFormat == ScreenshotArchiveFormat::LosslessJxl) {
        QString jxlErr;
        const JxlCodecStatus jxlSt = encodeLosslessJxl(rgba, res.bytes, options, &jxlErr);
        if (jxlSt == JxlCodecStatus::Ok) {
            res.status = JxlCodecStatus::Ok;
            res.actualFormat = ScreenshotArchiveFormat::LosslessJxl;
            return res;
        }
        if (!allowPngFallback) {
            res.status = jxlSt;
            res.actualFormat = ScreenshotArchiveFormat::LosslessJxl;
            res.error = jxlErr;
            return res;
        }
        res.fellBackToPng = true;
    }

    QString pngErr;
    const JxlCodecStatus pngSt = encodeLosslessPng(rgba, res.bytes, 50, &pngErr);
    res.status = pngSt;
    res.actualFormat = ScreenshotArchiveFormat::Png;
    if (pngSt != JxlCodecStatus::Ok)
        res.error = pngErr;
    return res;
}

ScreenshotDiskWriteResult JxlLosslessCodec::writeArchiveAtomically(
    const QImage& image,
    const QString& basePathWithoutExt,
    ScreenshotArchiveFormat preferredFormat,
    const JxlEncodeOptions& options,
    bool allowPngFallback) {
    ScreenshotDiskWriteResult out;
    if (basePathWithoutExt.trimmed().isEmpty()) {
        out.status = JxlCodecStatus::InvalidInput;
        out.error = QStringLiteral("Target archive base path is empty.");
        return out;
    }

    const ScreenshotEncodeResult enc = encodeForArchive(image, preferredFormat, options, allowPngFallback);
    if (!enc.ok()) {
        out.status = enc.status;
        out.actualFormat = enc.actualFormat;
        out.error = enc.error;
        return out;
    }

    const QString suffix = (enc.actualFormat == ScreenshotArchiveFormat::LosslessJxl)
        ? QStringLiteral(".jxl")
        : QStringLiteral(".png");
    const QString targetPath = basePathWithoutExt + suffix;

    QString ioErr;
    if (!writeBytesAtomically(targetPath, enc.bytes, &ioErr)) {
        out.status = JxlCodecStatus::IoFailed;
        out.actualFormat = enc.actualFormat;
        out.error = ioErr;
        return out;
    }

    out.status = JxlCodecStatus::Ok;
    out.actualFormat = enc.actualFormat;
    out.finalPath = QDir::cleanPath(targetPath);
    out.fileSize = enc.bytes.size();
    out.sha256Hex = QString::fromLatin1(
        QCryptographicHash::hash(enc.bytes, QCryptographicHash::Sha256).toHex());
    out.hasAlpha = enc.hasAlpha;
    out.fellBackToPng = enc.fellBackToPng;
    return out;
}

JxlCodecStatus JxlLosslessCodec::exportArchivedFile(const QString& archivedPath,
                                                    const QString& targetExportPath,
                                                    const char* formatName,
                                                    int quality,
                                                    QString* errorOut) {
    if (archivedPath.isEmpty() || targetExportPath.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Source or destination path is empty.");
        return JxlCodecStatus::InvalidInput;
    }

    QFile inFile(archivedPath);
    if (!inFile.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = inFile.errorString();
        return JxlCodecStatus::IoFailed;
    }
    const QByteArray rawBytes = inFile.readAll();
    inFile.close();
    if (rawBytes.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Archived file is empty.");
        return JxlCodecStatus::IoFailed;
    }

    QImage decoded;
    const QString ext = QFileInfo(archivedPath).suffix().toLower();
    const bool looksLikeJxl = (ext == QStringLiteral("jxl"))
        || (rawBytes.size() >= 2
            && static_cast<uint8_t>(rawBytes[0]) == 0xFFu
            && static_cast<uint8_t>(rawBytes[1]) == 0x0Au)
        || (rawBytes.size() >= 12
            && std::memcmp(rawBytes.constData(), "\x00\x00\x00\x0CJXL \x0D\x0A\x87\x0A", 12) == 0);

    if (looksLikeJxl) {
        const JxlCodecStatus st = decodeJxlToRgba(rawBytes, decoded, errorOut);
        if (st != JxlCodecStatus::Ok)
            return st;
    } else if (ext == QStringLiteral("png")) {
        const JxlCodecStatus st = decodePngToRgba(rawBytes, decoded, errorOut);
        if (st != JxlCodecStatus::Ok)
            return st;
    } else {
        if (!decoded.loadFromData(rawBytes)) {
            if (errorOut) *errorOut = QStringLiteral("Failed to decode archived image.");
            return JxlCodecStatus::DecodeFailed;
        }
        decoded = normalizeToStraightRgba(decoded);
    }

    const QByteArray fmt = (formatName && *formatName)
        ? QByteArray(formatName).toLower()
        : QByteArrayLiteral("png");
    if (fmt == QByteArrayLiteral("png")) {
        QByteArray pngBytes;
        const JxlCodecStatus encSt = encodeLosslessPng(decoded, pngBytes, quality, errorOut);
        if (encSt != JxlCodecStatus::Ok)
            return encSt;
        return writeBytesAtomically(targetExportPath, pngBytes, errorOut)
            ? JxlCodecStatus::Ok
            : JxlCodecStatus::IoFailed;
    }

    QByteArray outBytes;
    QBuffer outBuf(&outBytes);
    if (!outBuf.open(QIODevice::WriteOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Failed to open export memory buffer.");
        return JxlCodecStatus::IoFailed;
    }
    QImageWriter writer(&outBuf, fmt);
    if (quality >= 0)
        writer.setQuality(quality);
    if (!writer.write(decoded)) {
        if (errorOut) *errorOut = writer.errorString();
        return JxlCodecStatus::EncodeFailed;
    }
    return writeBytesAtomically(targetExportPath, outBytes, errorOut)
        ? JxlCodecStatus::Ok
        : JxlCodecStatus::IoFailed;
}

}  // namespace janus::core
