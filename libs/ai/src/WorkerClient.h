#pragma once

#include "janus/ai/ModelStore.h"
#include <QElapsedTimer>
#include <QJsonObject>
#include <QLockFile>

namespace janus::base { class PerfScope; }

namespace janus::ai::detail {

bool cancelled(const std::atomic_bool* flag);
bool isMainThread();
void setTraceOutcome(janus::base::PerfScope& trace, const Result& result) noexcept;

// Hold this scope through output validation so all model families share one
// inference slot per store. ModelStore continues to own asset verification.
class InferenceAccess final {
public:
    explicit InferenceAccess(const QString& root);
    Result acquire(ModelId model, const std::atomic_bool* cancel,
                   const QElapsedTimer& deadline, qint64 timeoutMs, const QString& timeoutError);
private:
    QString m_root;
    QString m_store;
    QLockFile m_lock;
};

QJsonObject workerRequest(ModelId model, const QString& root, int protocol,
                          const QString& inputPath, const QString& outputPath);

// SR and inpainting both return exact-size RGBA PNGs, retaining source depth.
// Matting's grayscale/native-mask contract intentionally remains separate.
Result readRgbaOutput(const QString& path, const QSize& size, QImage::Format format,
                      qint64 maximumBytes, const QString& invalidError, QImage& output);

} // namespace janus::ai::detail
