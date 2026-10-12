#pragma once

#include <QImage>
#include <QString>
#include <QVector>
#include <atomic>

namespace janus::ai {

enum class ModelId { GeneralMatting, PortraitMatting, SuperResolution, Inpainting };

struct Asset {
    QString fileName;
    QString url;
    QString sha256;
    qint64 size = 0;
    QString archivePath;
};
struct ModelSpec {
    ModelId model;
    QString id;
    QString name;
    QString license;
    Asset asset;
};
struct RuntimeSpec {
    QString version;
    Asset archive;
    QVector<Asset> files;
};
struct Status {
    bool available = false;
    QString message;
};
struct Result {
    QString error;
    bool cancelled = false;
    bool succeeded() const { return error.isEmpty() && !cancelled; }
};
struct InferenceResult : Result { QImage matte; };

// The catalog is embedded in the signed application, never read from a model
// package or the network. No arbitrary model/URL/custom-operator imports.
const ModelSpec& modelSpec(ModelId id);
const RuntimeSpec& runtimeSpec();
QString modelRoot();
QString modelPath(ModelId id, const QString& root = {});
QString runtimePath(const QString& root = {});
QString downloadDescription(ModelId id);

// Only bounded file metadata is inspected here; safe for the GUI thread.
Status status(ModelId id, const QString& root = {});
// Worker-thread APIs. Installs use streamed exact-length SHA-256 validation,
// atomic writes and a shared install lock. Inference re-verifies the assets.
Result install(ModelId id, const std::atomic_bool* cancel = nullptr,
               const QString& root = {});
Result verify(ModelId id, const std::atomic_bool* cancel = nullptr,
              const QString& root = {});
InferenceResult inferMatte(const QImage& source, ModelId id,
                          const std::atomic_bool* cancel = nullptr,
                          const QString& root = {});

} // namespace janus::ai
