#include "janus/ai/ModelStore.h"
#include "miniz.h"

#include <QCoreApplication>
#include <QDirIterator>
#include <QSet>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>
#include <QUrl>
#include <cstdlib>
#include <stdlib.h>
#ifdef Q_OS_WIN
#include <windows.h>
#include <dxgi.h>
#endif

// Explicit resource initialization keeps this catalog in consumers of the
// static library, even when the linker otherwise discards unreferenced qrcs.
static void initAiResources() { Q_INIT_RESOURCE(model_assets); }

namespace janus::ai {
namespace {
bool cancelled(const std::atomic_bool* flag) {
    return flag && flag->load(std::memory_order_relaxed);
}
QString rootPath(const QString& root) {
    return root.isEmpty() ? modelRoot() : QDir(root).absolutePath();
}
Asset parseAsset(const QJsonObject& object) {
    return {object.value("fileName").toString(), object.value("url").toString(),
            object.value("sha256").toString(), object.value("size").toInteger(),
            object.value("archivePath").toString()};
}
struct Catalog { ModelSpec general, portrait, superResolution, inpainting; RuntimeSpec runtime, gpu; };
const Catalog& catalog() {
    static const Catalog value = [] {
        initAiResources();
        QFile file(QStringLiteral(":/janus-ai/model-assets.json"));
        if (!file.open(QIODevice::ReadOnly)) qFatal("AI asset catalog missing");
        const QJsonObject document = QJsonDocument::fromJson(file.readAll()).object();
        Catalog result;
        for (const auto& item : document.value("models").toArray()) {
            const auto object = item.toObject();
            const QString id = object.value("id").toString();
            ModelSpec* destination = nullptr;
            ModelId model;
            if (id == QStringLiteral("modnet")) {
                destination = &result.portrait;
                model = ModelId::PortraitMatting;
            } else if (id == QStringLiteral("birefnet-lite")) {
                destination = &result.general;
                model = ModelId::GeneralMatting;
            } else if (id == QStringLiteral("realesr-general-x4v3")) {
                destination = &result.superResolution;
                model = ModelId::SuperResolution;
            } else if (id == QStringLiteral("lama-fp32")) {
                destination = &result.inpainting;
                model = ModelId::Inpainting;
            } else {
                qFatal("Unknown model in embedded AI asset catalog");
                std::abort();
            }
            if (!destination->id.isEmpty()) qFatal("Duplicate model in embedded AI asset catalog");
            *destination = {model, id, object.value("displayName").toString(),
                object.value("license").toString(), parseAsset(object)};
        }
        const auto runtime = document.value("runtime").toObject();
        result.runtime.version = runtime.value("version").toString();
        result.runtime.archive = parseAsset(runtime.value("archive").toObject());
        for (const auto& item : runtime.value("files").toArray())
            result.runtime.files.push_back(parseAsset(item.toObject()));
        const auto gpu = document.value("gpuRuntime").toObject();
        result.gpu.version = gpu.value("version").toString();
        result.gpu.archive = parseAsset(gpu.value("archive").toObject());
        for (const auto& item : gpu.value("files").toArray())
            result.gpu.files.push_back(parseAsset(item.toObject()));
        if (result.gpu.files.isEmpty() || result.gpu.archive.sha256.size() != 64)
            qFatal("Invalid embedded GPU runtime catalog");
        if (result.general.asset.sha256.size() != 64 || result.portrait.asset.sha256.size() != 64
            || result.superResolution.asset.sha256.size() != 64
            || result.inpainting.asset.sha256.size() != 64
            || result.runtime.files.isEmpty() || result.runtime.archive.sha256.size() != 64)
            qFatal("Invalid embedded AI asset catalog");
        return result;
    }();
    return value;
}
QString runtimeDirectory(const QString& root) {
    return rootPath(root) + QStringLiteral("/onnxruntime-") + runtimeSpec().version;
}
bool hasSize(const QString& path, const Asset& asset) {
    const QFileInfo info(path);
    return info.isFile() && !info.isSymLink() && info.size() == asset.size;
}
bool matches(const QString& path, const Asset& asset, const std::atomic_bool* cancel) {
    if (!hasSize(path, asset)) return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        if (cancelled(cancel)) return false;
        const QByteArray block = file.read(1024 * 1024);
        if (block.isEmpty() && file.error() != QFile::NoError) return false;
        hash.addData(block);
    }
    return QString::fromLatin1(hash.result().toHex()) == asset.sha256;
}
Result download(const Asset& asset, const QString& path, const std::atomic_bool* cancel,
                InstallProgress* progress = nullptr, qint64 base = 0) {
    if (cancelled(cancel)) return {{}, true};
    if (progress) progress->phase.store(int(InstallPhase::Checking), std::memory_order_relaxed);
    if (matches(path, asset, cancel)) return {};
    if (cancelled(cancel)) return {{}, true};
    const QUrl url(asset.url);
    if (url.scheme() != QStringLiteral("https") || asset.size <= 0 || asset.size > 512LL * 1024 * 1024)
        return {qtTrId("模型下载清单无效。")};
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly)) return {qtTrId("无法写入模型目录。")};
    if (progress) progress->phase.store(int(InstallPhase::Downloading), std::memory_order_relaxed);
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    auto* reply = manager.get(request);
    reply->setReadBufferSize(1024 * 1024);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QEventLoop loop;
    QTimer cancellationPoll, deadline;
    cancellationPoll.setInterval(50);
    deadline.setSingleShot(true);
    QString error;
    qint64 written = 0;
    auto drain = [&] {
        while (reply->bytesAvailable() > 0 && error.isEmpty()) {
            const QByteArray block = reply->read(256 * 1024);
            if (written + block.size() > asset.size) {
                error = qtTrId("模型下载大小与清单不符。");
                reply->abort();
                break;
            }
            if (output.write(block) != block.size()) {
                error = qtTrId("模型写入失败，请检查磁盘空间。");
                reply->abort();
                break;
            }
            hash.addData(block);
            written += block.size();
            if (progress) progress->done.store(base + written, std::memory_order_relaxed);
        }
    };
    QObject::connect(reply, &QIODevice::readyRead, &loop, drain);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&cancellationPoll, &QTimer::timeout, &loop, [&] {
        if (cancelled(cancel)) reply->abort();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop, [&] {
        error = qtTrId("模型下载超时，请稍后重试。");
        reply->abort();
    });
    cancellationPoll.start();
    deadline.start(15 * 60 * 1000);
    loop.exec();
    drain();
    if (cancelled(cancel)) return {{}, true};
    if (!error.isEmpty()) return {error};
    if (reply->error() != QNetworkReply::NoError) {
        // B7-04:连不上网和其它下载失败分开,界面给不同出路。
        switch (reply->error()) {
        case QNetworkReply::HostNotFoundError:
        case QNetworkReply::TemporaryNetworkFailureError:
        case QNetworkReply::NetworkSessionFailedError:
        case QNetworkReply::UnknownNetworkError:
            return {qtTrId("现在没有网络。模型需要联网下载一次。"), false, Failure::Offline};
        default:
            return {qtTrId("模型下载失败：%1").arg(reply->errorString()), false, Failure::Other};
        }
    }
    if (written != asset.size || QString::fromLatin1(hash.result().toHex()) != asset.sha256)
        return {qtTrId("模型校验失败，下载内容未被安装。")};
    if (!output.commit()) return {qtTrId("模型安装写入失败。")};
    return {};
}
Result extractRuntime(const RuntimeSpec& spec, const QString& archivePath, const QString& destination,
                      const std::atomic_bool* cancel) {
    QFile file(archivePath);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 128LL * 1024 * 1024)
        return {qtTrId("无法读取模型运行库。")};
    const QByteArray bytes = file.readAll();
    mz_zip_archive archive{};
    if (!mz_zip_reader_init_mem(&archive, bytes.constData(), size_t(bytes.size()), 0))
        return {qtTrId("模型运行库压缩包无效。")};
    struct End { mz_zip_archive* archive; ~End() { mz_zip_reader_end(archive); } } end{&archive};
    // Extract only catalogued regular files, never any archive-provided path.
    for (const auto& asset : spec.files) {
        if (cancelled(cancel)) return {{}, true};
        const QByteArray entry = asset.archivePath.toUtf8();
        const int index = mz_zip_reader_locate_file(&archive, entry.constData(), nullptr, 0);
        mz_zip_archive_file_stat stat{};
        if (index < 0 || !mz_zip_reader_file_stat(&archive, mz_uint(index), &stat)
            || stat.m_is_directory || stat.m_uncomp_size != mz_uint64(asset.size)
            || asset.size <= 0 || asset.size > 128LL * 1024 * 1024)
            return {qtTrId("模型运行库内容与清单不符。")};
        QByteArray extracted(qsizetype(asset.size), Qt::Uninitialized);
        if (!mz_zip_reader_extract_to_mem(&archive, mz_uint(index), extracted.data(),
                                         size_t(extracted.size()), 0)
            || QCryptographicHash::hash(extracted, QCryptographicHash::Sha256).toHex() != asset.sha256.toLatin1())
            return {qtTrId("模型运行库校验失败。")};
        if (cancelled(cancel)) return {{}, true};
        QSaveFile output(destination + QLatin1Char('/') + asset.fileName);
        if (!output.open(QIODevice::WriteOnly) || output.write(extracted) != extracted.size() || !output.commit())
            return {qtTrId("模型运行库安装失败。")};
    }
    return {};
}
} // namespace

const ModelSpec& modelSpec(ModelId id) {
    switch (id) {
    case ModelId::GeneralMatting: return catalog().general;
    case ModelId::PortraitMatting: return catalog().portrait;
    case ModelId::SuperResolution: return catalog().superResolution;
        case ModelId::Inpainting: return catalog().inpainting;
    }
    qFatal("Invalid AI model identifier");
    std::abort();
}
const RuntimeSpec& runtimeSpec() { return catalog().runtime; }
QString modelRoot() {
    const QString override = qEnvironmentVariable("JANUS_AI_MODEL_ROOT");
    if (!override.isEmpty()) return QDir(override).absolutePath();
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/models");
}
void setModelRoot(const QString& root) {
#ifdef Q_OS_WIN
    // qputenv 走 ANSI 代码页,中文路径会被读回成乱码;直接用宽字符版本。
    _wputenv_s(L"JANUS_AI_MODEL_ROOT", reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(root).utf16()));
#else
    if (root.isEmpty()) qunsetenv("JANUS_AI_MODEL_ROOT");
    else qputenv("JANUS_AI_MODEL_ROOT", root.toLocal8Bit());
#endif
}
QString modelPath(ModelId id, const QString& root) {
    const auto& spec = modelSpec(id);
    return rootPath(root) + QLatin1Char('/') + spec.id + QLatin1Char('/') + spec.asset.fileName;
}
QString runtimePath(const QString& root) {
    return runtimeDirectory(root) + QStringLiteral("/onnxruntime.dll");
}
qint64 pendingDownloadBytes(ModelId id, const QString& root) {
    qint64 bytes = hasSize(modelPath(id, root), modelSpec(id).asset) ? 0 : modelSpec(id).asset.size;
    for (const auto& asset : runtimeSpec().files) {
        if (!hasSize(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset)) {
            bytes += runtimeSpec().archive.size;
            break;
        }
    }
    return bytes;
}

QString downloadDescription(ModelId id) {
    const auto& spec = modelSpec(id);
    return qtTrId("首次安装需下载约 %1 MB 模型和 %2 MB 共享运行库。图片仅在本机处理。")
        .arg((spec.asset.size + 999999) / 1000000)
        .arg((runtimeSpec().archive.size + 999999) / 1000000);
}
Status status(ModelId id, const QString& root) {
    if (!QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/JanusAiWorker.exe")))
        return {false, qtTrId("模型处理程序缺失，请重新安装 JanusPic。")};
    if (!hasSize(modelPath(id, root), modelSpec(id).asset))
        return {false, qtTrId("此模型尚未安装，或文件不完整。")};
    for (const auto& asset : runtimeSpec().files)
        if (!hasSize(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset))
            return {false, qtTrId("模型运行库尚未安装，或文件不完整。")};
    return {true, qtTrId("模型已安装，处理将在本机完成。")};
}
Result verify(ModelId id, const std::atomic_bool* cancel, const QString& root) {
    if (!matches(modelPath(id, root), modelSpec(id).asset, cancel))
        return cancelled(cancel) ? Result{{}, true} : Result{qtTrId("模型校验失败，请重新安装模型。")};
    for (const auto& asset : runtimeSpec().files)
        if (!matches(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset, cancel))
            return cancelled(cancel) ? Result{{}, true} : Result{qtTrId("模型运行库校验失败，请重新安装模型。")};
    return {};
}
namespace {
Footprint footprintOf(const QString& path, const Asset& asset) {
    const QFileInfo info(path);
    if (!info.isFile()) return {};
    return {info.size() == asset.size ? AssetState::Ready : AssetState::Broken, info.size()};
}
qint64 pathBytes(const QString& path) {
    const QFileInfo info(path);
    if (info.isFile()) return info.size();
    qint64 total = 0;
    QDirIterator it(path, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) total += QFileInfo(it.next()).size();
    return total;
}
bool removePath(const QString& path) {
    const QFileInfo info(path);
    if (!info.exists()) return true;
    return info.isDir() ? QDir(path).removeRecursively() : QFile::remove(path);
}
// 清单里的全部文件:相对路径 → 清单项。
QVector<QPair<QString, Asset>> catalogFiles() {
    QVector<QPair<QString, Asset>> files;
    for (const ModelId id : allModels()) {
        const auto& spec = modelSpec(id);
        files.push_back({spec.id + QLatin1Char('/') + spec.asset.fileName, spec.asset});
    }
    const QString runtimeDir = QStringLiteral("onnxruntime-") + runtimeSpec().version;
    for (const auto& asset : runtimeSpec().files)
        files.push_back({runtimeDir + QLatin1Char('/') + asset.fileName, asset});
    const QString gpuDir = QStringLiteral("windowsml-") + gpuRuntimeSpec().version;
    for (const auto& asset : gpuRuntimeSpec().files)
        files.push_back({gpuDir + QLatin1Char('/') + asset.fileName, asset});
    return files;
}
Result installArchiveLocked(const RuntimeSpec& spec, const QString& archive, const QString& destination,
                            const std::atomic_bool* cancel, InstallProgress* progress, qint64* base) {
    const Result downloaded = download(spec.archive, archive, cancel, progress, *base);
    if (!downloaded.succeeded()) return downloaded;
    *base += spec.archive.size;
    if (progress) progress->phase.store(int(InstallPhase::Verifying), std::memory_order_relaxed);
    const Result extracted = extractRuntime(spec, archive, destination, cancel);
    if (!extracted.succeeded()) return extracted;
    QFile::remove(archive);
    return {};
}
Result installRuntimeLocked(const QString& root, const std::atomic_bool* cancel,
                            InstallProgress* progress, qint64* base) {
    return installArchiveLocked(runtimeSpec(), rootPath(root) + QStringLiteral("/runtime-download.zip"),
                                runtimeDirectory(root), cancel, progress, base);
}
QString statusPath(const QString& root) { return rootPath(root) + QStringLiteral("/device-status.json"); }
}  // namespace

QVector<ModelId> allModels() {
    return {ModelId::GeneralMatting, ModelId::PortraitMatting, ModelId::SuperResolution, ModelId::Inpainting};
}

Footprint modelFootprint(ModelId id, const QString& root) {
    return footprintOf(modelPath(id, root), modelSpec(id).asset);
}

Footprint runtimeFootprint(const QString& root) {
    Footprint total;
    bool anyMissing = false, anyBroken = false, anyPresent = false;
    for (const auto& asset : runtimeSpec().files) {
        const Footprint f = footprintOf(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset);
        total.bytes += f.bytes;
        anyMissing = anyMissing || f.state == AssetState::Missing;
        anyBroken = anyBroken || f.state == AssetState::Broken;
        anyPresent = anyPresent || f.state != AssetState::Missing;
    }
    total.state = anyBroken || (anyMissing && anyPresent) ? AssetState::Broken
                : anyMissing                              ? AssetState::Missing
                                                          : AssetState::Ready;
    return total;
}

QStringList leftoverPaths(const QString& root) {
    const QDir dir(rootPath(root));
    QStringList paths;
    if (!dir.exists()) return paths;
    const QString archive = dir.filePath(QStringLiteral("runtime-download.zip"));
    if (QFileInfo::exists(archive)) paths << archive;
    const QString gpuArchive = dir.filePath(QStringLiteral("gpu-runtime-download.nupkg"));
    if (QFileInfo::exists(gpuArchive)) paths << gpuArchive;
    const QString currentRuntime = QStringLiteral("onnxruntime-") + runtimeSpec().version;
    for (const QString& name : dir.entryList({QStringLiteral("onnxruntime-*")}, QDir::Dirs | QDir::NoDotAndDotDot))
        if (name != currentRuntime) paths << dir.filePath(name);
    const QString currentGpu = QStringLiteral("windowsml-") + gpuRuntimeSpec().version;
    for (const QString& name : dir.entryList({QStringLiteral("windowsml-*")}, QDir::Dirs | QDir::NoDotAndDotDot))
        if (name != currentGpu) paths << dir.filePath(name);
    // 模型目录 / 当前运行库目录里清单以外的文件(QSaveFile 中断留下的临时文件等)。
    QHash<QString, QStringList> expected;
    for (const auto& [relative, asset] : catalogFiles()) {
        const int slash = relative.indexOf(QLatin1Char('/'));
        expected[relative.left(slash)] << relative.mid(slash + 1);
    }
    for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
        const QDir sub(dir.filePath(it.key()));
        if (!sub.exists()) continue;
        for (const QString& name : sub.entryList(QDir::Files | QDir::Hidden))
            if (!it.value().contains(name)) paths << sub.filePath(name);
    }
    return paths;
}

qint64 leftoverBytes(const QString& root) {
    qint64 total = 0;
    for (const QString& path : leftoverPaths(root)) total += pathBytes(path);
    return total;
}

bool removeModel(ModelId id, const QString& root) {
    return removePath(modelPath(id, root));
}

bool removeRuntime(const QString& root) {
    bool ok = true;
    for (const auto& asset : runtimeSpec().files)
        ok = removePath(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName) && ok;
    return ok;
}

bool removeLeftovers(const QString& root) {
    bool ok = true;
    for (const QString& path : leftoverPaths(root)) ok = removePath(path) && ok;
    return ok;
}

Result installRuntime(const std::atomic_bool* cancel, const QString& root, InstallProgress* progress) {
    const QString directory = rootPath(root);
    if (!QDir().mkpath(runtimeDirectory(root))) return {qtTrId("无法创建模型目录。")};
    QLockFile lock(directory + QStringLiteral("/install.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) return {qtTrId("另一个模型正在安装，请稍后重试。")};
    if (progress) {
        progress->total.store(runtimeSpec().archive.size, std::memory_order_relaxed);
        progress->done.store(0, std::memory_order_relaxed);
    }
    qint64 base = 0;
    return installRuntimeLocked(root, cancel, progress, &base);
}

const RuntimeSpec& gpuRuntimeSpec() { return catalog().gpu; }

QString gpuRuntimeLicenseText() {
    initAiResources();
    QFile file(QStringLiteral(":/janus-ai/licenses/WindowsML-Runtime-License.txt"));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

QString gpuRuntimeDirectory(const QString& root) {
    return rootPath(root) + QStringLiteral("/windowsml-") + gpuRuntimeSpec().version;
}

Footprint gpuRuntimeFootprint(const QString& root) {
    Footprint total;
    bool anyMissing = false, anyBroken = false, anyPresent = false;
    for (const auto& asset : gpuRuntimeSpec().files) {
        const Footprint f = footprintOf(gpuRuntimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset);
        total.bytes += f.bytes;
        anyMissing = anyMissing || f.state == AssetState::Missing;
        anyBroken = anyBroken || f.state == AssetState::Broken;
        anyPresent = anyPresent || f.state != AssetState::Missing;
    }
    total.state = anyBroken || (anyMissing && anyPresent) ? AssetState::Broken
                : anyMissing                              ? AssetState::Missing
                                                          : AssetState::Ready;
    return total;
}

Result installGpuRuntime(const std::atomic_bool* cancel, const QString& root, InstallProgress* progress) {
    const QString directory = rootPath(root);
    if (!QDir().mkpath(gpuRuntimeDirectory(root))) return {qtTrId("无法创建模型目录。")};
    QLockFile lock(directory + QStringLiteral("/install.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) return {qtTrId("另一个模型正在安装，请稍后重试。")};
    const QStorageInfo storage(directory);
    qint64 needed = gpuRuntimeSpec().archive.size;
    for (const auto& asset : gpuRuntimeSpec().files) needed += asset.size;
    if (storage.isValid() && storage.bytesAvailable() >= 0 && storage.bytesAvailable() < needed) {
        const auto mb = [](qint64 v) { return (v + 999999) / 1000000; };
        return {qtTrId("需要 %1 MB，模型所在的 %2 只剩 %3 MB。")
                    .arg(mb(needed)).arg(QDir::toNativeSeparators(storage.rootPath()))
                    .arg(mb(storage.bytesAvailable())),
                false, Failure::NoSpace};
    }
    if (progress) {
        progress->total.store(gpuRuntimeSpec().archive.size, std::memory_order_relaxed);
        progress->done.store(0, std::memory_order_relaxed);
    }
    qint64 base = 0;
    return installArchiveLocked(gpuRuntimeSpec(), directory + QStringLiteral("/gpu-runtime-download.nupkg"),
                                gpuRuntimeDirectory(root), cancel, progress, &base);
}

bool removeGpuRuntime(const QString& root) {
    bool ok = true;
    for (const auto& asset : gpuRuntimeSpec().files)
        ok = removePath(gpuRuntimeDirectory(root) + QLatin1Char('/') + asset.fileName) && ok;
    return ok;
}

QVector<GpuAdapter> gpuAdapters() {
    QVector<GpuAdapter> adapters;
#ifdef Q_OS_WIN
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return adapters;
    IDXGIAdapter1* adapter = nullptr;
    QSet<QString> seen;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        const bool described = SUCCEEDED(adapter->GetDesc1(&desc));
        // 远程桌面 / 串流软件的虚拟显示器会让同一块显卡在列表里重复出现(型号、子系统号都一样),只留第一个。
        const QString identity = QStringLiteral("%1:%2:%3:%4").arg(desc.VendorId).arg(desc.DeviceId)
                                     .arg(desc.SubSysId).arg(desc.Revision);
        if (described && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            && desc.VendorId != 0x1414   // 0x1414 = Microsoft Basic Render
            && !seen.contains(identity)) {
            seen.insert(identity);
            GpuAdapter a;
            a.index = int(i);
            a.name = QString::fromWCharArray(desc.Description).trimmed();
            a.dedicatedBytes = qint64(desc.DedicatedVideoMemory);
            a.sharedBytes = qint64(desc.SharedSystemMemory);
            a.integrated = a.dedicatedBytes < 512LL * 1024 * 1024;
            LARGE_INTEGER umd{};
            if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd)))
                a.driverVersion = QStringLiteral("%1.%2.%3.%4").arg(HIWORD(umd.HighPart)).arg(LOWORD(umd.HighPart))
                                      .arg(HIWORD(umd.LowPart)).arg(LOWORD(umd.LowPart));
            adapters.push_back(a);
        }
        adapter->Release();
    }
    factory->Release();
#endif
    return adapters;
}

QString devicePreferenceText(const DevicePreference& p) {
    switch (p.kind) {
    case DeviceKind::Cpu: return QStringLiteral("cpu");
    case DeviceKind::Gpu: return QStringLiteral("gpu:%1").arg(p.adapter);
    case DeviceKind::Auto: break;
    }
    return QStringLiteral("auto");
}

DevicePreference devicePreferenceFromText(const QString& text) {
    if (text == QLatin1String("cpu")) return {DeviceKind::Cpu, -1};
    if (text.startsWith(QLatin1String("gpu:"))) {
        bool ok = false;
        const int index = text.mid(4).toInt(&ok);
        if (ok && index >= 0) return {DeviceKind::Gpu, index};
    }
    return {};
}

DevicePreference devicePreference() {
    return devicePreferenceFromText(qEnvironmentVariable("JANUS_AI_DEVICE"));
}

void setDevicePreference(const DevicePreference& preference) {
    qputenv("JANUS_AI_DEVICE", devicePreferenceText(preference).toLatin1());
}

DeviceStatus deviceStatus(const QString& root) {
    QFile file(statusPath(root));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024) return {};
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    if (o.isEmpty()) return {};
    DeviceStatus s;
    s.valid = true;
    s.ok = o.value(QStringLiteral("ok")).toBool();
    s.adapter = o.value(QStringLiteral("adapter")).toInt(-1);
    s.adapterName = o.value(QStringLiteral("adapterName")).toString();
    s.error = o.value(QStringLiteral("error")).toString();
    s.when = QDateTime::fromString(o.value(QStringLiteral("when")).toString(), Qt::ISODate);
    return s;
}

void recordDeviceStatus(const DeviceStatus& s, const QString& root) {
    if (!QDir().mkpath(rootPath(root))) return;
    QSaveFile file(statusPath(root));
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QJsonDocument(QJsonObject{
        {QStringLiteral("ok"), s.ok}, {QStringLiteral("adapter"), s.adapter},
        {QStringLiteral("adapterName"), s.adapterName}, {QStringLiteral("error"), s.error.left(400)},
        {QStringLiteral("when"), s.when.toString(Qt::ISODate)}}).toJson(QJsonDocument::Compact));
    file.commit();
}

void clearDeviceStatus(const QString& root) { QFile::remove(statusPath(root)); }

ExecutionPlan executionPlan(const QString& root) {
    ExecutionPlan plan;
    const DevicePreference preference = devicePreference();
    if (preference.kind == DeviceKind::Cpu || gpuRuntimeFootprint(root).state != AssetState::Ready) return plan;
    const QVector<GpuAdapter> adapters = gpuAdapters();
    if (preference.kind == DeviceKind::Gpu) {
        for (const GpuAdapter& a : adapters)
            if (a.index == preference.adapter) return {true, a};
        return plan;   // 选的显卡不在了:用 CPU
    }
    // 自动:挑专用显存最多的独立显卡;它上次出过错就先用 CPU,等用户在设备页点「重试」。
    const GpuAdapter* best = nullptr;
    for (const GpuAdapter& a : adapters)
        if (!a.integrated && (!best || a.dedicatedBytes > best->dedicatedBytes)) best = &a;
    if (!best) return plan;
    const DeviceStatus last = deviceStatus(root);
    if (last.valid && !last.ok && last.adapter == best->index) return plan;
    return {true, *best};
}

Result relocate(const QString& from, const QString& to, const std::atomic_bool* cancel) {
    const QDir source(QDir(from).absolutePath());
    const QDir target(QDir(to).absolutePath());
    if (source == target) return {};
    for (const auto& [relative, asset] : catalogFiles()) {
        if (cancelled(cancel)) return {{}, true};
        const QString src = source.filePath(relative);
        if (!QFileInfo(src).isFile()) continue;
        const QString dst = target.filePath(relative);
        if (!QDir().mkpath(QFileInfo(dst).absolutePath())) return {qtTrId("无法创建模型目录。")};
        QFile::remove(dst);
        if (QFile::rename(src, dst)) continue;
        // 跨盘:先复制再删,复制失败不动原文件。
        if (!QFile::copy(src, dst)) {
            QFile::remove(dst);
            return {qtTrId("无法把模型复制到新位置，请检查磁盘空间。")};
        }
        QFile::remove(src);
    }
    return {};
}

Result install(ModelId id, const std::atomic_bool* cancel, const QString& root,
               InstallProgress* progress) {
    const QString directory = rootPath(root);
    if (!QDir().mkpath(directory)) return {qtTrId("无法创建模型目录。")};
    QLockFile lock(directory + QStringLiteral("/install.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) return {qtTrId("另一个模型正在安装，请稍后重试。")};
    if (cancelled(cancel)) return {{}, true};
    const auto& spec = modelSpec(id);
    if (!QDir().mkpath(runtimeDirectory(root)) || !QDir().mkpath(QFileInfo(modelPath(id, root)).absolutePath()))
        return {qtTrId("无法创建模型目录。")};
    if (progress) progress->phase.store(int(InstallPhase::Checking), std::memory_order_relaxed);
    bool runtimeReady = true;
    for (const auto& asset : runtimeSpec().files)
        runtimeReady = matches(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset, cancel) && runtimeReady;
    if (cancelled(cancel)) return {{}, true};
    const bool modelPresent = hasSize(modelPath(id, root), spec.asset);
    // 需要的空间:运行库压缩包 + 解出的文件 + 模型。工作线程里查(网络盘可能卡住)。
    qint64 needed = modelPresent ? 0 : spec.asset.size;
    qint64 toDownload = needed;
    if (!runtimeReady) {
        needed += runtimeSpec().archive.size;
        toDownload += runtimeSpec().archive.size;
        for (const auto& asset : runtimeSpec().files) needed += asset.size;
    }
    if (progress) {
        progress->total.store(toDownload, std::memory_order_relaxed);
        progress->done.store(0, std::memory_order_relaxed);
    }
    const QStorageInfo storage(directory);
    if (needed > 0 && storage.isValid() && storage.bytesAvailable() >= 0
        && storage.bytesAvailable() < needed) {
        const auto mb = [](qint64 v) { return (v + 999999) / 1000000; };
        return {qtTrId("需要 %1 MB，模型所在的 %2 只剩 %3 MB。")
                    .arg(mb(needed)).arg(QDir::toNativeSeparators(storage.rootPath()))
                    .arg(mb(storage.bytesAvailable())),
                false, Failure::NoSpace};
    }
    qint64 base = 0;
    if (!runtimeReady) {
        const Result runtime = installRuntimeLocked(root, cancel, progress, &base);
        if (!runtime.succeeded()) return runtime;
    }
    return download(spec.asset, modelPath(id, root), cancel, progress, base);
}
} // namespace janus::ai
