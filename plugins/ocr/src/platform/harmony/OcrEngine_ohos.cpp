#include "../../OcrEngineBackend.h"

#include "janus/ai/OcrModel.h"

#include <QRegularExpression>
#include <algorithm>
#include <utility>

namespace janus::ocr::detail {
namespace {

class OhosOcrBackend final : public janus::spi::IOcrBackend {
public:
    std::string backendId() const override {
#ifdef JANUS_HAS_OHOS_CORE_VISION
        return "ohos.core_vision";
#else
        return "ohos.onnx_fallback";
#endif
    }

    std::vector<std::string> supportedLanguages() const override {
        std::vector<std::string> out;
        for (const auto& lang : platformAvailableLanguages())
            out.push_back(lang.tag.toUtf8().toStdString());
        return out;
    }

    std::vector<janus::spi::OcrTextLine> recognize(const janus::spi::PixelBufferView& image,
                                                   std::string_view languageTag,
                                                   std::string& outError) override {
        outError.clear();
        const QImage qimg = imageFromPixelBufferView(image);
        if (qimg.isNull()) {
            outError = "Invalid image buffer";
            return {};
        }
        const auto res = platformRecognize(
            qimg, QString::fromUtf8(languageTag.data(), qsizetype(languageTag.size())));
        if (res.status != BackendStatus::Ok) {
            outError = res.detail.isEmpty() ? "HarmonyOS OCR failed" : res.detail.toUtf8().toStdString();
            return {};
        }
        std::vector<janus::spi::OcrTextLine> lines;
        lines.reserve(size_t(res.lines.size()));
        for (const auto& line : res.lines) {
            QRectF bounds;
            for (const auto& w : line.words) bounds = bounds.isNull() ? w.bounds : bounds.united(w.bounds);
            lines.push_back({line.text.toUtf8().toStdString(),
                             bounds.x(), bounds.y(), bounds.width(), bounds.height(), 1.0});
        }
        return lines;
    }
};

}  // namespace

QVector<OcrLanguage> platformAvailableLanguages() {
    QVector<OcrLanguage> result;
    for (const auto& pkg : janus::ai::ocrModelPackages()) {
        if (!janus::ai::ocrModelStatus(pkg.languageTag).available)
            continue;
        const QString display = pkg.displayName.trimmed().isEmpty() ? pkg.languageTag : pkg.displayName.trimmed();
        result.push_back({pkg.languageTag, display});
    }
    std::sort(result.begin(), result.end(),
              [](const OcrLanguage& a, const OcrLanguage& b) {
                  return a.displayName.localeAwareCompare(b.displayName) < 0;
              });
    return result;
}

BackendRecognizeResult platformRecognize(const QImage& image, const QString& languageTag) {
    const auto installed = platformAvailableLanguages();
    if (installed.isEmpty())
        return {BackendStatus::NoLanguagePacks, {}, {}, {}};

    const QString trimmed = languageTag.trimmed();
    QString resolvedTag = trimmed.isEmpty() ? installed.first().tag : QString();
    if (!trimmed.isEmpty()) {
        for (const auto& lang : installed) {
            if (lang.tag.compare(trimmed, Qt::CaseInsensitive) == 0) {
                resolvedTag = lang.tag;
                break;
            }
        }
        if (resolvedTag.isEmpty())
            return {BackendStatus::LanguageNotInstalled, {}, {}, {}};
    }

    const auto inferred = janus::ai::recognizeWithLocalModel(image, resolvedTag);
    if (!inferred.succeeded())
        return {BackendStatus::Failed, {}, {}, inferred.error};

    BackendRecognizeResult result;
    result.status = BackendStatus::Ok;
    result.text = inferred.text;
    result.lines.reserve(inferred.lines.size());
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    for (const auto& det : inferred.lines) {
        OcrLine line;
        line.text = det.text;
        const QStringList tokens = det.text.split(ws, Qt::SkipEmptyParts);
        if (tokens.size() <= 1) {
            line.words.push_back({det.text, det.bounds});
        } else {
            const qreal step = det.bounds.width() / qreal(tokens.size());
            for (int i = 0; i < tokens.size(); ++i) {
                line.words.push_back({tokens[i], QRectF(det.bounds.x() + step * i,
                                                        det.bounds.y(),
                                                        step,
                                                        det.bounds.height())});
            }
        }
        result.lines.push_back(std::move(line));
    }
    return result;
}

std::unique_ptr<janus::spi::IOcrBackend> createPlatformOcrBackend() {
    return std::make_unique<OhosOcrBackend>();
}

}  // namespace janus::ocr::detail
