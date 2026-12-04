#include "OcrEngine.h"

// Local hex formatting used in place of Win32ComScope.h

#include <QBuffer>
#include <QCoreApplication>
#include <QImage>
#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <utility>

#ifdef Q_OS_WIN
#  include <roapi.h>
#  include <winrt/Windows.Foundation.Collections.h>
#  include <winrt/Windows.Foundation.h>
#  include <winrt/Windows.Globalization.h>
#  include <winrt/Windows.Graphics.Imaging.h>
#  include <winrt/Windows.Media.Ocr.h>
#  include <winrt/Windows.Storage.Streams.h>
#endif

namespace janus::ocr {

namespace {

constexpr int kEncodedImageLimit = 128 * 1024 * 1024;

#ifdef Q_OS_WIN

QString fromHString(const winrt::hstring& value) {
    return QString::fromWCharArray(value.c_str(), int(value.size()));
}

void ensureRoApartment() {
    // C++/WinRT caches activation factories process-wide. Tearing down the
    // apartment after a short helper call can invalidate that cache and make a
    // later AvailableRecognizerLanguages call dereference stale COM state.
    // Initialize at most once per worker thread and let Windows reclaim the
    // apartment when the thread/process exits.
    static thread_local const bool initialized = [] {
        const HRESULT hr = ::RoInitialize(RO_INIT_MULTITHREADED);
        // RPC_E_CHANGED_MODE means Qt/the host already owns an STA. WinRT APIs
        // remain callable there.
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
            winrt::throw_hresult(hr);
        return true;
    }();
    Q_UNUSED(initialized);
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
    return source.scaled(limit, limit, Qt::KeepAspectRatio,
                         Qt::SmoothTransformation);
}

#endif

}  // namespace

QVector<OcrLanguage> OcrEngine::availableLanguages() {
#ifdef Q_OS_WIN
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
#else
    return {};
#endif
}

OcrResult OcrEngine::recognize(const QImage& image,
                               const QString& languageTag) {
    if (image.isNull())
        return {{}, {}, qtTrId("没有可识别的图片。")};

#ifdef Q_OS_WIN
    try {
        ensureRoApartment();
        const auto engine = createEngine(languageTag);
        if (!engine) {
            return {{}, {}, languageTag.trimmed().isEmpty()
                ? qtTrId("Windows 未安装可用的 OCR 语言包。")
                : qtTrId("Windows 未安装所选 OCR 语言包：%1")
                      .arg(languageTag)};
        }

        // Encoding through Qt avoids poking the WinRT SoftwareBitmap private
        // buffer ABI. BMP is lossless and decoded entirely in memory.
        const QImage input = fitWindowsLimit(image).convertToFormat(
            QImage::Format_ARGB32);
        const qreal scaleX = qreal(image.width()) / input.width();
        const qreal scaleY = qreal(image.height()) / input.height();
        QByteArray encoded;
        QBuffer buffer(&encoded);
        if (!buffer.open(QIODevice::WriteOnly) || !input.save(&buffer, "BMP")
            || encoded.isEmpty() || encoded.size() > kEncodedImageLimit) {
            return {{}, {}, qtTrId("无法准备 OCR 图像。")};
        }

        using namespace winrt::Windows::Graphics::Imaging;
        using namespace winrt::Windows::Storage::Streams;

        InMemoryRandomAccessStream stream;
        DataWriter writer(stream);
        const auto first = reinterpret_cast<const std::uint8_t*>(encoded.constData());
        writer.WriteBytes(winrt::array_view<const std::uint8_t>(
            first, first + encoded.size()));
        writer.StoreAsync().get();
        writer.FlushAsync().get();
        writer.DetachStream();
        stream.Seek(0);

        const auto decoder = BitmapDecoder::CreateAsync(stream).get();
        const auto bitmap = decoder.GetSoftwareBitmapAsync(
            BitmapPixelFormat::Bgra8, BitmapAlphaMode::Ignore).get();
        const auto recognized = engine.RecognizeAsync(bitmap).get();

        OcrResult result;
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
                                             r.Width * scaleX,
                                             r.Height * scaleY)});
            }
            result.lines.push_back(std::move(line));
        }
        return result;
    } catch (const winrt::hresult_error& e) {
        QString detail = fromHString(e.message()).trimmed();
        if (detail.isEmpty())
            detail = QStringLiteral("0x%1").arg(static_cast<quint32>(e.code()), 8, 16, QLatin1Char('0'));
        return {{}, {}, qtTrId("OCR 识别失败：%1").arg(detail)};
    } catch (const std::exception& e) {
        return {{}, {}, qtTrId("OCR 识别失败：%1")
                            .arg(QString::fromUtf8(e.what()))};
    } catch (...) {
        return {{}, {}, qtTrId("OCR 识别失败。")};
    }
#else
    Q_UNUSED(languageTag);
    return {{}, {}, qtTrId("当前平台不支持离线 OCR。")};
#endif
}

}  // namespace janus::ocr
