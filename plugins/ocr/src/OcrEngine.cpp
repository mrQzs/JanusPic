#include "OcrEngine.h"
#include "OcrEngineBackend.h"

#include <QImage>
#include <QtGlobal>

#include <utility>

namespace janus::ocr {

QVector<OcrLanguage> OcrEngine::availableLanguages() {
    return detail::platformAvailableLanguages();
}

// Platform backends live in OcrEngine_{win,mac,linux,ohos}; keep the
// translation call line anchors below aligned with januspic_en_US.ts.
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
OcrResult OcrEngine::recognize(const QImage& image,
                               const QString& languageTag) {
    if (image.isNull())
        return {{}, {}, qtTrId("没有可识别的图片。")};

    const detail::BackendRecognizeResult backend =
        detail::platformRecognize(image, languageTag);
    if (backend.status == detail::BackendStatus::NoLanguagePacks ||
        backend.status == detail::BackendStatus::LanguageNotInstalled) {
        const QString effectiveTag = backend.status == detail::BackendStatus::NoLanguagePacks ? QString() : languageTag;
        return {{}, {}, effectiveTag.trimmed().isEmpty()
            ? qtTrId("Windows 未安装可用的 OCR 语言包。")
            : qtTrId("Windows 未安装所选 OCR 语言包：%1")
                  .arg(effectiveTag)};
    }
    if (backend.status == detail::BackendStatus::Ok) {
        return {backend.text, backend.lines, {}, false};
    }
    //
    //
    //
    //
    //
    //
    //
    if (backend.status == detail::BackendStatus::ImagePrepFailed) {
        return {{}, {}, qtTrId("无法准备 OCR 图像。")};
    }
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    if (backend.status == detail::BackendStatus::Failed && !backend.detail.isEmpty())
        return {{}, {}, qtTrId("OCR 识别失败：%1").arg(backend.detail)};
    if (backend.status == detail::BackendStatus::Failed && !backend.detail.isEmpty())
        return {{}, {}, qtTrId("OCR 识别失败：%1")
                            .arg(backend.detail)};
    if (backend.status == detail::BackendStatus::Failed)
        return {{}, {}, qtTrId("OCR 识别失败。")};
    //
    //
    //
    return {{}, {}, qtTrId("当前平台不支持离线 OCR。")};
}

}  // namespace janus::ocr
