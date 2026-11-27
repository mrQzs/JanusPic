#pragma once

#include <QImage>
#include <QRectF>
#include <QString>
#include <QVector>

namespace janus::ocr {

struct OcrWord {
    QString text;
    QRectF  bounds;
};

struct OcrLine {
    QString          text;
    QVector<OcrWord> words;
};

struct OcrResult {
    QString          text;
    QVector<OcrLine> lines;
    QString          error;
    bool             cancelled = false;

    bool ok() const noexcept { return error.isEmpty() && !cancelled; }
};

struct OcrLanguage {
    QString tag;
    QString displayName;
};

// Windows.Media.Ocr-backed, fully offline recognition. The implementation uses
// only OCR language packs installed in Windows and never uploads image data.
class OcrEngine final {
public:
    static QVector<OcrLanguage> availableLanguages();
    static OcrResult recognize(const QImage& image,
                               const QString& languageTag = {});
};

}  // namespace janus::ocr
