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
// B7-04:安装失败的大类,界面据此给出「重试 / 改用离线模式」等不同出路。
enum class Failure { None, Offline, NoSpace, Other };
struct Result {
    QString error;
    bool cancelled = false;
    Failure failure = Failure::None;
    bool succeeded() const { return error.isEmpty() && !cancelled; }
};
// 安装进度:worker 写、界面用定时器轮询(QFutureWatcher 的进度信号会合并丢值)。
// total 只算还要下载的字节;phase 见 InstallPhase。
enum class InstallPhase { Checking = 0, Downloading = 1, Verifying = 2 };
struct InstallProgress {
    std::atomic<qint64> done{0};
    std::atomic<qint64> total{0};
    std::atomic<int> phase{int(InstallPhase::Checking)};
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
// 还要下载多少字节(缺运行库时含运行库压缩包)。只看文件大小,界面线程可用。
qint64 pendingDownloadBytes(ModelId id, const QString& root = {});

// Only bounded file metadata is inspected here; safe for the GUI thread.
Status status(ModelId id, const QString& root = {});
// Worker-thread APIs. Installs use streamed exact-length SHA-256 validation,
// atomic writes and a shared install lock. Inference re-verifies the assets.
Result install(ModelId id, const std::atomic_bool* cancel = nullptr,
               const QString& root = {}, InstallProgress* progress = nullptr);
Result verify(ModelId id, const std::atomic_bool* cancel = nullptr,
              const QString& root = {});
InferenceResult inferMatte(const QImage& source, ModelId id,
                          const std::atomic_bool* cancel = nullptr,
                          const QString& root = {});

} // namespace janus::ai
