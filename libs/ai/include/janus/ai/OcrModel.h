#pragma once

#include "janus/ai/ModelStore.h"

#include <QImage>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QVector>

#include <atomic>
#include <optional>

namespace janus::ai {

struct OcrModelPackage {
    QString languageTag;     // e.g. "zh-Hans", "en"
    QString displayName;     // user-facing language label
    QString modelName;       // e.g. "PaddleOCR PP-OCRv4 (RapidOCR ONNX)"
    QString sourceUrl;       // upstream repository / model card URL
    QString license;         // e.g. "Apache-2.0"
    QString licenseUrl;      // upstream license URL
    Asset   detAsset;        // text detection ONNX model (DBNet)
    Asset   recAsset;        // text recognition ONNX model (SVTR/CRNN with embedded charset metadata)
};

struct OcrDetectedLine {
    QString text;
    QRectF  bounds;          // exact pixel coordinates in the original input image
    double  score = 0.0;
};

struct OcrInferenceResult : Result {
    QString                  text;
    QVector<OcrDetectedLine> lines;
};

// Embedded verified catalog of Apache-2.0 PP-OCRv4/v3 ONNX packages.
QVector<OcrModelPackage>        ocrModelPackages();
std::optional<OcrModelPackage>  ocrModelPackage(const QString& languageTag);

QString ocrDetModelPath(const QString& languageTag, const QString& root = {});
QString ocrRecModelPath(const QString& languageTag, const QString& root = {});

// GUI-thread-safe metadata checks (file size only; no hashing or network).
qint64 pendingOcrDownloadBytes(const QString& languageTag, const QString& root = {});
Status ocrModelStatus(const QString& languageTag, const QString& root = {});
QString ocrDownloadDescription(const QString& languageTag);

// Worker-thread APIs: streamed exact-size SHA-256 verification before atomic commit.
// mirrorBaseUrl is optional (only https:// or loopback http://127.0.0.1/localhost permitted).
Result installOcrModel(const QString& languageTag,
                       const std::atomic_bool* cancel = nullptr,
                       const QString& root = {},
                       InstallProgress* progress = nullptr,
                       const QString& mirrorBaseUrl = {});

Result verifyOcrModel(const QString& languageTag,
                      const std::atomic_bool* cancel = nullptr,
                      const QString& root = {});

bool removeOcrModel(const QString& languageTag, const QString& root = {});

// Executes local ONNX OCR in the isolated JanusAiWorker subprocess (protocol 4).
// Must be called off the GUI thread.
OcrInferenceResult recognizeWithLocalModel(const QImage& source,
                                           const QString& languageTag = {},
                                           const std::atomic_bool* cancel = nullptr,
                                           const QString& root = {},
                                           int timeoutMs = 120000);

// Strict validator/parser for protocol-4 worker JSON output.
OcrInferenceResult parseOcrWorkerOutput(const QByteArray& jsonBytes,
                                        const QSize& imageSize);

}  // namespace janus::ai
