#pragma once

#include <QDateTime>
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
    QString detail;   // B7-T3:worker 带回的原始错误(如 DirectML 的 HRESULT),只给诊断信息用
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
// B7-T1「更改位置」:写进进程环境变量 JANUS_AI_MODEL_ROOT,本进程里各插件各自链接的
// ModelStore 副本和之后启动的 worker 都按它走。空 = 回到默认位置。
void setModelRoot(const QString& root);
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

// ---- B7-T1 模型管理页 ----
// 只看文件大小(界面线程可用):没有文件 = Missing,大小对 = Ready,大小不对 = Broken。
enum class AssetState { Missing, Ready, Broken };
struct Footprint {
    AssetState state = AssetState::Missing;
    qint64 bytes = 0;   // 磁盘上实际占用(Broken 时是残缺文件的大小)
};
QVector<ModelId> allModels();
Footprint modelFootprint(ModelId id, const QString& root = {});
Footprint runtimeFootprint(const QString& root = {});
// 下载中断留下的压缩包 / 临时文件、旧版本运行库目录。只认这几种已知形态,
// 模型目录里用户自己放的其它东西不算(位置可能被改到一个普通文件夹)。
QStringList leftoverPaths(const QString& root = {});
qint64 leftoverBytes(const QString& root = {});
bool removeModel(ModelId id, const QString& root = {});
bool removeRuntime(const QString& root = {});
bool removeLeftovers(const QString& root = {});
// 只装共享运行库(运行库坏了而模型都好时用)。工作线程调用。
Result installRuntime(const std::atomic_bool* cancel = nullptr, const QString& root = {},
                      InstallProgress* progress = nullptr);
// 把清单里的文件从 from 移到 to(同盘改名,跨盘复制后删)。工作线程调用。
Result relocate(const QString& from, const QString& to, const std::atomic_bool* cancel = nullptr);

// ---- B7-T3 显卡加速(Windows ML 运行库,自带 DirectML) ----
// 显卡包可选:CPU 运行库仍是默认;装了显卡包、偏好不是「只用 CPU」时 worker 改用它的 ORT + DirectML。
const RuntimeSpec& gpuRuntimeSpec();
QString gpuRuntimeLicenseText();   // 微软的许可条款,下载前给用户看并要求同意
QString gpuRuntimeDirectory(const QString& root = {});
Footprint gpuRuntimeFootprint(const QString& root = {});
Result installGpuRuntime(const std::atomic_bool* cancel = nullptr, const QString& root = {},
                         InstallProgress* progress = nullptr);
bool removeGpuRuntime(const QString& root = {});

struct GpuAdapter {
    int index = -1;              // IDXGIFactory::EnumAdapters 的序号 = DirectML 的 device_id
    QString name;
    qint64 dedicatedBytes = 0;
    qint64 sharedBytes = 0;
    bool integrated = false;     // 专用显存不到 512 MB 视为集成显卡
    QString driverVersion;
};
QVector<GpuAdapter> gpuAdapters();   // 跳过软件渲染器;非 Windows 返回空

enum class DeviceKind { Auto, Gpu, Cpu };
struct DevicePreference {
    DeviceKind kind = DeviceKind::Auto;
    int adapter = -1;            // kind == Gpu 时的显卡序号
    bool operator==(const DevicePreference&) const = default;
};
// 存在进程环境变量 JANUS_AI_DEVICE(auto / cpu / gpu:N),各插件里的 ModelStore 副本都读得到。
DevicePreference devicePreference();
void setDevicePreference(const DevicePreference& preference);
QString devicePreferenceText(const DevicePreference& preference);
DevicePreference devicePreferenceFromText(const QString& text);

// 最近一次显卡推理的结果(模型目录里的 device-status.json):出错时自动改用 CPU 重做,并记下原因。
struct DeviceStatus {
    bool valid = false;
    bool ok = false;
    int adapter = -1;
    QString adapterName;
    QString error;               // 失败时的原始错误
    QDateTime when;
};
DeviceStatus deviceStatus(const QString& root = {});
void recordDeviceStatus(const DeviceStatus& status, const QString& root = {});
void clearDeviceStatus(const QString& root = {});

// 这次推理用哪块硬件:偏好 + 显卡包是否就绪 + 上次是否出错。
struct ExecutionPlan {
    bool gpu = false;
    GpuAdapter adapter;
};
ExecutionPlan executionPlan(const QString& root = {});

} // namespace janus::ai
