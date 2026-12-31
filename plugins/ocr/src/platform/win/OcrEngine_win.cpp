#include "../../OcrEngineBackend.h"

#include <QBuffer>
#include <QtGlobal>

#include <roapi.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <thread>
#include <utility>

namespace janus::ocr::detail {
namespace {

constexpr int kEncodedImageLimit = 128 * 1024 * 1024;

QString fromHString(const winrt::hstring& value) {
    return QString::fromWCharArray(value.c_str(), int(value.size()));
}

// Returns true when the current thread is initialized in the WinRT MTA, or false when the
// current thread is pinned to a COM STA (e.g. Qt GUI thread) where C++/WinRT blocking .get()
// asserts in _DEBUG (`WINRT_ASSERT(!is_sta_thread())`) and risks STA marshaling deadlocks.
bool ensureRoApartment() {
    static thread_local const bool isMta = [] {
        const HRESULT hr = ::RoInitialize(RO_INIT_MULTITHREADED);
        if (hr == RPC_E_CHANGED_MODE)
            return false;
        if (FAILED(hr))
            winrt::throw_hresult(hr);
        return true;
    }();
    return isMta;
}

winrt::Windows::Media::Ocr::OcrEngine createEngine(const QString& tag) {
    using winrt::Windows::Globalization::Language;
    using winrt::Windows::Media::Ocr::OcrEngine;

    if (tag.trimmed().isEmpty())
        return OcrEngine::TryCreateFromUserProfileLanguages();

    const auto language = Language(tag.toStdWString());
    if (!OcrEngine::IsLanguageSupported(language)) return nullptr;
    return OcrEngine::TryCreateFromLanguage(language);
}

QImage fitWindowsLimit(const QImage& source) {
    using winrt::Windows::Media::Ocr::OcrEngine;
    const int limit = int(OcrEngine::MaxImageDimension());
    if (source.width() <= limit && source.height() <= limit) return source;
    return source.scaled(limit, limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

class WinOcrBackend final : public janus::spi::IOcrBackend {
public:
    std::string backendId() const override { return "winrt.ocr"; }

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
            outError = res.detail.isEmpty() ? "Windows OCR failed" : res.detail.toUtf8().toStdString();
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
    try {
        ensureRoApartment();
        QVector<OcrLanguage> result;
        const auto languages =
            winrt::Windows::Media::Ocr::OcrEngine::AvailableRecognizerLanguages();
        result.reserve(int(languages.Size()));
        for (const auto& language : languages) {
            result.push_back({fromHString(language.LanguageTag()),
                              fromHString(language.DisplayName())});
        }
        std::sort(result.begin(), result.end(),
                  [](const OcrLanguage& a, const OcrLanguage& b) {
                      return a.displayName.localeAwareCompare(b.displayName) < 0;
                  });
        return result;
    } catch (...) {
        return {};
    }
}

BackendRecognizeResult platformRecognizeMta(const QImage& image, const QString& languageTag) {
    try {
        (void)ensureRoApartment();
        const auto engine = createEngine(languageTag);
        if (!engine) {
            return {languageTag.trimmed().isEmpty() ? BackendStatus::NoLanguagePacks
                                                    : BackendStatus::LanguageNotInstalled,
                    {}, {}, {}};
        }

        const QImage input = fitWindowsLimit(image).convertToFormat(QImage::Format_ARGB32);
        const qreal scaleX = qreal(image.width()) / input.width();
        const qreal scaleY = qreal(image.height()) / input.height();
        QByteArray encoded;
        QBuffer buffer(&encoded);
        if (!buffer.open(QIODevice::WriteOnly) || !input.save(&buffer, "BMP")
            || encoded.isEmpty() || encoded.size() > kEncodedImageLimit) {
            return {BackendStatus::ImagePrepFailed, {}, {}, {}};
        }

        using namespace winrt::Windows::Graphics::Imaging;
        using namespace winrt::Windows::Storage::Streams;

        InMemoryRandomAccessStream stream;
        DataWriter writer(stream);
        const auto first = reinterpret_cast<const std::uint8_t*>(encoded.constData());
        writer.WriteBytes(winrt::array_view<const std::uint8_t>(first, first + encoded.size()));
        writer.StoreAsync().get();
        writer.FlushAsync().get();
        writer.DetachStream();
        stream.Seek(0);

        const auto decoder = BitmapDecoder::CreateAsync(stream).get();
        const auto bitmap = decoder.GetSoftwareBitmapAsync(
            BitmapPixelFormat::Bgra8, BitmapAlphaMode::Ignore).get();
        const auto recognized = engine.RecognizeAsync(bitmap).get();

        BackendRecognizeResult result;
        result.status = BackendStatus::Ok;
        result.text = fromHString(recognized.Text());
        const auto lines = recognized.Lines();
        result.lines.reserve(int(lines.Size()));
        for (const auto& nativeLine : lines) {
            OcrLine line;
            line.text = fromHString(nativeLine.Text());
            const auto words = nativeLine.Words();
            line.words.reserve(int(words.Size()));
            for (const auto& nativeWord : words) {
                const auto r = nativeWord.BoundingRect();
                line.words.push_back({fromHString(nativeWord.Text()),
                                      QRectF(r.X * scaleX, r.Y * scaleY,
                                             r.Width * scaleX, r.Height * scaleY)});
            }
            result.lines.push_back(std::move(line));
        }
        return result;
    } catch (const winrt::hresult_error& e) {
        QString detail = fromHString(e.message()).trimmed();
        if (detail.isEmpty())
            detail = QStringLiteral("0x%1").arg(static_cast<quint32>(e.code()), 8, 16, QLatin1Char('0'));
        return {BackendStatus::Failed, {}, {}, detail};
    } catch (const std::exception& e) {
        return {BackendStatus::Failed, {}, {}, QString::fromUtf8(e.what())};
    } catch (...) {
        return {BackendStatus::Failed, {}, {}, {}};
    }
}

BackendRecognizeResult platformRecognize(const QImage& image, const QString& languageTag) {
    try {
        if (ensureRoApartment())
            return platformRecognizeMta(image, languageTag);

        BackendRecognizeResult out{BackendStatus::Failed, {}, {}, {}};
        std::thread mtaWorker([&] {
            const HRESULT hr = ::RoInitialize(RO_INIT_MULTITHREADED);
            if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
                out = {BackendStatus::Failed, {}, {},
                       QStringLiteral("0x%1").arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'))};
                return;
            }
            out = platformRecognizeMta(image, languageTag);
            if (SUCCEEDED(hr))
                ::RoUninitialize();
        });
        mtaWorker.join();
        return out;
    } catch (...) {
        return {BackendStatus::Failed, {}, {}, {}};
    }
}

std::unique_ptr<janus::spi::IOcrBackend> createPlatformOcrBackend() {
    return std::make_unique<WinOcrBackend>();
}

}  // namespace janus::ocr::detail
