#include "../../OcrEngineBackend.h"

#import <CoreFoundation/CoreFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <Vision/Vision.h>

#include <QSet>
#include <algorithm>
#include <utility>

namespace janus::ocr::detail {
namespace {

QString resolvedDisplayName(NSString* nsTag) {
    NSString* display = [[NSLocale currentLocale] localizedStringForLocaleIdentifier:nsTag];
    if (!display || display.length == 0)
        display = [[NSLocale localeWithLocaleIdentifier:@"en_US"] localizedStringForLocaleIdentifier:nsTag];
    QString qDisplay = display ? QString::fromNSString(display).trimmed() : QString();
    if (qDisplay.isEmpty())
        qDisplay = QString::fromNSString(nsTag).trimmed();
    return qDisplay;
}

class MacVisionOcrBackend final : public janus::spi::IOcrBackend {
public:
    std::string backendId() const override { return "apple.vision"; }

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
            outError = res.detail.isEmpty() ? "Apple Vision OCR failed" : res.detail.toUtf8().toStdString();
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
    static const QVector<OcrLanguage> cached = [] {
        @autoreleasepool {
            VNRecognizeTextRequest* request = [[VNRecognizeTextRequest alloc] init];
            request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
            NSError* err = nil;
            NSArray<NSString*>* supported = [request supportedRecognitionLanguagesAndReturnError:&err];
            if (!supported || err) return QVector<OcrLanguage>{};

            QVector<OcrLanguage> result;
            QSet<QString> seen;
            result.reserve(int(supported.count));
            for (NSString* nsTag in supported) {
                const QString tag = QString::fromNSString(nsTag).trimmed();
                if (tag.isEmpty() || seen.contains(tag)) continue;
                seen.insert(tag);
                result.push_back({tag, resolvedDisplayName(nsTag)});
            }
            std::sort(result.begin(), result.end(),
                      [](const OcrLanguage& a, const OcrLanguage& b) {
                          return a.displayName.localeAwareCompare(b.displayName) < 0;
                      });
            return result;
        }
    }();
    return cached;
}

BackendRecognizeResult platformRecognize(const QImage& image, const QString& languageTag) {
    @autoreleasepool {
        const QString trimmedTag = languageTag.trimmed();
        const auto available = platformAvailableLanguages();
        if (available.isEmpty())
            return {BackendStatus::NoLanguagePacks, {}, {}, {}};

        QString matchedTag;
        if (!trimmedTag.isEmpty()) {
            for (const auto& lang : available) {
                if (lang.tag.compare(trimmedTag, Qt::CaseInsensitive) == 0) {
                    matchedTag = lang.tag;
                    break;
                }
            }
            if (matchedTag.isEmpty())
                return {BackendStatus::LanguageNotInstalled, {}, {}, {}};
        }

        const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        if (rgba.isNull() || rgba.width() <= 0 || rgba.height() <= 0 || rgba.sizeInBytes() <= 0)
            return {BackendStatus::ImagePrepFailed, {}, {}, {}};

        CFDataRef cfData = CFDataCreate(kCFAllocatorDefault, rgba.constBits(), CFIndex(rgba.sizeInBytes()));
        if (!cfData) return {BackendStatus::ImagePrepFailed, {}, {}, {}};
        CGDataProviderRef provider = CGDataProviderCreateWithCFData(cfData);
        CFRelease(cfData);
        if (!provider) return {BackendStatus::ImagePrepFailed, {}, {}, {}};
        CGColorSpaceRef colorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (!colorSpace)
            colorSpace = CGColorSpaceCreateDeviceRGB();
        if (!colorSpace) {
            CGDataProviderRelease(provider);
            return {BackendStatus::ImagePrepFailed, {}, {}, {}};
        }
        CGImageRef cgImage = CGImageCreate(
            size_t(rgba.width()),
            size_t(rgba.height()),
            8,
            32,
            size_t(rgba.bytesPerLine()),
            colorSpace,
            uint32_t(kCGBitmapByteOrder32Big) | uint32_t(kCGImageAlphaPremultipliedLast),
            provider,
            nullptr,
            false,
            kCGRenderingIntentDefault);
        CGColorSpaceRelease(colorSpace);
        CGDataProviderRelease(provider);
        if (!cgImage) return {BackendStatus::ImagePrepFailed, {}, {}, {}};

        VNRecognizeTextRequest* request = [[VNRecognizeTextRequest alloc] init];
        request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
        request.usesLanguageCorrection = YES;
        if (!matchedTag.isEmpty()) {
            request.recognitionLanguages = @[ matchedTag.toNSString() ];
        } else {
            if (@available(macOS 13.0, *)) {
                request.automaticallyDetectsLanguage = YES;
            } else {
                NSMutableArray<NSString*>* prefs = [NSMutableArray array];
                for (NSString* pref in @[ @"zh-Hans", @"zh-Hant", @"en-US", @"ja-JP" ]) {
                    for (const auto& lang : available) {
                        if (lang.tag.compare(QString::fromNSString(pref), Qt::CaseInsensitive) == 0) {
                            [prefs addObject:lang.tag.toNSString()];
                            break;
                        }
                    }
                }
                if (prefs.count > 0) request.recognitionLanguages = prefs;
            }
        }

        VNImageRequestHandler* handler = [[VNImageRequestHandler alloc] initWithCGImage:cgImage options:@{}];
        NSError* error = nil;
        const BOOL performed = [handler performRequests:@[ request ] error:&error];
        CGImageRelease(cgImage);
        if (!performed || error) {
            const QString detail = error ? QString::fromNSString(error.localizedDescription).trimmed() : QString();
            return {BackendStatus::Failed, {}, {}, detail};
        }

        BackendRecognizeResult result;
        result.status = BackendStatus::Ok;
        QStringList lineTexts;
        NSArray* observations = request.results;
        result.lines.reserve(int(observations.count));
        NSCharacterSet* ws = [NSCharacterSet whitespaceAndNewlineCharacterSet];
        const qreal imgW = qreal(rgba.width());
        const qreal imgH = qreal(rgba.height());

        for (id rawObs in observations) {
            if (![rawObs isKindOfClass:[VNRecognizedTextObservation class]]) continue;
            auto* obs = static_cast<VNRecognizedTextObservation*>(rawObs);
            VNRecognizedText* best = [[obs topCandidates:1] firstObject];
            if (!best || best.string.length == 0) continue;

            OcrLine line;
            line.text = QString::fromNSString(best.string);
            lineTexts.push_back(line.text);

            NSString* nsStr = best.string;
            const NSUInteger len = nsStr.length;
            NSUInteger idx = 0;
            while (idx < len) {
                while (idx < len && [ws characterIsMember:[nsStr characterAtIndex:idx]]) ++idx;
                if (idx >= len) break;
                NSUInteger end = idx;
                while (end < len && ![ws characterIsMember:[nsStr characterAtIndex:end]]) ++end;
                const NSRange wordRange = NSMakeRange(idx, end - idx);
                NSError* boxErr = nil;
                VNRectangleObservation* wordBox = [best boundingBoxForRange:wordRange error:&boxErr];
                const CGRect norm = wordBox ? wordBox.boundingBox : obs.boundingBox;
                const QRectF pxRect(norm.origin.x * imgW,
                                    (1.0 - norm.origin.y - norm.size.height) * imgH,
                                    norm.size.width * imgW,
                                    norm.size.height * imgH);
                line.words.push_back({QString::fromNSString([nsStr substringWithRange:wordRange]), pxRect});
                idx = end;
            }
            if (line.words.isEmpty()) {
                const CGRect norm = obs.boundingBox;
                const QRectF pxRect(norm.origin.x * imgW,
                                    (1.0 - norm.origin.y - norm.size.height) * imgH,
                                    norm.size.width * imgW,
                                    norm.size.height * imgH);
                line.words.push_back({line.text, pxRect});
            }
            result.lines.push_back(std::move(line));
        }

        result.text = lineTexts.join(QLatin1Char('\n'));
        return result;
    }
}

std::unique_ptr<janus::spi::IOcrBackend> createPlatformOcrBackend() {
    return std::make_unique<MacVisionOcrBackend>();
}

}  // namespace janus::ocr::detail
