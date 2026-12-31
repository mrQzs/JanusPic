#pragma once

#include <QByteArray>
#include <QImage>
#include <QPolygonF>
#include <QString>
#include <QVector>

#include <atomic>

namespace janus::plugin {

struct QrDecodedItem {
    QByteArray payload;
    QString    text;
    QPolygonF  corners; // 4 corners in source image physical pixel coordinates
    bool       validUtf8 = true;
};

struct QrDecodeServiceResult {
    QVector<QrDecodedItem> codes;
    QString                error;

    bool ok() const noexcept { return error.isEmpty(); }
};

// Offline QR code recognition service contract exposed by com.janus.qrcode (lazily materialized).
// Implementations must be safe for concurrent worker-thread invocation once resolved.
class IQrCodeService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IQrCodeService";

    virtual ~IQrCodeService() = default;

    virtual QrDecodeServiceResult decode(const QImage& image,
                                         const std::atomic_bool* cancel = nullptr) const = 0;
};

}  // namespace janus::plugin
