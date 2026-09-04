#pragma once

#include <QByteArray>
#include <QImage>
#include <QPolygonF>
#include <QString>
#include <QVector>

namespace janus::qrcode {

enum class ErrorCorrection { Low, Medium, Quartile, High };

struct DecodedCode {
    QByteArray payload;
    QString    text;
    QPolygonF  corners;
    bool       validUtf8 = true;
};

struct DecodeResult {
    QVector<DecodedCode> codes;
    QString              error;

    bool ok() const noexcept { return error.isEmpty(); }
};

class QrCodeEngine final {
public:
    // Detects and decodes every QR symbol in the image. Input is downsampled
    // when necessary so a hostile giant image cannot force unbounded scratch
    // allocation in the recognizer.
    static DecodeResult decode(const QImage& image);

    // Generates a QR Code Model 2 image with a four-module quiet zone. The
    // returned image is exactly pixelSize square; modules always remain crisp.
    static QImage generate(const QString& text, ErrorCorrection correction,
                           int pixelSize, QString* error = nullptr);
};

}  // namespace janus::qrcode
