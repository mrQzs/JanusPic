#include "janus/ai/OcrModel.h"

#include "PerfImageIo.h"
#include "WorkerClient.h"
#include "WorkerProcess.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"
#include "AiPlatformBackend.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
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
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace janus::ai {

namespace {

constexpr auto kRapidOcrRevision = "1cfba2e90fc938db55889873735088de210cc173";
constexpr qint64 kMaxOcrOutputBytes = 4LL * 1024 * 1024;
constexpr qint64 kMaxOcrInputPixels = 16LL * 1024 * 1024;
constexpr int kMaxOcrSide = 8192;

QString rootPath(const QString& root) {
    return root.isEmpty() ? modelRoot() : QDir(root).absolutePath();
}

QString runtimeDirectory(const QString& root) {
    return rootPath(root) + QStringLiteral("/onnxruntime-") + runtimeSpec().version;
}

QString hashOf(const RuntimeSpec& spec, const QString& fileName) {
    for (const auto& file : spec.files)
        if (file.fileName == fileName) return file.sha256;
    return {};
}

bool hasExactSize(const QString& path, const Asset& asset) {
    const QFileInfo fi(path);
    return fi.isFile() && !fi.isSymLink() && fi.size() == asset.size;
}

bool matchesSha256(const QString& path, const Asset& asset, const std::atomic_bool* cancel) {
    if (!hasExactSize(path, asset)) return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!f.atEnd()) {
        if (detail::cancelled(cancel)) return false;
        const QByteArray block = f.read(1024 * 1024);
        if (block.isEmpty() && f.error() != QFile::NoError) return false;
        hash.addData(block);
    }
    return QString::fromLatin1(hash.result().toHex()) == asset.sha256;
}

bool isAllowedDownloadUrl(const QUrl& url) {
    if (!url.isValid()) return false;
    if (url.scheme() == QLatin1String("https")) return !url.host().isEmpty();
    if (url.scheme() == QLatin1String("http")) {
        const QString h = url.host().toLower();
        return h == QLatin1String("127.0.0.1") || h == QLatin1String("localhost") || h == QLatin1String("::1");
    }
    return false;
}

QUrl resolveDownloadUrl(const Asset& asset, const QString& mirrorBaseUrl) {
    if (mirrorBaseUrl.trimmed().isEmpty()) return QUrl(asset.url);
    QString base = mirrorBaseUrl.trimmed();
    if (!base.endsWith(QLatin1Char('/'))) base += QLatin1Char('/');
    return QUrl(base + asset.fileName);
}

Result downloadVerifiedAsset(const Asset& asset,
                             const QString& destinationPath,
                             const std::atomic_bool* cancel,
                             InstallProgress* progress,
                             qint64 baseBytes,
                             const QString& mirrorBaseUrl) {
    if (detail::cancelled(cancel)) return {{}, true};
    if (progress) progress->phase.store(int(InstallPhase::Checking), std::memory_order_relaxed);
    if (matchesSha256(destinationPath, asset, cancel)) return {};
    if (detail::cancelled(cancel)) return {{}, true};

    const QUrl url = resolveDownloadUrl(asset, mirrorBaseUrl);
    if (!isAllowedDownloadUrl(url) || asset.size <= 0 || asset.size > 256LL * 1024 * 1024)
        return {qtTrId("OCR 模型下载清单或地址无效。")};

    if (!QDir().mkpath(QFileInfo(destinationPath).absolutePath()))
        return {qtTrId("无法创建 OCR 模型存储目录。")};

    QSaveFile output(destinationPath);
    if (!output.open(QIODevice::WriteOnly))
        return {qtTrId("无法写入 OCR 模型目录。")};

    if (progress) progress->phase.store(int(InstallPhase::Downloading), std::memory_order_relaxed);

    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    // Disallow redirects on loopback HTTP mirrors so they cannot redirect to external HTTP.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         url.scheme() == QLatin1String("http")
                             ? QNetworkRequest::ManualRedirectPolicy
                             : QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    auto* reply = manager.get(request);
    reply->setReadBufferSize(1024 * 1024);

    QCryptographicHash hash(QCryptographicHash::Sha256);
    QEventLoop loop;
    QTimer cancelPoll;
    QTimer deadline;
    cancelPoll.setInterval(50);
    deadline.setSingleShot(true);

    QString error;
    qint64 written = 0;
    auto drain = [&] {
        while (reply->bytesAvailable() > 0 && error.isEmpty()) {
            const QByteArray block = reply->read(256 * 1024);
            if (written + block.size() > asset.size) {
                error = qtTrId("OCR 模型下载大小与清单不符，已拒绝安装。");
                reply->abort();
                break;
            }
            if (output.write(block) != block.size()) {
                error = qtTrId("OCR 模型写入失败，请检查磁盘空间。");
                reply->abort();
                break;
            }
            hash.addData(block);
            written += block.size();
            if (progress) progress->done.store(baseBytes + written, std::memory_order_relaxed);
        }
    };

    QObject::connect(reply, &QIODevice::readyRead, &loop, drain);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&cancelPoll, &QTimer::timeout, &loop, [&] {
        if (detail::cancelled(cancel)) reply->abort();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop, [&] {
        error = qtTrId("OCR 模型下载超时，请稍后重试。");
        reply->abort();
    });
    cancelPoll.start();
    deadline.start(10 * 60 * 1000);
    loop.exec();
    drain();
    reply->deleteLater();

    if (detail::cancelled(cancel)) {
        output.cancelWriting();
        return {{}, true};
    }
    if (!error.isEmpty()) {
        output.cancelWriting();
        return {error};
    }
    if (reply->error() != QNetworkReply::NoError) {
        output.cancelWriting();
        switch (reply->error()) {
        case QNetworkReply::HostNotFoundError:
        case QNetworkReply::TemporaryNetworkFailureError:
        case QNetworkReply::NetworkSessionFailedError:
        case QNetworkReply::UnknownNetworkError:
            return {qtTrId("当前无网络连接，OCR 模型需要联网下载一次。"), false, Failure::Offline};
        default:
            return {qtTrId("OCR 模型下载失败：%1").arg(reply->errorString()), false, Failure::Other};
        }
    }

    if (progress) progress->phase.store(int(InstallPhase::Verifying), std::memory_order_relaxed);
    if (written != asset.size || QString::fromLatin1(hash.result().toHex()) != asset.sha256) {
        output.cancelWriting();
        return {qtTrId("OCR 模型 SHA-256 校验失败，已拒绝启用。")};
    }
    if (!output.commit())
        return {qtTrId("OCR 模型原子写入失败。")};
    return {};
}

QString effectiveLanguageTag(const QString& requested) {
    const QString t = requested.trimmed();
    if (t.isEmpty() || t.startsWith(QLatin1String("zh"), Qt::CaseInsensitive))
        return QStringLiteral("zh-Hans");
    if (t.startsWith(QLatin1String("en"), Qt::CaseInsensitive))
        return QStringLiteral("en");
    return t;
}

}  // namespace

QVector<OcrModelPackage> ocrModelPackages() {
    static const QVector<OcrModelPackage> kPackages = [] {
        const QString rev = QString::fromLatin1(kRapidOcrRevision);
        const Asset detAsset{
            QStringLiteral("ch_PP-OCRv4_det_infer.onnx"),
            QStringLiteral("https://huggingface.co/SWHL/RapidOCR/resolve/%1/PP-OCRv4/ch_PP-OCRv4_det_infer.onnx").arg(rev),
            QStringLiteral("d2a7720d45a54257208b1e13e36a8479894cb74155a5efe29462512d42f49da9"),
            4745517,
            {},
        };

        OcrModelPackage zhPkg;
        zhPkg.languageTag = QStringLiteral("zh-Hans");
        zhPkg.displayName = qtTrId("简体中文 / 中英混合");
        zhPkg.modelName = QStringLiteral("PaddleOCR PP-OCRv4 Mobile (RapidOCR ONNX)");
        zhPkg.sourceUrl = QStringLiteral("https://huggingface.co/SWHL/RapidOCR");
        zhPkg.license = QStringLiteral("Apache-2.0");
        zhPkg.licenseUrl = QStringLiteral("https://www.apache.org/licenses/LICENSE-2.0");
        zhPkg.detAsset = detAsset;
        zhPkg.recAsset = {
            QStringLiteral("ch_PP-OCRv4_rec_infer.onnx"),
            QStringLiteral("https://huggingface.co/SWHL/RapidOCR/resolve/%1/PP-OCRv4/ch_PP-OCRv4_rec_infer.onnx").arg(rev),
            QStringLiteral("48fc40f24f6d2a207a2b1091d3437eb3cc3eb6b676dc3ef9c37384005483683b"),
            10857958,
            {},
        };

        OcrModelPackage enPkg;
        enPkg.languageTag = QStringLiteral("en");
        enPkg.displayName = QStringLiteral("English");
        enPkg.modelName = QStringLiteral("PaddleOCR PP-OCRv3 English (RapidOCR ONNX)");
        enPkg.sourceUrl = QStringLiteral("https://huggingface.co/SWHL/RapidOCR");
        enPkg.license = QStringLiteral("Apache-2.0");
        enPkg.licenseUrl = QStringLiteral("https://www.apache.org/licenses/LICENSE-2.0");
        enPkg.detAsset = detAsset;
        enPkg.recAsset = {
            QStringLiteral("en_PP-OCRv3_rec_infer.onnx"),
            QStringLiteral("https://huggingface.co/SWHL/RapidOCR/resolve/%1/PP-OCRv3/en_PP-OCRv3_rec_infer.onnx").arg(rev),
            QStringLiteral("ef7abd8bd3629ae57ea2c28b425c1bd258a871b93fd2fe7c433946ade9b5d9ea"),
            8967018,
            {},
        };

        return QVector<OcrModelPackage>{zhPkg, enPkg};
    }();
    return kPackages;
}

std::optional<OcrModelPackage> ocrModelPackage(const QString& languageTag) {
    const QString tag = effectiveLanguageTag(languageTag);
    for (const auto& pkg : ocrModelPackages()) {
        if (pkg.languageTag.compare(tag, Qt::CaseInsensitive) == 0) return pkg;
    }
    return std::nullopt;
}

QString ocrDetModelPath(const QString& languageTag, const QString& root) {
    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return {};
    return rootPath(root) + QStringLiteral("/ocr-ppocrv4/") + pkg->detAsset.fileName;
}

QString ocrRecModelPath(const QString& languageTag, const QString& root) {
    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return {};
    return rootPath(root) + QStringLiteral("/ocr-ppocrv4/") + pkg->recAsset.fileName;
}

qint64 pendingOcrDownloadBytes(const QString& languageTag, const QString& root) {
    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return 0;
    qint64 bytes = 0;
    if (!hasExactSize(ocrDetModelPath(pkg->languageTag, root), pkg->detAsset))
        bytes += pkg->detAsset.size;
    if (!hasExactSize(ocrRecModelPath(pkg->languageTag, root), pkg->recAsset))
        bytes += pkg->recAsset.size;
    for (const auto& asset : runtimeSpec().files) {
        if (!hasExactSize(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset)) {
            bytes += runtimeSpec().archive.size;
            break;
        }
    }
    return bytes;
}

QString ocrDownloadDescription(const QString& languageTag) {
    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return {};
    const qint64 modelMb = (pkg->detAsset.size + pkg->recAsset.size + 999999) / 1000000;
    return qtTrId("模型来源：%1（%2 许可），检测+识别约 %3 MB，按需下载并经 SHA-256 校验后在隔离进程中离线运行。")
        .arg(pkg->modelName, pkg->license)
        .arg(modelMb);
}

Status ocrModelStatus(const QString& languageTag, const QString& root) {
    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return {false, qtTrId("不支持的本地 OCR 语言包：%1").arg(languageTag)};
    if (!QFileInfo::exists(platform::workerExecutablePath()))
        return {false, qtTrId("本地推理程序 JanusAiWorker.exe 缺失，请重新安装 JanusPic。")};
    if (!hasExactSize(ocrDetModelPath(pkg->languageTag, root), pkg->detAsset)
        || !hasExactSize(ocrRecModelPath(pkg->languageTag, root), pkg->recAsset)) {
        return {false, qtTrId("本地 OCR 模型尚未下载，或文件不完整。")};
    }
    for (const auto& asset : runtimeSpec().files) {
        if (!hasExactSize(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset))
            return {false, qtTrId("共享 ONNX 运行库尚未安装，或文件不完整。")};
    }
    return {true, qtTrId("本地 OCR 模型已就绪（%1 · %2），数据不离开本机。").arg(pkg->modelName, pkg->license)};
}

Result verifyOcrModel(const QString& languageTag,
                      const std::atomic_bool* cancel,
                      const QString& root) {
    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return {qtTrId("不支持的本地 OCR 语言包：%1").arg(languageTag)};
    if (!matchesSha256(ocrDetModelPath(pkg->languageTag, root), pkg->detAsset, cancel))
        return detail::cancelled(cancel)
            ? Result{{}, true}
            : Result{qtTrId("OCR 文字检测模型缺失或 SHA-256 校验失败，请重新下载。")};
    if (!matchesSha256(ocrRecModelPath(pkg->languageTag, root), pkg->recAsset, cancel))
        return detail::cancelled(cancel)
            ? Result{{}, true}
            : Result{qtTrId("OCR 文字识别模型缺失或 SHA-256 校验失败，请重新下载。")};
    for (const auto& asset : runtimeSpec().files) {
        if (!matchesSha256(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset, cancel))
            return detail::cancelled(cancel)
                ? Result{{}, true}
                : Result{qtTrId("共享 ONNX 运行库校验失败，请重新安装模型。")};
    }
    return {};
}

Result installOcrModel(const QString& languageTag,
                       const std::atomic_bool* cancel,
                       const QString& root,
                       InstallProgress* progress,
                       const QString& mirrorBaseUrl) {
    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return {qtTrId("不支持的本地 OCR 语言包：%1").arg(languageTag)};
    if (detail::cancelled(cancel)) return {{}, true};

    const QString storeRoot = rootPath(root);
    if (!QDir().mkpath(storeRoot)) return {qtTrId("无法创建模型目录。")};

    const qint64 totalPending = pendingOcrDownloadBytes(pkg->languageTag, root);
    if (progress) {
        progress->done.store(0, std::memory_order_relaxed);
        progress->total.store(totalPending, std::memory_order_relaxed);
    }

    // Ensure shared ONNX Runtime is installed (unless already present on disk).
    bool runtimeMissing = false;
    for (const auto& asset : runtimeSpec().files) {
        if (!hasExactSize(runtimeDirectory(root) + QLatin1Char('/') + asset.fileName, asset)) {
            runtimeMissing = true;
            break;
        }
    }
    if (runtimeMissing) {
        const Result rtRes = installRuntime(cancel, root, progress);
        if (!rtRes.succeeded()) return rtRes;
        // installRuntime overwrites progress->total with archive.size; restore overall total.
        if (progress) {
            progress->total.store(totalPending, std::memory_order_relaxed);
            progress->done.store(runtimeSpec().archive.size, std::memory_order_relaxed);
        }
    }

    QLockFile lock(storeRoot + QStringLiteral("/ocr-install.lock"));
    lock.setStaleLockTime(0);
    while (!lock.tryLock(0)) {
        if (detail::cancelled(cancel)) return {{}, true};
        if (lock.error() != QLockFile::LockFailedError) return {qtTrId("无法锁定 OCR 模型目录。")};
        QThread::msleep(50);
    }

    qint64 base = runtimeMissing ? runtimeSpec().archive.size : 0;
    const Result detRes = downloadVerifiedAsset(
        pkg->detAsset, ocrDetModelPath(pkg->languageTag, root), cancel, progress, base, mirrorBaseUrl);
    if (!detRes.succeeded()) return detRes;
    base += pkg->detAsset.size;

    const Result recRes = downloadVerifiedAsset(
        pkg->recAsset, ocrRecModelPath(pkg->languageTag, root), cancel, progress, base, mirrorBaseUrl);
    if (!recRes.succeeded()) return recRes;

    return verifyOcrModel(pkg->languageTag, cancel, root);
}

bool removeOcrModel(const QString& languageTag, const QString& root) {
    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return false;
    const QString storeRoot = rootPath(root);
    QLockFile lock(storeRoot + QStringLiteral("/ocr-install.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(5000)) return false;
    bool ok = true;
    const QString recPath = ocrRecModelPath(pkg->languageTag, root);
    if (QFileInfo::exists(recPath)) ok = QFile::remove(recPath) && ok;
    // Remove shared detection model only if no other OCR rec model remains installed.
    bool anyRecLeft = false;
    for (const auto& other : ocrModelPackages()) {
        if (QFileInfo::exists(ocrRecModelPath(other.languageTag, root))) {
            anyRecLeft = true;
            break;
        }
    }
    if (!anyRecLeft) {
        const QString detPath = ocrDetModelPath(pkg->languageTag, root);
        if (QFileInfo::exists(detPath)) ok = QFile::remove(detPath) && ok;
    }
    return ok;
}

OcrInferenceResult parseOcrWorkerOutput(const QByteArray& jsonBytes, const QSize& imageSize) {
    OcrInferenceResult out;
    if (jsonBytes.isEmpty() || jsonBytes.size() > kMaxOcrOutputBytes) {
        out.error = qtTrId("本地 OCR 推理输出为空或超出限制。");
        return out;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        out.error = qtTrId("本地 OCR 推理输出 JSON 格式无效。");
        return out;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("protocol")).toInt() != 4 || !root.value(QStringLiteral("lines")).isArray()) {
        out.error = qtTrId("本地 OCR 推理输出协议不匹配。");
        return out;
    }

    const QJsonArray arr = root.value(QStringLiteral("lines")).toArray();
    QStringList joinedLines;
    for (const QJsonValue& val : arr) {
        if (!val.isObject()) {
            out.error = qtTrId("本地 OCR 推理输出行格式无效。");
            return out;
        }
        const QJsonObject obj = val.toObject();
        const QString text = obj.value(QStringLiteral("text")).toString();
        const double x = obj.value(QStringLiteral("x")).toDouble(0.0);
        const double y = obj.value(QStringLiteral("y")).toDouble(0.0);
        const double w = obj.value(QStringLiteral("w")).toDouble(0.0);
        const double h = obj.value(QStringLiteral("h")).toDouble(0.0);
        const double score = obj.value(QStringLiteral("score")).toDouble(1.0);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h)
            || !std::isfinite(score) || w < 0.0 || h < 0.0) {
            out.error = qtTrId("本地 OCR 推理输出坐标无效。");
            return out;
        }
        if (text.trimmed().isEmpty()) continue;

        QRectF box(x, y, w, h);
        if (imageSize.isValid()) {
            const QRectF imgRect(0.0, 0.0, double(imageSize.width()), double(imageSize.height()));
            box = box.intersected(imgRect);
        }
        OcrDetectedLine line;
        line.text = text;
        line.bounds = box;
        line.score = std::clamp(score, 0.0, 1.0);
        out.lines.push_back(line);
        joinedLines.push_back(text);
    }
    out.text = joinedLines.join(QLatin1Char('\n'));
    return out;
}

OcrInferenceResult recognizeWithLocalModel(const QImage& source,
                                           const QString& languageTag,
                                           const std::atomic_bool* cancel,
                                           const QString& root,
                                           int timeoutMs) {
    janus::base::PerfScope trace("ai.ocr", janus::base::perfNewContext(), source.sizeInBytes());
    trace.outcome("failed");

    OcrInferenceResult res;
    auto fail = [&](const QString& msg) { res.error = msg; return res; };
    auto abort = [&] { trace.outcome("cancelled"); res.cancelled = true; return res; };

    if (detail::cancelled(cancel)) return abort();
    if (source.isNull() || source.width() <= 0 || source.height() <= 0)
        return fail(qtTrId("没有可识别的图片。"));
    if (source.width() > kMaxOcrSide || source.height() > kMaxOcrSide
        || qint64(source.width()) * source.height() > kMaxOcrInputPixels)
        return fail(qtTrId("图片尺寸超出本地 OCR 处理限制。"));
    if (detail::isMainThread())
        return fail(qtTrId("本地 OCR 推理必须在后台线程执行。"));

    const auto pkg = ocrModelPackage(languageTag);
    if (!pkg) return fail(qtTrId("不支持的本地 OCR 语言包：%1").arg(languageTag));

    const QString storeRoot = rootPath(root);
    if (!QDir().mkpath(storeRoot)) return fail(qtTrId("无法创建模型目录。"));

    QElapsedTimer deadline;
    deadline.start();
    const int effectiveTimeout = std::clamp(timeoutMs, 1000, 300000);

    QLockFile inferLock(storeRoot + QStringLiteral("/inference.lock"));
    inferLock.setStaleLockTime(0);
    while (!inferLock.tryLock(0)) {
        if (detail::cancelled(cancel)) return abort();
        if (inferLock.error() != QLockFile::LockFailedError)
            return fail(qtTrId("无法锁定模型推理目录。"));
        if (deadline.elapsed() > effectiveTimeout)
            return fail(qtTrId("等待本地 OCR 推理超时。"));
        QThread::msleep(50);
    }

    const Result verified = verifyOcrModel(pkg->languageTag, cancel, root);
    if (!verified.succeeded()) {
        static_cast<Result&>(res) = verified;
        detail::setTraceOutcome(trace, res);
        return res;
    }

    QTemporaryDir tempDir(QDir::tempPath() + QStringLiteral("/janus-ocr-XXXXXX"));
    if (!tempDir.isValid()) return fail(qtTrId("无法创建本地 OCR 临时目录。"));

    const QString inputPath = tempDir.filePath(QStringLiteral("input.png"));
    const QString outputPath = tempDir.filePath(QStringLiteral("ocr-output.json"));
    const QImage rgb = source.convertToFormat(QImage::Format_RGB888);
    if (rgb.isNull() || !detail::saveInputPng(rgb, inputPath))
        return fail(qtTrId("无法准备本地 OCR 输入图片。"));

    const QString detPath = ocrDetModelPath(pkg->languageTag, root);
    const QString recPath = ocrRecModelPath(pkg->languageTag, root);

    QJsonObject request{
        {QStringLiteral("protocol"), 4},
        {QStringLiteral("operation"), QStringLiteral("ocr")},
        {QStringLiteral("modelId"), QStringLiteral("ppocr-v4-") + pkg->languageTag},
        {QStringLiteral("modelPath"), detPath},
        {QStringLiteral("modelSha256"), pkg->detAsset.sha256},
        {QStringLiteral("recModelPath"), recPath},
        {QStringLiteral("recModelSha256"), pkg->recAsset.sha256},
        {QStringLiteral("runtimePath"), runtimePath(root)},
        {QStringLiteral("runtimeSha256"), hashOf(runtimeSpec(), platform::sharedLibraryFileName(QStringLiteral("onnxruntime")))},
        {QStringLiteral("inputPath"), inputPath},
        {QStringLiteral("outputPath"), outputPath},
        {QStringLiteral("threads"), qBound(1, janus::base::nestedWorkerLimit(), 4)},
    };

    const detail::WorkerRunOptions options{
        ModelId::PortraitMatting,   // 4 GiB job limit
        detail::WorkerProtocol::Ocr,
        effectiveTimeout,
        qtTrId("本地 OCR 模型推理超时，已终止后台进程。"),
        &deadline,
        0,
        {},
    };

    static_cast<Result&>(res) = detail::runWorker(request, tempDir.path(), options, cancel);
    if (!res.succeeded()) {
        detail::setTraceOutcome(trace, res);
        return res;
    }

    QFile outFile(outputPath);
    if (!outFile.open(QIODevice::ReadOnly) || outFile.size() > kMaxOcrOutputBytes)
        return fail(qtTrId("无法读取本地 OCR 推理结果。"));

    res = parseOcrWorkerOutput(outFile.readAll(), source.size());
    detail::setTraceOutcome(trace, res);
    return res;
}

}  // namespace janus::ai
