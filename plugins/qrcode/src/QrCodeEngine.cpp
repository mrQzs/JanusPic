#include "QrCodeEngine.h"

#include "qrcodegen.hpp"
#include "quirc.h"

#include <QCoreApplication>
#include <QStringDecoder>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace janus::qrcode {

namespace {

constexpr int kMaxDecodeDimension = 4096;
constexpr qint64 kMaxDecodePixels = qint64(kMaxDecodeDimension)
                                      * kMaxDecodeDimension;
constexpr int kQuietZoneModules = 4;
constexpr int kMinOutputPixels = 64;
constexpr int kMaxOutputPixels = 4096;

using QuircPtr = std::unique_ptr<quirc, decltype(&quirc_destroy)>;

qrcodegen::QrCode::Ecc toNative(ErrorCorrection value) {
    using Ecc = qrcodegen::QrCode::Ecc;
    switch (value) {
    case ErrorCorrection::Low:      return Ecc::LOW;
    case ErrorCorrection::Medium:   return Ecc::MEDIUM;
    case ErrorCorrection::Quartile: return Ecc::QUARTILE;
    case ErrorCorrection::High:     return Ecc::HIGH;
    }
    return Ecc::MEDIUM;
}

QImage boundedGrayscale(const QImage& image) {
    if (image.isNull()) return {};
    QSize size = image.size();
    if (size.width() > kMaxDecodeDimension
        || size.height() > kMaxDecodeDimension
        || qint64(size.width()) * size.height() > kMaxDecodePixels) {
        size.scale(kMaxDecodeDimension, kMaxDecodeDimension,
                   Qt::KeepAspectRatio);
    }
    const QImage bounded = size == image.size()
        ? image
        : image.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return bounded.convertToFormat(QImage::Format_Grayscale8);
}

QString payloadText(const QByteArray& payload, bool* validUtf8) {
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString decoded = decoder.decode(payload);
    if (!decoder.hasError()) {
        *validUtf8 = true;
        return decoded;
    }
    *validUtf8 = false;
    // Byte-mode QR codes in the wild often omit an ECI marker and contain a
    // legacy single-byte encoding. Preserve every byte for display/copy.
    return QString::fromLatin1(payload);
}

}  // namespace

DecodeResult QrCodeEngine::decode(const QImage& image) {
    if (image.isNull()) return {{}, qtTrId("没有可识别的图片。")};

    const QImage gray = boundedGrayscale(image);
    if (gray.isNull() || gray.width() <= 0 || gray.height() <= 0)
        return {{}, qtTrId("无法准备二维码图像。")};

    QuircPtr scanner(quirc_new(), &quirc_destroy);
    if (!scanner || quirc_resize(scanner.get(), gray.width(), gray.height()) < 0)
        return {{}, qtTrId("二维码识别内存不足。")};

    int width = 0;
    int height = 0;
    std::uint8_t* destination = quirc_begin(scanner.get(), &width, &height);
    if (!destination || width != gray.width() || height != gray.height())
        return {{}, qtTrId("无法初始化二维码识别器。")};
    for (int y = 0; y < height; ++y)
        std::memcpy(destination + size_t(y) * width, gray.constScanLine(y),
                    size_t(width));
    quirc_end(scanner.get());

    const qreal sx = qreal(image.width()) / gray.width();
    const qreal sy = qreal(image.height()) / gray.height();
    DecodeResult result;
    const int count = quirc_count(scanner.get());
    result.codes.reserve(count);
    for (int index = 0; index < count; ++index) {
        quirc_code code{};
        quirc_data data{};
        quirc_extract(scanner.get(), index, &code);
        auto status = quirc_decode(&code, &data);
        if (status != QUIRC_SUCCESS) {
            // ISO 18004 mirrored symbols are legal; quirc exposes an explicit
            // retry transform rather than doing it implicitly.
            quirc_flip(&code);
            status = quirc_decode(&code, &data);
        }
        if (status != QUIRC_SUCCESS || data.payload_len < 0
            || data.payload_len > QUIRC_MAX_PAYLOAD) {
            continue;
        }

        DecodedCode decoded;
        decoded.payload = QByteArray(
            reinterpret_cast<const char*>(data.payload), data.payload_len);
        decoded.text = payloadText(decoded.payload, &decoded.validUtf8);
        decoded.corners.reserve(4);
        for (const quirc_point& point : code.corners)
            decoded.corners << QPointF(point.x * sx, point.y * sy);
        result.codes.push_back(std::move(decoded));
    }
    return result;
}

QImage QrCodeEngine::generate(const QString& text,
                              ErrorCorrection correction,
                              int pixelSize,
                              QString* error) {
    if (error) error->clear();
    if (text.isEmpty()) {
        if (error) *error = qtTrId("二维码内容不能为空。");
        return {};
    }
    if (pixelSize < kMinOutputPixels || pixelSize > kMaxOutputPixels) {
        if (error) {
            *error = qtTrId("二维码尺寸必须在 %1 到 %2 像素之间。")
                         .arg(kMinOutputPixels).arg(kMaxOutputPixels);
        }
        return {};
    }

    try {
        const QByteArray utf8 = text.toUtf8();
        // encodeText() is NUL-terminated. Clipboard text can legally contain
        // embedded U+0000, so preserve that uncommon case through byte mode.
        const auto code = utf8.contains('\0')
            ? qrcodegen::QrCode::encodeBinary(
                  std::vector<std::uint8_t>(utf8.cbegin(), utf8.cend()),
                  toNative(correction))
            : qrcodegen::QrCode::encodeText(utf8.constData(),
                                            toNative(correction));
        const int modules = code.getSize();
        const int totalModules = modules + kQuietZoneModules * 2;
        const int scale = pixelSize / totalModules;
        if (scale <= 0) {
            if (error) *error = qtTrId("所选尺寸太小，无法容纳这些内容。");
            return {};
        }
        const int rendered = totalModules * scale;
        const int origin = (pixelSize - rendered) / 2
                           + kQuietZoneModules * scale;
        QImage output(pixelSize, pixelSize, QImage::Format_RGB32);
        output.fill(Qt::white);
        for (int y = 0; y < modules; ++y) {
            for (int x = 0; x < modules; ++x) {
                if (!code.getModule(x, y)) continue;
                for (int py = 0; py < scale; ++py) {
                    QRgb* row = reinterpret_cast<QRgb*>(
                        output.scanLine(origin + y * scale + py));
                    std::fill_n(row + origin + x * scale, scale,
                                qRgb(0, 0, 0));
                }
            }
        }
        return output;
    } catch (const std::length_error&) {
        if (error) *error = qtTrId("内容太长，无法生成二维码。");
    } catch (const std::exception& e) {
        if (error) {
            *error = qtTrId("二维码生成失败：%1")
                         .arg(QString::fromUtf8(e.what()));
        }
    } catch (...) {
        if (error) *error = qtTrId("二维码生成失败。");
    }
    return {};
}

}  // namespace janus::qrcode
