#pragma once

#include <QImage>
#include <QRectF>
#include <QString>
#include <QVector>

#include <atomic>

namespace janus::plugin {

struct OcrRecognizedWord {
    QString text;
    QRectF  bounds; // Source image physical pixel coordinates
};

struct OcrRecognizedLine {
    QString                    text;
    QRectF                     bounds; // Source image physical pixel coordinates
    QVector<OcrRecognizedWord> words;
};

struct OcrServiceResult {
    QString                    text;
    QVector<OcrRecognizedLine> lines;
    QString                    error;
    bool                       cancelled = false;

    bool ok() const noexcept { return error.isEmpty() && !cancelled; }
};

struct OcrLanguageInfo {
    QString tag;
    QString displayName;
};

// Offline OCR service contract exposed by com.janus.ocr (lazily materialized on first demand).
// Implementations must never upload image pixels over the network and must be safe to call
// from background worker threads once resolved on the host thread.
class IOcrService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IOcrService";

    virtual ~IOcrService() = default;

    virtual QVector<OcrLanguageInfo> availableLanguages() const = 0;

    virtual OcrServiceResult recognize(const QImage& image,
                                       const QString& languageTag = {},
                                       const std::atomic_bool* cancel = nullptr) const = 0;
};

}  // namespace janus::plugin
