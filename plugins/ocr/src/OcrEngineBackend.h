#pragma once

#include "OcrEngine.h"
#include "janus/spi/UiShellPlatformSpi.h"

#include <QImage>
#include <memory>

namespace janus::ocr::detail {

enum class BackendStatus {
    Ok = 0,
    NoLanguagePacks,
    LanguageNotInstalled,
    ImagePrepFailed,
    Failed,
    Unsupported
};

struct BackendRecognizeResult {
    BackendStatus    status = BackendStatus::Ok;
    QString          text;
    QVector<OcrLine> lines;
    QString          detail;
};

inline QImage imageFromPixelBufferView(const janus::spi::PixelBufferView& view) {
    if (view.bytes.empty() || view.width == 0 || view.height == 0 || view.strideBytes == 0)
        return {};
    const size_t required = size_t(view.strideBytes) * size_t(view.height);
    if (view.bytes.size() < required)
        return {};
    QImage::Format fmt = QImage::Format_Invalid;
    switch (view.format) {
        case janus::spi::PixelFormat::Rgba8888: fmt = QImage::Format_RGBA8888; break;
        case janus::spi::PixelFormat::Bgra8888: fmt = QImage::Format_ARGB32; break;
        default: return {};
    }
    return QImage(view.bytes.data(), int(view.width), int(view.height), int(view.strideBytes), fmt).copy();
}

QVector<OcrLanguage> platformAvailableLanguages();
BackendRecognizeResult platformRecognize(const QImage& image, const QString& languageTag);
std::unique_ptr<janus::spi::IOcrBackend> createPlatformOcrBackend();

}  // namespace janus::ocr::detail
