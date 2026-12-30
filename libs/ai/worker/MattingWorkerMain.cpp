#include <onnxruntime_c_api.h>
#include "janus/base/PerfTrace.h"
#include "../src/PerfImageIo.h"
#include "HalfLanczos.h"
#include "InpaintSessionProfile.h"
#include "OcrPostprocess.h"
#include "OrtOptimizerObserver.h"
#include "WorkerStartupProbe.h"
#ifdef JANUS_AI_DELAY_QTGUI_DLL
#include "WorkerQtGuiStartup.h"
#endif

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QLockFile>
#include <QSaveFile>
#include <QScopeGuard>
#include <QRect>
#include <QSize>
#include <QStringList>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __APPLE__
#include <cerrno>
#include <sys/event.h>
#include <sys/time.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>
#endif

namespace {

constexpr qint64 kMaxRequestBytes = 16 * 1024;
constexpr qint64 kMaxInputBytes = 32LL * 1024 * 1024;
constexpr qint64 kMaxModelBytes = 384LL * 1024 * 1024;
constexpr qint64 kMaxRuntimeBytes = 160LL * 1024 * 1024;
constexpr int kMaxSide = 2048;
constexpr qint64 kMaxPixels = 4LL * 1024 * 1024;
constexpr qint64 kMaxUpscaleSourcePixels = 8LL * 1024 * 1024;
constexpr qint64 kMaxUpscalePixels = 32LL * 1024 * 1024;
constexpr int kMaxUpscaleSide = 32768;
constexpr int kTileCore = 256;

// Exceptions carry only stable codes. Runtime/codec diagnostics can contain
// private filesystem paths and must never be forwarded over this protocol.
class Failure final : public std::runtime_error {
public:
    explicit Failure(const char* code) : std::runtime_error(code) {}
};

void require(bool condition, const char* code) {
    if (!condition) throw Failure(code);
}

struct Request {
    int protocol = 1;
    int scale = 0;
    int bitDepth = 0;
    QString modelId;
    QString modelPath;
    QString recModelPath;
    QString runtimePath;
    QString modelSha256;
    QString recModelSha256;
    QString runtimeSha256;
    QString inputPath;
    QString maskPath;
    QString outputPath;
    int threads = 1;
    // B7-T3:provider == "dml" 时在 deviceId 号显卡上用 DirectML;DirectML.dll 也要校验哈希。
    QString provider = QStringLiteral("cpu");
    int deviceId = 0;
    QString providerLibraryPath;
    QString providerLibrarySha256;
    QString modelCacheDir;
    QString ortGraphCacheDir;
    QString jobDirectory;
};

bool hasDotSegment(const QString& rawPath) {
    QString normalized = rawPath;
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QStringList parts = normalized.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    return parts.contains(QStringLiteral("..")) || parts.contains(QStringLiteral("."));
}

bool hasNonRootSymlinkComponent(const QString& cleanAbsPath) {
    QString normalized = cleanAbsPath;
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const bool posixRoot = normalized.startsWith(QLatin1Char('/'));
    const QStringList parts = normalized.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return true;
    QString prefix = posixRoot ? QStringLiteral("/") : QString{};
    for (int i = 0; i < parts.size(); ++i) {
        if (i == 0 && !posixRoot) {
            prefix = parts[0];
            continue; // Windows drive letter "C:"
        }
        if (prefix == QStringLiteral("/"))
            prefix += parts[i];
        else
            prefix += QLatin1Char('/') + parts[i];
        // Allow macOS depth-1 system firmlinks/symlinks (/var, /tmp, /etc),
        // but reject any symlink at depth >= 2 (parent or leaf).
        if (posixRoot && i == 0) continue;
        const QFileInfo fi(prefix);
        if (fi.exists() && fi.isSymLink())
            return true;
    }
    return false;
}

QString resolveValidatedCacheDirectory(const QString& rawCacheDir,
                                       const QString& requiredNameToken,
                                       const QString& jobDirectory,
                                       const QString& modelPath,
                                       const QString& probePrefix) {
    if (rawCacheDir.isEmpty() || hasDotSegment(rawCacheDir))
        return {};
    const QString cleanDir = QDir::cleanPath(rawCacheDir);
    const QFileInfo leafInfo(cleanDir);
    if (!leafInfo.isAbsolute() || !leafInfo.fileName().contains(requiredNameToken))
        return {};
    if (hasNonRootSymlinkComponent(cleanDir))
        return {};
    if (leafInfo.exists() && (!leafInfo.isDir() || leafInfo.isSymLink()))
        return {};

    const QFileInfo parentInfo(leafInfo.dir().absolutePath());
    if (!parentInfo.exists() || !parentInfo.isDir() || parentInfo.isSymLink())
        return {};
    const QString canonParent = parentInfo.canonicalFilePath();
    if (canonParent.isEmpty())
        return {};

    const QString modelDir = QFileInfo(modelPath).dir().canonicalPath();
    const QString modelStoreDir = modelDir.isEmpty()
        ? QString{}
        : QFileInfo(modelDir).dir().canonicalPath();
    const bool underJobDir = !jobDirectory.isEmpty()
        && (canonParent == jobDirectory
            || canonParent.startsWith(jobDirectory + QLatin1Char('/')));
    const bool underModelStore = (!modelDir.isEmpty() && canonParent == modelDir)
        || (!modelStoreDir.isEmpty() && canonParent == modelStoreDir);
    if (!underJobDir && !underModelStore)
        return {};

    if (!QDir().mkpath(cleanDir))
        return {};
    const QFileInfo createdInfo(cleanDir);
    if (!createdInfo.exists() || !createdInfo.isDir() || createdInfo.isSymLink())
        return {};
    const QString canonDir = createdInfo.canonicalFilePath();
    if (canonDir.isEmpty()
        || canonDir != QDir(canonParent).filePath(leafInfo.fileName()))
        return {};

    const QString probePath = QDir(canonDir).filePath(
        QStringLiteral("%1-%2").arg(probePrefix).arg(QCoreApplication::applicationPid()));
    QFile probe(probePath);
    if (!probe.open(QIODevice::WriteOnly))
        return {};
    const bool wrote = (probe.write("1", 1) == 1) && probe.flush();
    probe.close();
    QFile::remove(probePath);
    return wrote ? canonDir : QString{};
}

// ORT 失败时的原文(DirectML 的 HRESULT 在里面),作为 detail 带回宿主,只用于诊断信息。
QByteArray g_ortDetail;

bool validHash(const QString& text) {
    if (text.size() != 64) return false;
    return std::all_of(text.begin(), text.end(), [](QChar ch) {
        const auto value = ch.unicode();
        return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f')
            || (value >= 'A' && value <= 'F');
    });
}

Request readRequest(const QString& path, int& responseProtocol) {
    require(QFileInfo(path).isAbsolute(), "invalid_request_path");
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "request_unavailable");
    require(file.size() > 0 && file.size() <= kMaxRequestBytes, "invalid_request_size");
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
    require(parseError.error == QJsonParseError::NoError && document.isObject(),
            "invalid_request");
    const auto object = document.object();
    Request request;
    const auto protocol = object.value(QStringLiteral("protocol"));
    require(protocol.isDouble() && (protocol.toDouble() == 1 || protocol.toDouble() == 2
                                    || protocol.toDouble() == 3 || protocol.toDouble() == 4),
            "unsupported_protocol");
    request.protocol = protocol.toInt();
    responseProtocol = request.protocol;
    request.modelId = object.value(QStringLiteral("modelId")).toString();
    if (request.protocol == 1) {
        require(request.modelId == QStringLiteral("modnet")
                || request.modelId == QStringLiteral("birefnet-lite"), "unsupported_model");
    } else if (request.protocol == 2) {
        require(object.value(QStringLiteral("operation")).toString()
                    == QStringLiteral("super-resolution"), "unsupported_operation");
        require(request.modelId == QStringLiteral("realesr-general-x4v3"), "unsupported_model");
        const auto scale = object.value(QStringLiteral("scale"));
        require(scale.isDouble() && (scale.toDouble() == 2 || scale.toDouble() == 4), "invalid_scale");
        request.scale = scale.toInt();
        const auto depth = object.value(QStringLiteral("bitDepth"));
        require(depth.isDouble() && (depth.toDouble() == 8 || depth.toDouble() == 16), "invalid_bit_depth");
        request.bitDepth = depth.toInt();
    } else if (request.protocol == 3) {
        require(object.value(QStringLiteral("operation")).toString() == QStringLiteral("inpaint"),
                "unsupported_operation");
        require(request.modelId == QStringLiteral("lama-fp32"), "unsupported_model");
        const auto depth = object.value(QStringLiteral("bitDepth"));
        require(depth.isDouble() && (depth.toDouble() == 8 || depth.toDouble() == 16), "invalid_bit_depth");
        request.bitDepth = depth.toInt();
        request.maskPath = object.value(QStringLiteral("maskPath")).toString();
    } else {
        require(object.value(QStringLiteral("operation")).toString() == QStringLiteral("ocr"),
                "unsupported_operation");
        require(request.modelId == QStringLiteral("ppocr-v4-zh-Hans")
                || request.modelId == QStringLiteral("ppocr-v4-en"), "unsupported_model");
        request.recModelPath = object.value(QStringLiteral("recModelPath")).toString();
        request.recModelSha256 = object.value(QStringLiteral("recModelSha256")).toString();
        require(validHash(request.recModelSha256), "invalid_asset_hash");
        require(!request.recModelPath.isEmpty()
                && !request.recModelPath.contains(QChar(u'\0'))
                && QFileInfo(request.recModelPath).isAbsolute(), "invalid_asset_path");
    }
    request.modelPath = object.value(QStringLiteral("modelPath")).toString();
    request.runtimePath = object.value(QStringLiteral("runtimePath")).toString();
    request.modelSha256 = object.value(QStringLiteral("modelSha256")).toString();
    request.runtimeSha256 = object.value(QStringLiteral("runtimeSha256")).toString();
    request.inputPath = object.value(QStringLiteral("inputPath")).toString();
    request.outputPath = object.value(QStringLiteral("outputPath")).toString();
    require(validHash(request.modelSha256) && validHash(request.runtimeSha256),
            "invalid_asset_hash");
    for (const auto& value : {request.modelPath, request.runtimePath,
                              request.inputPath, request.outputPath}) {
        require(!value.isEmpty() && !value.contains(QChar(u'\0'))
                && QFileInfo(value).isAbsolute(), "invalid_asset_path");
    }
    // Image IPC is confined to the request's per-job directory. Model/runtime
    // assets are allowed to live in the parent's separately verified store.
    const QString jobDirectory = QFileInfo(path).dir().canonicalPath();
    request.jobDirectory = jobDirectory;
    require(!jobDirectory.isEmpty()
            && QFileInfo(request.inputPath).dir().canonicalPath() == jobDirectory
            && QFileInfo(request.outputPath).dir().canonicalPath() == jobDirectory
            && QDir::cleanPath(request.inputPath) != QDir::cleanPath(request.outputPath),
            "invalid_image_path");
    if (request.protocol == 3) {
        require(!request.maskPath.isEmpty() && !request.maskPath.contains(QChar(u'\0'))
                && QFileInfo(request.maskPath).isAbsolute(), "invalid_mask_path");
        require(QFileInfo(request.maskPath).dir().canonicalPath() == jobDirectory
                && QDir::cleanPath(request.maskPath) != QDir::cleanPath(request.inputPath)
                && QDir::cleanPath(request.maskPath) != QDir::cleanPath(request.outputPath), "invalid_mask_path");
    }
    const auto threadValue = object.value(QStringLiteral("threads"));
    require(threadValue.isDouble() && std::isfinite(threadValue.toDouble())
            && threadValue.toDouble() == std::floor(threadValue.toDouble()),
            "invalid_thread_count");
    request.threads = static_cast<int>(std::clamp(threadValue.toDouble(), 1.0, 4.0));
    const QString provider = object.value(QStringLiteral("provider")).toString(QStringLiteral("cpu"));
    const bool knownProvider = provider == QStringLiteral("cpu") || provider == QStringLiteral("dml")
        || provider == QStringLiteral("coreml") || provider == QStringLiteral("cuda")
        || provider == QStringLiteral("openvino") || provider == QStringLiteral("nnrt");
    require(knownProvider, "invalid_provider");
    require(request.protocol != 4 || provider == QStringLiteral("cpu"), "invalid_provider");
    request.provider = provider;
    if (provider != QStringLiteral("cpu")) {
        const auto device = object.value(QStringLiteral("deviceId"));
        if (!device.isUndefined()) {
            require(device.isDouble() && device.toDouble() >= 0 && device.toDouble() < 64
                    && device.toDouble() == std::floor(device.toDouble()), "invalid_device");
            request.deviceId = device.toInt();
        }
        request.providerLibraryPath = object.value(QStringLiteral("providerLibraryPath")).toString();
        request.providerLibrarySha256 = object.value(QStringLiteral("providerLibrarySha256")).toString();
        if (provider == QStringLiteral("dml") || !request.providerLibraryPath.isEmpty()) {
            require(validHash(request.providerLibrarySha256) && !request.providerLibraryPath.contains(QChar(u'\0'))
                    && QFileInfo(request.providerLibraryPath).isAbsolute()
                    && QFileInfo(request.providerLibraryPath).dir() == QFileInfo(request.runtimePath).dir(),
                    "invalid_asset_path");
        }
    }
    const auto cacheDirValue = object.value(QStringLiteral("modelCacheDir"));
    if (!cacheDirValue.isUndefined()) {
        require(provider == QStringLiteral("coreml") && cacheDirValue.isString(), "invalid_cache_path");
        request.modelCacheDir = cacheDirValue.toString();
        if (!request.modelCacheDir.isEmpty()) {
            require(!request.modelCacheDir.contains(QChar(u'\0'))
                    && QFileInfo(request.modelCacheDir).isAbsolute()
                    && !hasDotSegment(request.modelCacheDir),
                    "invalid_cache_path");
        }
    }
    const auto ortCacheValue = object.value(QStringLiteral("ortGraphCacheDir"));
    if (!ortCacheValue.isUndefined()) {
        require(ortCacheValue.isString(), "invalid_cache_path");
        request.ortGraphCacheDir = ortCacheValue.toString();
        if (!request.ortGraphCacheDir.isEmpty()) {
            require(!request.ortGraphCacheDir.contains(QChar(u'\0'))
                    && QFileInfo(request.ortGraphCacheDir).isAbsolute()
                    && !hasDotSegment(request.ortGraphCacheDir),
                    "invalid_cache_path");
        }
    }
    return request;
}

void verifyAsset(const QString& path, const QString& digest, qint64 limit) {
    janus::base::PerfScope trace("ai.asset_stream_verify");
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "asset_unavailable");
    require(file.size() > 0 && file.size() <= limit, "invalid_asset_size");
    janus::base::perfCounter("ai.asset_read_bytes", file.size());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    require(hash.addData(&file), "asset_read_failed");
    require(hash.result().toHex() == digest.toLatin1().toLower(), "asset_hash_mismatch");
}

QByteArray readVerifiedBytes(const QString& path, const QString& expectedSha256, qint64 maxBytes) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "asset_unavailable");
    const qint64 expectedBytes = file.size();
    require(expectedBytes > 0 && expectedBytes <= maxBytes, "invalid_asset_size");
    QByteArray bytes;
    {
        janus::base::PerfScope stage("ai.model_read", {}, expectedBytes);
        stage.outcome("failed");
        bytes = file.read(expectedBytes);
        require(bytes.size() == expectedBytes && file.size() == expectedBytes
                && file.error() == QFileDevice::NoError, "asset_read_failed");
        janus::base::perfCounter("ai.asset_read_bytes", bytes.size());
        stage.outcome("ok");
    }
    {
        janus::base::PerfScope stage("ai.model_buffer_verify", {}, bytes.size());
        stage.outcome("failed");
        require(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()
                == expectedSha256.toLatin1().toLower(), "asset_hash_mismatch");
        stage.outcome("ok");
    }
    return bytes;
}

QByteArray readVerifiedModel(const Request& request) {
    return readVerifiedBytes(request.modelPath, request.modelSha256, kMaxModelBytes);
}

QImage readOcrInput(const QString& path) {
    janus::ai::detail::PerfImageFile file(path);
    require(file.open(QIODevice::ReadOnly), "input_unavailable");
    require(file.size() > 0 && file.size() <= 64LL * 1024 * 1024, "invalid_input_size");
    QImageReader reader(&file, "png");
    reader.setDecideFormatFromContent(false);
    reader.setAutoTransform(false);
    const QSize size = reader.size();
    require(size.width() > 0 && size.height() > 0
            && size.width() <= 8192 && size.height() <= 8192
            && qint64(size.width()) * size.height() <= 16LL * 1024 * 1024,
            "input_dimensions_exceeded");
    QImage input = reader.read();
    require(!input.isNull() && input.size() == size, "input_decode_failed");
    input = input.convertToFormat(QImage::Format_RGB888);
    require(!input.isNull(), "allocation_failed");
    return input;
}

QImage readInput(const QString& path) {
    janus::base::PerfScope trace("ai.input_png_read_decode");
    janus::ai::detail::PerfImageFile file(path);
    require(file.open(QIODevice::ReadOnly), "input_unavailable");
    require(file.size() > 0 && file.size() <= kMaxInputBytes, "invalid_input_size");
    // Explicit PNG avoids extension-based selection of arbitrary image codecs.
    QImageReader reader(&file, "png");
    reader.setDecideFormatFromContent(false);
    reader.setAutoTransform(false);
    const QSize size = reader.size();
    require(size.width() > 0 && size.height() > 0
            && size.width() <= kMaxSide && size.height() <= kMaxSide
            && qint64(size.width()) * size.height() <= kMaxPixels,
            "input_dimensions_exceeded");
    QImage input = reader.read();
    require(!input.isNull() && input.size() == size, "input_decode_failed");
    input = input.convertToFormat(QImage::Format_RGB888);
    require(!input.isNull(), "allocation_failed");
    return input;
}

QImage readRgbaInput(const Request& request) {
    janus::base::PerfScope trace("ai.input_png_read_decode");
    janus::ai::detail::PerfImageFile file(request.inputPath);
    require(file.open(QIODevice::ReadOnly), "input_unavailable");
    const qint64 maxBytes = (request.protocol == 3 ? 8LL : 128LL) * 1024 * 1024;
    require(file.size() > 0 && file.size() <= maxBytes, "invalid_input_size");
    // Validate the PNG bit depth before decoding: never silently quantize a
    // purported 16-bit input through an 8-bit QImage conversion.
    const QByteArray header = file.peek(29);
    require(header.size() == 29 && header.left(8) == QByteArray::fromHex("89504e470d0a1a0a")
            && header.mid(12, 4) == "IHDR"
            && static_cast<unsigned char>(header[24]) == request.bitDepth
            && static_cast<unsigned char>(header[25]) == 6, "invalid_input_format");
    QImageReader reader(&file, "png");
    reader.setDecideFormatFromContent(false);
    reader.setAutoTransform(false);
    const QSize size = reader.size();
    const qint64 width = size.width();
    const qint64 height = size.height();
    if (request.protocol == 3) require(size == QSize(512, 512), "input_dimensions_exceeded");
    else {
        require(width > 0 && height > 0 && width <= kMaxUpscaleSide && height <= kMaxUpscaleSide
                && width * height <= kMaxUpscaleSourcePixels
                && width * request.scale <= kMaxUpscaleSide
                && height * request.scale <= kMaxUpscaleSide
                && width * height * request.scale * request.scale <= kMaxUpscalePixels,
                "input_dimensions_exceeded");
    }
    QImage input = reader.read();
    require(!input.isNull() && input.size() == size, "input_decode_failed");
    const auto format = request.bitDepth == 16 ? QImage::Format_RGBA64 : QImage::Format_ARGB32;
    require(request.bitDepth != 16 || input.depth() == 64, "invalid_input_format");
    input = input.convertToFormat(format);
    require(!input.isNull(), "allocation_failed");
    return input;
}

QImage readInpaintingMask(const Request& request) {
    janus::base::PerfScope trace("ai.mask_png_read_decode");
    janus::ai::detail::PerfImageFile file(request.maskPath);
    require(file.open(QIODevice::ReadOnly), "mask_unavailable");
    require(file.size() > 0 && file.size() <= 1024 * 1024, "invalid_mask_size");
    const QByteArray header = file.peek(29);
    require(header.size() == 29 && header.left(8) == QByteArray::fromHex("89504e470d0a1a0a")
            && header.mid(12, 4) == "IHDR" && static_cast<unsigned char>(header[24]) == 8
            && static_cast<unsigned char>(header[25]) == 0, "invalid_mask_format");
    QImageReader reader(&file, "png");
    reader.setDecideFormatFromContent(false);
    reader.setAutoTransform(false);
    require(reader.size() == QSize(512, 512), "invalid_mask_dimensions");
    QImage mask = reader.read();
    require(!mask.isNull() && mask.size() == QSize(512, 512), "mask_decode_failed");
    mask = mask.convertToFormat(QImage::Format_Grayscale8);
    require(!mask.isNull(), "allocation_failed");
    bool known = false, hole = false;
    for (int y = 0; y < mask.height(); ++y) {
        const auto* row = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            require(row[x] == 0 || row[x] == 255, "invalid_mask_values");
            known |= row[x] == 0;
            hole |= row[x] == 255;
        }
    }
    require(known && hole, "invalid_mask_values");
    return mask;
}

class Runtime final {
public:
    explicit Runtime(const QString& path) : library(path) {
        janus::base::PerfScope trace("ai.ort_load");
        require(library.load(), "runtime_load_failed");
        const auto getApi = reinterpret_cast<decltype(&OrtGetApiBase)>(
            library.resolve("OrtGetApiBase"));
        require(getApi != nullptr, "runtime_api_unavailable");
        const auto* apiBase = getApi();
        require(apiBase != nullptr, "runtime_api_unavailable");
        // 显卡包(Windows ML)带的 ORT 可能比编译用的头文件旧:往下协商到它支持的版本。
        // 这里用到的函数在 API 17 都已存在。
        for (version = ORT_API_VERSION; version >= 17 && !api; --version) api = apiBase->GetApi(version);
        ++version;
        require(api != nullptr, "runtime_api_incompatible");
    }

    void checked(OrtStatus* status, const char* code) const {
        if (!status) return;
        const QByteArray message(api->GetErrorMessage(status));
        g_ortDetail = message.left(400);
        const QByteArray normalized = message.toLower();
        const bool allocationFailure = normalized.contains("bad_alloc")
            || (normalized.contains("allocat") && normalized.contains("memory"));
        api->ReleaseStatus(status);
        throw Failure(allocationFailure ? "memory_limit_exceeded" : code);
    }

    // Declared first so it outlives all API users owned by this scope.
    QLibrary library;
    const OrtApi* api = nullptr;
    uint32_t version = 0;
};

// DirectML 执行器的 C 接口(dml_provider_factory.h 里 OrtDmlApi 的第一项);只用按显卡序号追加这一个。
struct OrtDmlApiPrefix {
    OrtStatusPtr(ORT_API_CALL* appendDml)(OrtSessionOptions* options, int deviceId) NO_EXCEPTION;
};

template <class T> struct OrtDeleter {
    void (ORT_API_CALL *release)(T*) = nullptr;
    void operator()(T* pointer) const { if (pointer) release(pointer); }
};
template <class T> using OrtOwner = std::unique_ptr<T, OrtDeleter<T>>;

template <class T> OrtOwner<T> own(T* pointer, void (ORT_API_CALL *release)(T*)) {
    return OrtOwner<T>(pointer, OrtDeleter<T>{release});
}

std::array<int64_t, 4> tensorShape(const Runtime& runtime,
                                  const OrtTensorTypeAndShapeInfo* info) {
    ONNXTensorElementDataType type = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
    runtime.checked(runtime.api->GetTensorElementType(info, &type), "invalid_tensor_type");
    require(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, "invalid_tensor_type");
    size_t count = 0;
    runtime.checked(runtime.api->GetDimensionsCount(info, &count), "invalid_tensor_shape");
    require(count == 4, "invalid_tensor_shape");
    std::array<int64_t, 4> shape{};
    runtime.checked(runtime.api->GetDimensions(info, shape.data(), shape.size()),
                    "invalid_tensor_shape");
    return shape;
}

QSize modelSize(const Request& request, const QImage& input,
                const std::array<int64_t, 4>& shape) {
    require((shape[0] == 1 || shape[0] == -1) && shape[1] == 3,
            "invalid_model_input");
    int width = 1024;
    int height = 1024;
    if (request.modelId == QStringLiteral("modnet")) {
        width = input.width();
        height = input.height();
        // The official MODNet image preprocessing chooses a 512 reference
        // short side when both dimensions lie on the same side of it.
        if ((width < 512 && height < 512) || (width >= 512 && height >= 512)) {
            if (width >= height) {
                width = static_cast<int>(double(width) / height * 512);
                height = 512;
            } else {
                height = static_cast<int>(double(height) / width * 512);
                width = 512;
            }
        }
        if (std::max(width, height) > kMaxSide) {
            const double scale = double(kMaxSide) / std::max(width, height);
            width = static_cast<int>(width * scale);
            height = static_cast<int>(height * scale);
        }
        width = std::max(32, width / 32 * 32);
        height = std::max(32, height / 32 * 32);
    }
    // Some audited exports use fixed dimensions; honor their declared size.
    // Dynamic dimensions use the model's documented preprocessing contract.
    if (shape[2] > 0) height = static_cast<int>(shape[2]);
    if (shape[3] > 0) width = static_cast<int>(shape[3]);
    require(shape[2] >= -1 && shape[3] >= -1 && shape[2] != 0 && shape[3] != 0
            && shape[2] <= kMaxSide && shape[3] <= kMaxSide
            && width > 0 && height > 0 && width <= kMaxSide && height <= kMaxSide
            && qint64(width) * height <= kMaxPixels, "invalid_model_dimensions");
    if (request.modelId == QStringLiteral("birefnet-lite")) {
        require(width == 1024 && height == 1024, "invalid_model_dimensions");
    } else {
        require(width % 32 == 0 && height % 32 == 0, "invalid_model_dimensions");
    }
    return {width, height};
}

class Session final {
public:
    Session(const Request& request, QByteArray model) : runtime(request.runtimePath) {
        janus::base::PerfScope trace("ai.session_initialize");
        const auto* api = runtime.api;
        OrtEnv* rawEnvironment = nullptr;
        runtime.checked(api->CreateEnv(ORT_LOGGING_LEVEL_FATAL, "JanusAiWorker",
                                       &rawEnvironment), "runtime_initialization_failed");
        environment = own(rawEnvironment, api->ReleaseEnv);
        runtime.checked(api->DisableTelemetryEvents(environment.get()), "runtime_configuration_failed");
        const bool inpaintDiagnostics = request.protocol == 3 && janus::base::perfEnabled();
        const auto profile = janus::ai::detail::selectInpaintSessionProfile(
            request.protocol, inpaintDiagnostics,
            inpaintDiagnostics ? qgetenv(janus::ai::detail::kInpaintSessionProfileEnvironment) : QByteArray{});
        if (!profile.valid()) {
            janus::base::PerfScope invalidProfile("ai.inpaint.session_configuration");
            invalidProfile.outcome("invalid_profile");
            janus::base::perfCounter("ai.inpaint.session_profile_invalid", 1);
            throw Failure("runtime_configuration_failed");
        }
        if (inpaintDiagnostics) {
            janus::base::perfCounter("ai.inpaint.session_profile", static_cast<int>(profile.profile));
            janus::base::perfCounter("ai.inpaint.graph_optimization_level", static_cast<int>(profile.graphLevel));
            janus::base::perfCounter("ai.inpaint.prepacking_enabled", !profile.disablePrepacking);
            // Requested options; effective mode additionally requires the
            // diagnostic observer's no-fallback evidence from ORT itself.
            janus::base::perfCounter("ai.inpaint.execution_mode", static_cast<int>(profile.executionMode));
            janus::base::perfCounter("ai.inpaint.inter_op_threads", profile.interOpThreads);
        }

        const QString canonCoreMlCacheDir = (request.provider == QStringLiteral("coreml"))
            ? resolveValidatedCacheDirectory(
                  request.modelCacheDir,
                  QStringLiteral("coreml-cache"),
                  request.jobDirectory,
                  request.modelPath,
                  QStringLiteral(".janus-cache-probe"))
            : QString{};
        const QByteArray writableCoreMlCache = canonCoreMlCacheDir.toUtf8();

        const auto optimizerFlag = inpaintDiagnostics
            ? qgetenv(janus::ai::detail::kInpaintOptimizerLogEnvironment) : QByteArray{};
        const bool observeOptimizer = janus::ai::detail::optimizerObservationEnabled(
            request.protocol, inpaintDiagnostics,
            {optimizerFlag.constData(), size_t(optimizerFlag.size())});

        bool usedCoreMlCache = false;
        bool usedCoreMlProgram = false;
        auto makeSessionOptions = [&](bool allowCoreMlCache, bool allowCoreMlProgram) {
            OrtSessionOptions* rawOptions = nullptr;
            runtime.checked(api->CreateSessionOptions(&rawOptions), "runtime_configuration_failed");
            auto opts = own(rawOptions, api->ReleaseSessionOptions);
            runtime.checked(api->SetSessionExecutionMode(opts.get(), profile.executionMode), "runtime_configuration_failed");
            runtime.checked(api->SetSessionGraphOptimizationLevel(opts.get(), profile.graphLevel), "runtime_configuration_failed");
            if (profile.disablePrepacking) {
                runtime.checked(api->AddSessionConfigEntry(opts.get(), "session.disable_prepacking", "1"),
                                "runtime_configuration_failed");
            }
            // Avoid retaining BiRefNet intermediates or the varying edge-tile sizes of
            // super resolution. Ordinary allocations keep peak commit predictable.
            runtime.checked(api->DisableCpuMemArena(opts.get()), "runtime_configuration_failed");
            runtime.checked(api->DisableMemPattern(opts.get()), "runtime_configuration_failed");
            runtime.checked(api->SetIntraOpNumThreads(opts.get(), request.threads), "runtime_configuration_failed");
            runtime.checked(api->SetInterOpNumThreads(opts.get(), profile.interOpThreads), "runtime_configuration_failed");

            if (request.provider == QStringLiteral("dml")) {
                // DirectML 要求顺序执行、不用内存模式(后者上面已关)。
                runtime.checked(api->SetSessionExecutionMode(opts.get(), ORT_SEQUENTIAL), "gpu_configuration_failed");
                const OrtDmlApiPrefix* dml = nullptr;
                runtime.checked(api->GetExecutionProviderApi("DML", runtime.version, reinterpret_cast<const void**>(&dml)),
                                "gpu_unavailable");
                require(dml != nullptr && dml->appendDml != nullptr, "gpu_unavailable");
                runtime.checked(dml->appendDml(opts.get(), request.deviceId), "gpu_unavailable");
            } else if (request.provider == QStringLiteral("coreml")) {
                runtime.checked(api->SetSessionExecutionMode(opts.get(), ORT_SEQUENTIAL), "gpu_configuration_failed");
                bool appended = false;
                if (api->SessionOptionsAppendExecutionProvider) {
                    auto tryAppendCoreMl = [&](bool withCache, bool withMlProgram) -> bool {
                        std::vector<const char*> keys{"EnableOnSubgraphs", "MLComputeUnits"};
                        std::vector<const char*> values{"1", "ALL"};
                        if (withMlProgram) {
                            keys.push_back("ModelFormat");
                            values.push_back("MLProgram");
                        }
                        if (withCache && !writableCoreMlCache.isEmpty()) {
                            keys.push_back("ModelCacheDirectory");
                            values.push_back(writableCoreMlCache.constData());
                        }
                        OrtStatus* st = api->SessionOptionsAppendExecutionProvider(
                            opts.get(), "CoreML", keys.data(), values.data(), keys.size());
                        if (!st) {
                            usedCoreMlCache = withCache && !writableCoreMlCache.isEmpty();
                            usedCoreMlProgram = withMlProgram;
                            return true;
                        }
                        api->ReleaseStatus(st);
                        return false;
                    };
#if defined(__aarch64__) || defined(__arm64__)
                    const bool wantMlProgram = allowCoreMlProgram;
#else
                    Q_UNUSED(allowCoreMlProgram);
                    const bool wantMlProgram = false;
#endif
                    const bool wantCache = allowCoreMlCache && !writableCoreMlCache.isEmpty();
                    if (wantCache && wantMlProgram)
                        appended = tryAppendCoreMl(true, true);
                    if (!appended && wantCache)
                        appended = tryAppendCoreMl(true, false);
                    if (!appended && wantMlProgram)
                        appended = tryAppendCoreMl(false, true);
                    if (!appended)
                        appended = tryAppendCoreMl(false, false);
                }
                if (!appended) {
                    using CoreMlAppendFn = OrtStatusPtr(ORT_API_CALL*)(OrtSessionOptions*, uint32_t);
                    const auto appendCoreMl = reinterpret_cast<CoreMlAppendFn>(
                        runtime.library.resolve("OrtSessionOptionsAppendExecutionProvider_CoreML"));
                    require(appendCoreMl != nullptr, "gpu_unavailable");
                    runtime.checked(appendCoreMl(opts.get(), 0x002u), "gpu_unavailable");
                }
            } else if (request.provider == QStringLiteral("cuda")) {
                runtime.checked(api->SetSessionExecutionMode(opts.get(), ORT_SEQUENTIAL), "gpu_configuration_failed");
                OrtCUDAProviderOptions cudaOpts{};
                cudaOpts.device_id = request.deviceId;
                runtime.checked(api->SessionOptionsAppendExecutionProvider_CUDA(opts.get(), &cudaOpts), "gpu_unavailable");
            } else if (request.provider == QStringLiteral("openvino")) {
                runtime.checked(api->SetSessionExecutionMode(opts.get(), ORT_SEQUENTIAL), "gpu_configuration_failed");
                const char* keys[] = {"device_type"};
                const char* values[] = {"GPU"};
                if (api->SessionOptionsAppendExecutionProvider_OpenVINO_V2) {
                    runtime.checked(api->SessionOptionsAppendExecutionProvider_OpenVINO_V2(opts.get(), keys, values, 1),
                                    "gpu_unavailable");
                } else if (api->SessionOptionsAppendExecutionProvider) {
                    runtime.checked(api->SessionOptionsAppendExecutionProvider(opts.get(), "OpenVINO", keys, values, 1),
                                    "gpu_unavailable");
                } else {
                    require(false, "gpu_unavailable");
                }
            } else if (request.provider == QStringLiteral("nnrt")) {
                runtime.checked(api->SetSessionExecutionMode(opts.get(), ORT_SEQUENTIAL), "gpu_configuration_failed");
                using NnrtAppendFn = OrtStatusPtr(ORT_API_CALL*)(OrtSessionOptions*);
                const auto appendNnrt = reinterpret_cast<NnrtAppendFn>(
                    runtime.library.resolve("OrtSessionOptionsAppendExecutionProvider_Nnrt"));
                if (appendNnrt) {
                    runtime.checked(appendNnrt(opts.get()), "gpu_unavailable");
                } else if (api->SessionOptionsAppendExecutionProvider) {
                    runtime.checked(api->SessionOptionsAppendExecutionProvider(opts.get(), "NNRt", nullptr, nullptr, 0),
                                    "gpu_unavailable");
                } else {
                    require(false, "gpu_unavailable");
                }
            }
            runtime.checked(api->AddSessionConfigEntry(opts.get(), "session.intra_op.allow_spinning", "0"), "runtime_configuration_failed");
            runtime.checked(api->AddSessionConfigEntry(opts.get(), "session.inter_op.allow_spinning", "0"), "runtime_configuration_failed");
            optimizerObserver.configure(api, opts.get(), observeOptimizer);
            return opts;
        };

        auto options = makeSessionOptions(true, true);

        const QString writableOrtCacheDir = (request.provider != QStringLiteral("coreml"))
            ? resolveValidatedCacheDirectory(
                  request.ortGraphCacheDir,
                  QStringLiteral("ort-"),
                  request.jobDirectory,
                  request.modelPath,
                  QStringLiteral(".janus-ort-probe"))
            : QString{};

        const QString ortCacheFile = writableOrtCacheDir.isEmpty()
            ? QString{}
            : QDir(writableOrtCacheDir).filePath(
                  QStringLiteral("%1-%2-rt%3-ort%4-%5-dev%6-p%7-g%8.ort")
                      .arg(request.modelId,
                           request.modelSha256.left(16).toLower(),
                           request.runtimeSha256.left(12).toLower())
                      .arg(runtime.version)
                      .arg(request.provider)
                      .arg(request.deviceId)
                      .arg(request.protocol)
                      .arg(static_cast<int>(profile.graphLevel)));

        // An in-memory model has no path from which to resolve ONNX external data.
        // The approved artifacts are single-file models; ancillary initializers or
        // custom operator libraries are deliberately unsupported.
        OrtSession* rawSession = nullptr;
        {
        janus::base::PerfScope stage("ai.ort_create_session", {}, model.size());
        optimizerObserver.start(stage.context());
        const auto stopOptimizerObservation = qScopeGuard([&] { optimizerObserver.stop(); });

        bool loadedFromOrtCache = false;
        if (!ortCacheFile.isEmpty()) {
            QFile cachedFile(ortCacheFile);
            const QFileInfo cachedInfo(ortCacheFile);
            if (!cachedInfo.isSymLink() && cachedFile.open(QIODevice::ReadOnly)) {
                const qint64 csz = cachedFile.size();
                if (csz > 0 && csz <= kMaxModelBytes) {
                    const QByteArray cachedBytes = cachedFile.read(csz);
                    cachedFile.close();
                    if (cachedBytes.size() == csz) {
                        auto fastOpts = makeSessionOptions(false, false);
                        // Pre-optimized graph already baked Level-3 fusions; skip redundant re-optimization.
                        if (OrtStatus* stLvl = api->SetSessionGraphOptimizationLevel(fastOpts.get(), ORT_ENABLE_BASIC))
                            api->ReleaseStatus(stLvl);
                        OrtStatus* cacheSt = api->CreateSessionFromArray(
                            environment.get(), cachedBytes.constData(),
                            static_cast<size_t>(cachedBytes.size()), fastOpts.get(), &rawSession);
                        if (!cacheSt && rawSession) {
                            loadedFromOrtCache = true;
                            janus::base::perfCounter("ai.ort_cache.hit", 1);
                        } else {
                            // FM-09: Corrupt or incompatible .ort cache -> self-heal delete and fall back to verified .onnx.
                            if (cacheSt) api->ReleaseStatus(cacheSt);
                            rawSession = nullptr;
                            QFile::remove(ortCacheFile);
                            janus::base::perfCounter("ai.ort_cache.recovery_retry", 1);
                        }
                    } else {
                        QFile::remove(ortCacheFile);
                    }
                } else {
                    cachedFile.close();
                    QFile::remove(ortCacheFile);
                }
            }
        }

        if (!loadedFromOrtCache) {
            static std::atomic<uint64_t> s_ortTmpSeq{0};
            QString tmpOrtPath;
            if (!ortCacheFile.isEmpty() && api->SetOptimizedModelFilePath) {
                tmpOrtPath = QStringLiteral("%1.tmp.%2.%3")
                    .arg(ortCacheFile)
                    .arg(QCoreApplication::applicationPid())
                    .arg(++s_ortTmpSeq);
                if (OrtStatus* fmtSt = api->AddSessionConfigEntry(options.get(), "session.save_model_format", "ONNX"))
                    api->ReleaseStatus(fmtSt);
#ifdef _WIN32
                const std::wstring wTmp = tmpOrtPath.toStdWString();
                if (OrtStatus* optPathSt = api->SetOptimizedModelFilePath(options.get(), wTmp.c_str())) {
                    api->ReleaseStatus(optPathSt);
                    tmpOrtPath.clear();
                }
#else
                const QByteArray uTmp = QFile::encodeName(tmpOrtPath);
                if (OrtStatus* optPathSt = api->SetOptimizedModelFilePath(options.get(), uTmp.constData())) {
                    api->ReleaseStatus(optPathSt);
                    tmpOrtPath.clear();
                }
#endif
            }

            OrtStatus* createStatus = api->CreateSessionFromArray(
                environment.get(), model.constData(), static_cast<size_t>(model.size()),
                options.get(), &rawSession);
            if (createStatus && !tmpOrtPath.isEmpty()) {
                api->ReleaseStatus(createStatus);
                createStatus = nullptr;
                QFile::remove(tmpOrtPath);
                tmpOrtPath.clear();
                options = makeSessionOptions(true, true);
                createStatus = api->CreateSessionFromArray(
                    environment.get(), model.constData(), static_cast<size_t>(model.size()),
                    options.get(), &rawSession);
            }
            // FM-07: If a corrupt precompiled CoreML cache entry or MLProgram compilation
            // fails session initialization, purge the cache directory and retry clean CoreML.
            if (createStatus && request.provider == QStringLiteral("coreml")
                && (usedCoreMlCache || usedCoreMlProgram)) {
                api->ReleaseStatus(createStatus);
                createStatus = nullptr;
                if (usedCoreMlCache && !canonCoreMlCacheDir.isEmpty()) {
                    const QFileInfo verifyCacheInfo(canonCoreMlCacheDir);
                    if (verifyCacheInfo.exists()
                        && verifyCacheInfo.isDir()
                        && !verifyCacheInfo.isSymLink()
                        && verifyCacheInfo.fileName().contains(QStringLiteral("coreml-cache"))
                        && !hasNonRootSymlinkComponent(canonCoreMlCacheDir)) {
                        const QString lockName = QStringLiteral(".janus-coreml-cache.lock");
                        QLockFile cacheLock(QDir(canonCoreMlCacheDir).filePath(lockName));
                        cacheLock.setStaleLockTime(30000);
                        (void)cacheLock.tryLock(5000);
                        QDir cacheDir(canonCoreMlCacheDir);
                        for (const QFileInfo& entry : cacheDir.entryInfoList(
                                 QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden)) {
                            if (entry.fileName() == lockName)
                                continue;
                            if (entry.isDir() && !entry.isSymLink())
                                QDir(entry.absoluteFilePath()).removeRecursively();
                            else
                                QFile::remove(entry.absoluteFilePath());
                        }
                    }
                }
                janus::base::perfCounter("ai.coreml.cache_recovery_retry", 1);
                usedCoreMlCache = false;
                usedCoreMlProgram = false;
                options = makeSessionOptions(false, false);
                createStatus = api->CreateSessionFromArray(
                    environment.get(), model.constData(), static_cast<size_t>(model.size()),
                    options.get(), &rawSession);
            }
            if (!tmpOrtPath.isEmpty()) {
                if (!createStatus && QFileInfo(tmpOrtPath).size() > 0) {
                    if (!QFile::rename(tmpOrtPath, ortCacheFile))
                        QFile::remove(tmpOrtPath);
                } else {
                    QFile::remove(tmpOrtPath);
                }
            }
            runtime.checked(createStatus, "model_load_failed");
        }
        }
        session = own(rawSession, api->ReleaseSession);
        model.clear();
        model.squeeze();
        size_t inputs = 0;
        size_t outputs = 0;
        runtime.checked(api->SessionGetInputCount(session.get(), &inputs), "invalid_model_input");
        runtime.checked(api->SessionGetOutputCount(session.get(), &outputs), "invalid_model_output");
        require(inputs == (request.protocol == 3 ? 2U : 1U) && outputs == 1, "invalid_model_contract");
        OrtTypeInfo* rawType = nullptr;
        runtime.checked(api->SessionGetInputTypeInfo(session.get(), 0, &rawType), "invalid_model_input");
        auto inputType = own(rawType, api->ReleaseTypeInfo);
        const OrtTensorTypeAndShapeInfo* tensorInfo = nullptr;
        runtime.checked(api->CastTypeInfoToTensorInfo(inputType.get(), &tensorInfo), "invalid_model_input");
        require(tensorInfo != nullptr, "invalid_model_input");
        inputShape = tensorShape(runtime, tensorInfo);
        if (request.protocol == 3) {
            OrtTypeInfo* rawMaskType = nullptr;
            runtime.checked(api->SessionGetInputTypeInfo(session.get(), 1, &rawMaskType), "invalid_model_input");
            auto maskType = own(rawMaskType, api->ReleaseTypeInfo);
            const OrtTensorTypeAndShapeInfo* maskInfo = nullptr;
            runtime.checked(api->CastTypeInfoToTensorInfo(maskType.get(), &maskInfo), "invalid_model_input");
            require(maskInfo != nullptr, "invalid_model_input");
            maskShape = tensorShape(runtime, maskInfo);
        }
    }

    OrtOwner<OrtValue> run(std::vector<float>& tensor, QSize size,
                           const char* inputName, const char* outputName) {
        janus::base::PerfScope trace("ai.ort_run", {}, qint64(tensor.size() * sizeof(float)));
        const auto* api = runtime.api;
        OrtMemoryInfo* rawMemory = nullptr;
        runtime.checked(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault,
                                                 &rawMemory), "allocation_failed");
        auto memory = own(rawMemory, api->ReleaseMemoryInfo);
        const std::array<int64_t, 4> dimensions{1, 3, size.height(), size.width()};
        OrtValue* rawInput = nullptr;
        runtime.checked(api->CreateTensorWithDataAsOrtValue(memory.get(), tensor.data(),
                        tensor.size() * sizeof(float), dimensions.data(), dimensions.size(),
                        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &rawInput), "input_tensor_failed");
        auto input = own(rawInput, api->ReleaseValue);
        const OrtValue* inputValues[] = {input.get()};
        OrtValue* rawOutput = nullptr;
        runtime.checked(api->Run(session.get(), nullptr, &inputName, inputValues, 1,
                                  &outputName, 1, &rawOutput), "inference_failed");
        return own(rawOutput, api->ReleaseValue);
    }

    OrtOwner<OrtValue> runInpaint(std::vector<float>& image, std::vector<float>& mask) {
        janus::base::PerfScope trace("ai.ort_run", {}, qint64((image.size() + mask.size()) * sizeof(float)));
        const auto* api = runtime.api;
        OrtMemoryInfo* rawMemory = nullptr;
        runtime.checked(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault,
                                                 &rawMemory), "allocation_failed");
        auto memory = own(rawMemory, api->ReleaseMemoryInfo);
        const std::array<int64_t, 4> imageDimensions{1, 3, 512, 512};
        const std::array<int64_t, 4> maskDimensions{1, 1, 512, 512};
        OrtValue* rawImage = nullptr;
        runtime.checked(api->CreateTensorWithDataAsOrtValue(memory.get(), image.data(),
                        image.size() * sizeof(float), imageDimensions.data(), imageDimensions.size(),
                        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &rawImage), "input_tensor_failed");
        auto imageValue = own(rawImage, api->ReleaseValue);
        OrtValue* rawMask = nullptr;
        runtime.checked(api->CreateTensorWithDataAsOrtValue(memory.get(), mask.data(),
                        mask.size() * sizeof(float), maskDimensions.data(), maskDimensions.size(),
                        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &rawMask), "input_tensor_failed");
        auto maskValue = own(rawMask, api->ReleaseValue);
        const char* names[] = {"image", "mask"};
        const char* outputName = "output";
        const OrtValue* values[] = {imageValue.get(), maskValue.get()};
        OrtValue* rawOutput = nullptr;
        runtime.checked(api->Run(session.get(), nullptr, names, values, 2,
                                  &outputName, 1, &rawOutput), "inference_failed");
        return own(rawOutput, api->ReleaseValue);
    }

    const float* outputData(const OrtValue* value, QSize size, int channels) const {
        const auto* api = runtime.api;
        require(value != nullptr, "invalid_model_output");
        OrtTensorTypeAndShapeInfo* rawInfo = nullptr;
        runtime.checked(api->GetTensorTypeAndShape(value, &rawInfo), "invalid_model_output");
        auto info = own(rawInfo, api->ReleaseTensorTypeAndShapeInfo);
        const auto shape = tensorShape(runtime, info.get());
        require(shape == std::array<int64_t, 4>{1, channels, size.height(), size.width()},
                "invalid_model_output");
        size_t elements = 0;
        runtime.checked(api->GetTensorShapeElementCount(info.get(), &elements), "invalid_model_output");
        require(elements == static_cast<size_t>(size.width()) * size.height() * channels,
                "invalid_model_output");
        float* values = nullptr;
        runtime.checked(api->GetTensorMutableData(const_cast<OrtValue*>(value),
                        reinterpret_cast<void**>(&values)), "invalid_model_output");
        require(values != nullptr, "invalid_model_output");
        return values;
    }

    Runtime runtime;
    janus::ai::detail::OrtOptimizerObserver optimizerObserver;
    OrtOwner<OrtEnv> environment{nullptr, {}};
    OrtOwner<OrtSession> session{nullptr, {}};
    std::array<int64_t, 4> inputShape{};
    std::array<int64_t, 4> maskShape{};
};

QImage inferWithSession(const Request& request, const QImage& source, Session& session) {
    const QSize size = modelSize(request, source, session.inputShape);

    const QImage resized = source.scaled(size, Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB888);
    require(!resized.isNull(), "allocation_failed");
    const size_t pixels = static_cast<size_t>(size.width()) * size.height();
    std::vector<float> tensor(pixels * 3);
    constexpr std::array<float, 3> mean{0.485f, 0.456f, 0.406f};
    constexpr std::array<float, 3> deviation{0.229f, 0.224f, 0.225f};
    const bool modnet = request.modelId == QStringLiteral("modnet");
    for (int y = 0; y < size.height(); ++y) {
        const auto* row = resized.constScanLine(y);
        for (int x = 0; x < size.width(); ++x) {
            const size_t offset = static_cast<size_t>(y) * size.width() + x;
            for (size_t channel = 0; channel < 3; ++channel) {
                const float value = row[x * 3 + channel] / 255.0f;
                tensor[channel * pixels + offset] = modnet ? value * 2.0f - 1.0f
                    : (value - mean[channel]) / deviation[channel];
            }
        }
    }
    const char* inputName = modnet ? "input" : "input_image";
    const char* outputName = modnet ? "output" : "output_image";
    auto output = session.run(tensor, size, inputName, outputName);
    const float* values = session.outputData(output.get(), size, 1);
    QImage alpha(size, QImage::Format_Grayscale16);
    require(!alpha.isNull(), "allocation_failed");
    for (int y = 0; y < size.height(); ++y) {
        auto* row = reinterpret_cast<quint16*>(alpha.scanLine(y));
        for (int x = 0; x < size.width(); ++x) {
            const float value = values[static_cast<size_t>(y) * size.width() + x];
            require(std::isfinite(value), "nonfinite_model_output");
            // Stable sigmoid avoids overflow for large negative logits.
            float probability = value;
            if (!modnet) {
                if (value >= 0) probability = 1.0f / (1.0f + std::exp(-value));
                else { const float exponent = std::exp(value); probability = exponent / (1.0f + exponent); }
            }
            row[x] = static_cast<quint16>(std::lround(std::clamp(probability, 0.0f, 1.0f) * 65535.0f));
        }
    }
    return alpha;
}

QImage infer(const Request& request, const QImage& source, QByteArray model) {
    janus::base::PerfScope trace("ai.matte_pipeline", {}, source.sizeInBytes());
    Session session(request, std::move(model));
    return inferWithSession(request, source, session);
}

void emitJson(const QJsonObject& object) {
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    std::fflush(stdout);
}

void progress(int completed, int total) {
    emitJson({{QStringLiteral("protocol"), 2}, {QStringLiteral("type"), QStringLiteral("progress")},
              {QStringLiteral("completedTiles"), completed}, {QStringLiteral("totalTiles"), total}});
}

float alphaAt(const QImage& source, int x, int y) {
    if (source.format() == QImage::Format_RGBA64)
        return reinterpret_cast<const QRgba64*>(source.constScanLine(y))[x].alpha() / 65535.0f;
    return qAlpha(reinterpret_cast<const QRgb*>(source.constScanLine(y))[x]) / 255.0f;
}

// Pixel-center bilinear alpha on the global 4x grid. Only the true image edge
// clamps; tile boundaries always see the same neighboring source samples.
float alpha4x(const QImage& source, int x, int y) {
    const float sx = (x + 0.5f) * 0.25f - 0.5f;
    const float sy = (y + 0.5f) * 0.25f - 0.5f;
    const int ix = static_cast<int>(std::floor(sx));
    const int iy = static_cast<int>(std::floor(sy));
    const float fx = sx - ix;
    const float fy = sy - iy;
    const int x0 = std::clamp(ix, 0, source.width() - 1);
    const int x1 = std::clamp(ix + 1, 0, source.width() - 1);
    const int y0 = std::clamp(iy, 0, source.height() - 1);
    const int y1 = std::clamp(iy + 1, 0, source.height() - 1);
    const float top = alphaAt(source, x0, y0) * (1 - fx) + alphaAt(source, x1, y0) * fx;
    const float bottom = alphaAt(source, x0, y1) * (1 - fx) + alphaAt(source, x1, y1) * fx;
    return top * (1 - fy) + bottom * fy;
}

void storePixel(QImage& destination, int x, int y, const std::array<float, 4>& rgba) {
    const int maximum = destination.format() == QImage::Format_RGBA64 ? 65535 : 255;
    std::array<int, 4> quantized{};
    for (size_t c = 0; c < 4; ++c)
        quantized[c] = static_cast<int>(std::lround(std::clamp(rgba[c], 0.0f, 1.0f) * maximum));
    if (quantized[3] == 0) quantized[0] = quantized[1] = quantized[2] = 0;
    if (maximum == 65535)
        reinterpret_cast<QRgba64*>(destination.scanLine(y))[x] = QRgba64::fromRgba64(
            quint16(quantized[0]), quint16(quantized[1]), quint16(quantized[2]), quint16(quantized[3]));
    else
        reinterpret_cast<QRgb*>(destination.scanLine(y))[x] = qRgba(
            quantized[0], quantized[1], quantized[2], quantized[3]);
}

void copyUpscaleTile(const Request& request, const QImage& source, const QRect& extended,
                     const QRect& core, const float* values, QImage& destination) {
    janus::base::PerfScope trace("ai.upscale_postprocess");
    const int width = extended.width() * 4;
    const int height = extended.height() * 4;
    const size_t pixels = static_cast<size_t>(width) * height;
    // Validate all channels, including context later discarded by the crop.
    for (size_t i = 0; i < pixels * 3; ++i)
        require(std::isfinite(values[i]), "nonfinite_model_output");
    auto rgbaAt = [&](int x, int y) {
        const size_t index = static_cast<size_t>(y) * width + x;
        return std::array<float, 4>{std::clamp(values[index], 0.0f, 1.0f),
            std::clamp(values[pixels + index], 0.0f, 1.0f),
            std::clamp(values[pixels * 2 + index], 0.0f, 1.0f),
            alpha4x(source, extended.x() * 4 + x, extended.y() * 4 + y)};
    };
    const int left = (core.x() - extended.x()) * request.scale;
    const int top = (core.y() - extended.y()) * request.scale;
    if (request.scale == 4) {
        for (int y = 0; y < core.height() * 4; ++y)
            for (int x = 0; x < core.width() * 4; ++x)
                storePixel(destination, core.x() * 4 + x, core.y() * 4 + y, rgbaAt(left + x, top + y));
        return;
    }
    // Keep eight horizontal rows instead of the entire 4x context tile. The
    // filter still uses that tile's coordinates and premultiplied float RGBA.
    janus::base::perfCounter("ai.upscale_horizontal_bytes",
        qint64(width / 2) * 8 * sizeof(std::array<float, 4>));
    janus::ai::detail::halfLanczosRegion(width, height, left, top,
        core.width() * 2, core.height() * 2, rgbaAt,
        [&](int x, int y, const std::array<float, 4>& value) {
            storePixel(destination, core.x() * 2 + x, core.y() * 2 + y, value);
        });
}

QImage upscaleWithSession(const Request& request, const QImage& source, Session& session) {
    require(session.inputShape == std::array<int64_t, 4>{1, 3, -1, -1}, "invalid_model_input");
    QImage destination(source.width() * request.scale, source.height() * request.scale, source.format());
    require(!destination.isNull(), "allocation_failed");
    const int columns = (source.width() + kTileCore - 1) / kTileCore;
    const int rows = (source.height() + kTileCore - 1) / kTileCore;
    const int total = columns * rows;
    int completed = 0;
    progress(completed, total);
    const int halo = request.scale == 4 ? 34 : 38;
    for (int y = 0; y < source.height(); y += kTileCore) {
        for (int x = 0; x < source.width(); x += kTileCore) {
            janus::base::PerfScope tileTrace("ai.upscale_tile");
            const QRect core(x, y, std::min(kTileCore, source.width() - x),
                             std::min(kTileCore, source.height() - y));
            const QRect extended = core.adjusted(-halo, -halo, halo, halo).intersected(source.rect());
            const size_t pixels = static_cast<size_t>(extended.width()) * extended.height();
            std::vector<float> tensor(pixels * 3);
            {
            janus::base::PerfScope stage("ai.upscale_preprocess", {}, qint64(tensor.size() * sizeof(float)));
            for (int iy = 0; iy < extended.height(); ++iy) {
                for (int ix = 0; ix < extended.width(); ++ix) {
                    const size_t index = static_cast<size_t>(iy) * extended.width() + ix;
                    const int sx = extended.x() + ix;
                    const int sy = extended.y() + iy;
                    if (request.bitDepth == 16) {
                        const auto value = reinterpret_cast<const QRgba64*>(source.constScanLine(sy))[sx];
                        tensor[index] = value.red() / 65535.0f;
                        tensor[pixels + index] = value.green() / 65535.0f;
                        tensor[pixels * 2 + index] = value.blue() / 65535.0f;
                    } else {
                        const auto value = reinterpret_cast<const QRgb*>(source.constScanLine(sy))[sx];
                        tensor[index] = qRed(value) / 255.0f;
                        tensor[pixels + index] = qGreen(value) / 255.0f;
                        tensor[pixels * 2 + index] = qBlue(value) / 255.0f;
                    }
                }
            }
            }
            auto output = session.run(tensor, extended.size(), "input", "output");
            const float* values = session.outputData(output.get(), extended.size() * 4, 3);
            copyUpscaleTile(request, source, extended, core, values, destination);
            progress(++completed, total);
        }
    }
    return destination;
}

QImage upscale(const Request& request, const QImage& source, QByteArray model) {
    janus::base::PerfScope trace("ai.upscale_pipeline", {}, source.sizeInBytes());
    Session session(request, std::move(model));
    return upscaleWithSession(request, source, session);
}

QImage inpaintWithSession(const Request& request, const QImage& source, const QImage& mask, Session& session) {
    require((session.inputShape[0] == 1 || session.inputShape[0] == -1)
            && session.inputShape[1] == 3 && session.inputShape[2] == 512 && session.inputShape[3] == 512,
            "invalid_model_input");
    require((session.maskShape[0] == 1 || session.maskShape[0] == -1)
            && session.maskShape[1] == 1 && session.maskShape[2] == 512 && session.maskShape[3] == 512,
            "invalid_model_input");
    constexpr size_t pixels = 512 * 512;
    std::vector<float> imageTensor(pixels * 3);
    std::vector<float> maskTensor(pixels);
    for (int y = 0; y < 512; ++y) {
        const auto* maskRow = mask.constScanLine(y);
        for (int x = 0; x < 512; ++x) {
            const size_t index = size_t(y) * 512 + x;
            maskTensor[index] = maskRow[x] == 255 ? 1.0f : 0.0f;
            // This audited model performs image * (1 - mask) internally.
            // Supplying the original straight RGB also preserves 16-bit input.
            if (request.bitDepth == 16) {
                const auto value = reinterpret_cast<const QRgba64*>(source.constScanLine(y))[x];
                imageTensor[index] = value.red() / 65535.0f;
                imageTensor[pixels + index] = value.green() / 65535.0f;
                imageTensor[pixels * 2 + index] = value.blue() / 65535.0f;
            } else {
                const auto value = reinterpret_cast<const QRgb*>(source.constScanLine(y))[x];
                imageTensor[index] = qRed(value) / 255.0f;
                imageTensor[pixels + index] = qGreen(value) / 255.0f;
                imageTensor[pixels * 2 + index] = qBlue(value) / 255.0f;
            }
        }
    }
    auto output = session.runInpaint(imageTensor, maskTensor);
    const float* values = session.outputData(output.get(), QSize(512, 512), 3);
    // LaMa's export includes its final Clip and multiplication by 255. Treat
    // any different range as a contract failure instead of guessing a scale.
    for (size_t i = 0; i < pixels * 3; ++i) {
        require(std::isfinite(values[i]), "nonfinite_model_output");
        require(values[i] >= 0 && values[i] <= 255, "invalid_model_output_range");
    }
    QImage destination = source.copy();
    require(!destination.isNull(), "allocation_failed");
    for (int y = 0; y < 512; ++y) {
        const auto* maskRow = mask.constScanLine(y);
        for (int x = 0; x < 512; ++x) {
            if (maskRow[x] == 0) continue;
            const size_t index = size_t(y) * 512 + x;
            if (request.bitDepth == 16) {
                auto* row = reinterpret_cast<QRgba64*>(destination.scanLine(y));
                const quint16 r = quint16(std::lround(values[index] * 257.0f));
                const quint16 g = quint16(std::lround(values[pixels + index] * 257.0f));
                const quint16 b = quint16(std::lround(values[pixels * 2 + index] * 257.0f));
                row[x] = QRgba64::fromRgba64(r, g, b, row[x].alpha());
            } else {
                auto* row = reinterpret_cast<QRgb*>(destination.scanLine(y));
                row[x] = qRgba(int(std::lround(values[index])), int(std::lround(values[pixels + index])),
                               int(std::lround(values[pixels * 2 + index])), qAlpha(row[x]));
            }
        }
    }
    return destination;
}

QImage inpaint(const Request& request, const QImage& source, const QImage& mask, QByteArray model) {
    janus::base::PerfScope trace("ai.inpaint_pipeline", {}, source.sizeInBytes() + mask.sizeInBytes());
    Session session(request, std::move(model));
    return inpaintWithSession(request, source, mask, session);
}

void writeResult(const QImage& alpha, const QString& path) {
    janus::base::PerfScope trace("ai.output_png_encode_write", {}, alpha.sizeInBytes());
    janus::ai::detail::PerfImageSaveFile file(path);
    require(file.open(QIODevice::WriteOnly), "output_unavailable");
    QImageWriter writer(&file, "png");
    janus::ai::detail::configureIpcPngWriter(writer, alpha);
    require(writer.write(alpha) && file.commit(), "output_write_failed");
    if (janus::base::perfEnabled()) janus::base::perfCounter("ai.output_file_bytes", QFileInfo(path).size());
}

// ---- B4-T2 Protocol 4: Local ONNX OCR (PP-OCRv4 DBNet Det + SVTR/CRNN Rec) ----
struct OcrContext {
    explicit OcrContext(const QString& runtimePath) : runtime(runtimePath) {}

    Runtime runtime;
    OrtOwner<OrtEnv> env{nullptr, {}};
    OrtOwner<OrtSession> detSess{nullptr, {}};
    OrtOwner<OrtSession> recSess{nullptr, {}};
    OrtAllocator* alloc = nullptr;
    OrtOwner<OrtMemoryInfo> mem{nullptr, {}};
    QByteArray detInName;
    QByteArray detOutName;
    QByteArray recInName;
    QByteArray recOutName;
    QStringList charset;
};

struct OrtAllocGuard {
    OrtAllocator* alloc = nullptr;
    char* ptr = nullptr;
    ~OrtAllocGuard() { if (alloc && ptr) alloc->Free(alloc, ptr); }
};

std::unique_ptr<OcrContext> initOcrContext(const Request& request,
                                           QByteArray detBytes,
                                           QByteArray recBytes) {
    auto ctx = std::make_unique<OcrContext>(request.runtimePath);
    const auto* api = ctx->runtime.api;

    OrtEnv* rawEnv = nullptr;
    ctx->runtime.checked(api->CreateEnv(ORT_LOGGING_LEVEL_FATAL, "JanusAiWorkerOcr", &rawEnv),
                         "runtime_initialization_failed");
    ctx->env = own(rawEnv, api->ReleaseEnv);
    ctx->runtime.checked(api->DisableTelemetryEvents(ctx->env.get()), "runtime_configuration_failed");

    auto makeSession = [&](QByteArray& modelBuf) {
        OrtSessionOptions* rawOpts = nullptr;
        ctx->runtime.checked(api->CreateSessionOptions(&rawOpts), "runtime_configuration_failed");
        auto opts = own(rawOpts, api->ReleaseSessionOptions);
        ctx->runtime.checked(api->SetSessionExecutionMode(opts.get(), ORT_SEQUENTIAL),
                             "runtime_configuration_failed");
        ctx->runtime.checked(api->SetSessionGraphOptimizationLevel(opts.get(), ORT_ENABLE_BASIC),
                             "runtime_configuration_failed");
        ctx->runtime.checked(api->DisableCpuMemArena(opts.get()), "runtime_configuration_failed");
        ctx->runtime.checked(api->DisableMemPattern(opts.get()), "runtime_configuration_failed");
        ctx->runtime.checked(api->SetIntraOpNumThreads(opts.get(), request.threads),
                             "runtime_configuration_failed");
        ctx->runtime.checked(api->SetInterOpNumThreads(opts.get(), 1), "runtime_configuration_failed");
        ctx->runtime.checked(api->AddSessionConfigEntry(opts.get(), "session.intra_op.allow_spinning", "0"),
                             "runtime_configuration_failed");
        ctx->runtime.checked(api->AddSessionConfigEntry(opts.get(), "session.inter_op.allow_spinning", "0"),
                             "runtime_configuration_failed");
        OrtSession* rawSess = nullptr;
        ctx->runtime.checked(api->CreateSessionFromArray(ctx->env.get(), modelBuf.constData(),
                                                         static_cast<size_t>(modelBuf.size()),
                                                         opts.get(), &rawSess),
                             "model_load_failed");
        modelBuf.clear();
        modelBuf.squeeze();
        return own(rawSess, api->ReleaseSession);
    };

    ctx->detSess = makeSession(detBytes);
    ctx->recSess = makeSession(recBytes);

    ctx->runtime.checked(api->GetAllocatorWithDefaultOptions(&ctx->alloc), "allocation_failed");

    auto checkSingleIo = [&](OrtSession* sess) {
        size_t inCount = 0, outCount = 0;
        ctx->runtime.checked(api->SessionGetInputCount(sess, &inCount), "invalid_model_input");
        ctx->runtime.checked(api->SessionGetOutputCount(sess, &outCount), "invalid_model_output");
        require(inCount == 1, "invalid_model_input");
        require(outCount == 1, "invalid_model_output");
    };
    checkSingleIo(ctx->detSess.get());
    checkSingleIo(ctx->recSess.get());

    auto getIoName = [&](OrtSession* sess, bool isInput) -> QByteArray {
        OrtAllocGuard guard{ctx->alloc, nullptr};
        if (isInput)
            ctx->runtime.checked(api->SessionGetInputName(sess, 0, ctx->alloc, &guard.ptr),
                                 "invalid_model_input");
        else
            ctx->runtime.checked(api->SessionGetOutputName(sess, 0, ctx->alloc, &guard.ptr),
                                 "invalid_model_output");
        require(guard.ptr != nullptr, isInput ? "invalid_model_input" : "invalid_model_output");
        return QByteArray(guard.ptr);
    };

    ctx->detInName = getIoName(ctx->detSess.get(), true);
    ctx->detOutName = getIoName(ctx->detSess.get(), false);
    ctx->recInName = getIoName(ctx->recSess.get(), true);
    ctx->recOutName = getIoName(ctx->recSess.get(), false);

    // Extract embedded RapidOCR character dictionary from rec model metadata.
    ctx->charset.push_back(QString());   // index 0 = CTC blank
    {
        OrtModelMetadata* rawMeta = nullptr;
        ctx->runtime.checked(api->SessionGetModelMetadata(ctx->recSess.get(), &rawMeta),
                             "invalid_model_contract");
        auto meta = own(rawMeta, api->ReleaseModelMetadata);
        OrtAllocGuard rawChars{ctx->alloc, nullptr};
        ctx->runtime.checked(api->ModelMetadataLookupCustomMetadataMap(
                                 meta.get(), ctx->alloc, "character", &rawChars.ptr),
                             "invalid_model_contract");
        if (!rawChars.ptr) {
            ctx->runtime.checked(api->ModelMetadataLookupCustomMetadataMap(
                                     meta.get(), ctx->alloc, "dictionary", &rawChars.ptr),
                                 "invalid_model_contract");
        }
        require(rawChars.ptr != nullptr, "missing_ocr_dictionary");
        QString rawDict = QString::fromUtf8(rawChars.ptr);
        while (rawDict.endsWith(QLatin1Char('\n')) || rawDict.endsWith(QLatin1Char('\r')))
            rawDict.chop(1);
        const QStringList lines = rawDict.split(QLatin1Char('\n'));
        for (QString line : lines) {
            if (line.endsWith(QLatin1Char('\r'))) line.chop(1);
            ctx->charset.push_back(line);
        }
        if (ctx->charset.isEmpty() || ctx->charset.last() != QLatin1String(" "))
            ctx->charset.push_back(QStringLiteral(" "));   // PaddleOCR space token at end
    }

    OrtMemoryInfo* rawMem = nullptr;
    ctx->runtime.checked(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &rawMem),
                         "allocation_failed");
    ctx->mem = own(rawMem, api->ReleaseMemoryInfo);
    return ctx;
}

std::vector<janus::ai::detail::OcrTextBox> detectTextBoxes(OcrContext& ctx, const QImage& source) {
    const auto* api = ctx.runtime.api;
    const int srcW = source.width();
    const int srcH = source.height();
    double ratio = 1.0;
    const int maxSide = std::max(srcW, srcH);
    if (maxSide > 1280) ratio = 1280.0 / double(maxSide);
    const int detW = std::max(32, (static_cast<int>(std::round(srcW * ratio)) + 16) / 32 * 32);
    const int detH = std::max(32, (static_cast<int>(std::round(srcH * ratio)) + 16) / 32 * 32);
    const QImage detImg = source.scaled(detW, detH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                .convertToFormat(QImage::Format_RGB888);
    require(!detImg.isNull(), "allocation_failed");

    const size_t detPixels = static_cast<size_t>(detW) * static_cast<size_t>(detH);
    std::vector<float> detTensor(detPixels * 3);
    constexpr float kMean[3] = {0.485f, 0.456f, 0.406f};
    constexpr float kStd[3]  = {0.229f, 0.224f, 0.225f};
    for (int y = 0; y < detH; ++y) {
        const uchar* row = detImg.constScanLine(y);
        for (int x = 0; x < detW; ++x) {
            const size_t idx = static_cast<size_t>(y) * detW + x;
            const float r = row[x * 3 + 0] / 255.0f;
            const float g = row[x * 3 + 1] / 255.0f;
            const float b = row[x * 3 + 2] / 255.0f;
            detTensor[idx]                 = (b - kMean[0]) / kStd[0];
            detTensor[detPixels + idx]     = (g - kMean[1]) / kStd[1];
            detTensor[detPixels * 2 + idx] = (r - kMean[2]) / kStd[2];
        }
    }

    const std::array<int64_t, 4> detDims{1, 3, detH, detW};
    OrtValue* rawDetIn = nullptr;
    ctx.runtime.checked(api->CreateTensorWithDataAsOrtValue(
                            ctx.mem.get(), detTensor.data(), detTensor.size() * sizeof(float),
                            detDims.data(), detDims.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                            &rawDetIn),
                        "input_tensor_failed");
    auto detInVal = own(rawDetIn, api->ReleaseValue);
    const char* detInPtr = ctx.detInName.constData();
    const char* detOutPtr = ctx.detOutName.constData();
    const OrtValue* detInputs[] = {detInVal.get()};
    OrtValue* rawDetOut = nullptr;
    ctx.runtime.checked(api->Run(ctx.detSess.get(), nullptr, &detInPtr, detInputs, 1,
                                 &detOutPtr, 1, &rawDetOut),
                        "inference_failed");
    auto detOutVal = own(rawDetOut, api->ReleaseValue);

    OrtTensorTypeAndShapeInfo* rawDetOutInfo = nullptr;
    ctx.runtime.checked(api->GetTensorTypeAndShape(detOutVal.get(), &rawDetOutInfo),
                        "invalid_model_output");
    auto detOutInfo = own(rawDetOutInfo, api->ReleaseTensorTypeAndShapeInfo);
    ONNXTensorElementDataType detElemType = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
    ctx.runtime.checked(api->GetTensorElementType(detOutInfo.get(), &detElemType),
                        "invalid_model_output");
    require(detElemType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, "invalid_model_output");
    const auto detOutShape = tensorShape(ctx.runtime, detOutInfo.get());
    require(detOutShape[0] == 1 && detOutShape[1] == 1
            && detOutShape[2] > 0 && detOutShape[2] <= 4096
            && detOutShape[3] > 0 && detOutShape[3] <= 4096,
            "invalid_model_output");
    const int mapH = static_cast<int>(detOutShape[2]);
    const int mapW = static_cast<int>(detOutShape[3]);
    size_t detElemCount = 0;
    ctx.runtime.checked(api->GetTensorShapeElementCount(detOutInfo.get(), &detElemCount),
                        "invalid_model_output");
    require(detElemCount == static_cast<size_t>(mapH) * static_cast<size_t>(mapW),
            "invalid_model_output");
    float* probMap = nullptr;
    ctx.runtime.checked(api->GetTensorMutableData(detOutVal.get(),
                                                  reinterpret_cast<void**>(&probMap)),
                        "invalid_model_output");
    require(probMap != nullptr, "invalid_model_output");

    return janus::ai::detail::extractOcrTextBoxes(probMap, mapW, mapH, srcW, srcH);
}

std::optional<QJsonObject> recognizeTextBox(OcrContext& ctx, const QImage& source,
                                            const janus::ai::detail::OcrTextBox& box) {
    const auto* api = ctx.runtime.api;
    constexpr int kRecH = 48;
    constexpr int kMinRecW = 48;
    constexpr int kMaxRecW = 1024;

    const QRect cropRect = box.rect.toAlignedRect().intersected(source.rect());
    if (cropRect.width() < 4 || cropRect.height() < 4) return std::nullopt;
    const QImage crop = source.copy(cropRect);
    const int contentW = std::clamp(
        static_cast<int>(std::ceil(double(crop.width()) * kRecH / double(crop.height()))),
        1, kMaxRecW);
    const int recW = std::max(contentW, kMinRecW);
    const QImage resized = crop.scaled(contentW, kRecH, Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation)
                               .convertToFormat(QImage::Format_RGB888);
    if (resized.isNull()) return std::nullopt;

    const size_t recPixels = static_cast<size_t>(recW) * kRecH;
    std::vector<float> recTensor(recPixels * 3, 0.0f);
    for (int y = 0; y < kRecH; ++y) {
        const uchar* row = resized.constScanLine(y);
        for (int x = 0; x < contentW; ++x) {
            const size_t idx = static_cast<size_t>(y) * recW + x;
            recTensor[idx]                 = (row[x * 3 + 2] / 255.0f - 0.5f) / 0.5f;
            recTensor[recPixels + idx]     = (row[x * 3 + 1] / 255.0f - 0.5f) / 0.5f;
            recTensor[recPixels * 2 + idx] = (row[x * 3 + 0] / 255.0f - 0.5f) / 0.5f;
        }
    }

    const std::array<int64_t, 4> recDims{1, 3, kRecH, recW};
    OrtValue* rawRecIn = nullptr;
    ctx.runtime.checked(api->CreateTensorWithDataAsOrtValue(
                            ctx.mem.get(), recTensor.data(), recTensor.size() * sizeof(float),
                            recDims.data(), recDims.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                            &rawRecIn),
                        "input_tensor_failed");
    auto recInVal = own(rawRecIn, api->ReleaseValue);
    const char* recInPtr = ctx.recInName.constData();
    const char* recOutPtr = ctx.recOutName.constData();
    const OrtValue* recInputs[] = {recInVal.get()};
    OrtValue* rawRecOut = nullptr;
    ctx.runtime.checked(api->Run(ctx.recSess.get(), nullptr, &recInPtr, recInputs, 1,
                                 &recOutPtr, 1, &rawRecOut),
                        "inference_failed");
    auto recOutVal = own(rawRecOut, api->ReleaseValue);

    OrtTensorTypeAndShapeInfo* rawRecOutInfo = nullptr;
    ctx.runtime.checked(api->GetTensorTypeAndShape(recOutVal.get(), &rawRecOutInfo),
                        "invalid_model_output");
    auto recOutInfo = own(rawRecOutInfo, api->ReleaseTensorTypeAndShapeInfo);
    ONNXTensorElementDataType recElemType = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
    ctx.runtime.checked(api->GetTensorElementType(recOutInfo.get(), &recElemType),
                        "invalid_model_output");
    require(recElemType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, "invalid_model_output");
    size_t dimsCount = 0;
    ctx.runtime.checked(api->GetDimensionsCount(recOutInfo.get(), &dimsCount),
                        "invalid_model_output");
    require(dimsCount == 3, "invalid_model_output");
    std::array<int64_t, 3> rShape{};
    ctx.runtime.checked(api->GetDimensions(recOutInfo.get(), rShape.data(), rShape.size()),
                        "invalid_model_output");
    require(rShape[0] == 1 && rShape[1] > 0 && rShape[1] <= 4096
            && rShape[2] > 1 && rShape[2] <= 65536,
            "invalid_model_output");
    const int seqLen = static_cast<int>(rShape[1]);
    const int numClasses = static_cast<int>(rShape[2]);
    size_t recElemCount = 0;
    ctx.runtime.checked(api->GetTensorShapeElementCount(recOutInfo.get(), &recElemCount),
                        "invalid_model_output");
    require(recElemCount == static_cast<size_t>(seqLen) * static_cast<size_t>(numClasses),
            "invalid_model_output");

    float* logits = nullptr;
    ctx.runtime.checked(api->GetTensorMutableData(recOutVal.get(),
                                                  reinterpret_cast<void**>(&logits)),
                        "invalid_model_output");
    require(logits != nullptr, "invalid_model_output");

    const auto decoded = janus::ai::detail::decodeCtcGreedy(
        logits, seqLen, numClasses, ctx.charset, box.score);
    if (decoded.text.isEmpty()) return std::nullopt;

    return QJsonObject{
        {QStringLiteral("text"), decoded.text},
        {QStringLiteral("x"), box.rect.x()},
        {QStringLiteral("y"), box.rect.y()},
        {QStringLiteral("w"), box.rect.width()},
        {QStringLiteral("h"), box.rect.height()},
        {QStringLiteral("score"), decoded.score},
    };
}

void writeOcrOutput(const QString& outputPath, const QJsonArray& outLines) {
    const QByteArray payload = janus::ai::detail::serializeOcrLinesJson(outLines);
    QSaveFile out(outputPath);
    require(out.open(QIODevice::WriteOnly) && out.write(payload) == payload.size() && out.commit(),
            "output_write_failed");
}

void runOcrPipeline(const Request& request, const QImage& source,
                    QByteArray detBytes, QByteArray recBytes) {
    auto ctx = initOcrContext(request, std::move(detBytes), std::move(recBytes));
    const auto boxes = detectTextBoxes(*ctx, source);
    QJsonArray outLines;
    const int maxBoxes = std::min<int>(static_cast<int>(boxes.size()), 512);
    for (int bi = 0; bi < maxBoxes; ++bi) {
        if (const auto line = recognizeTextBox(*ctx, source, boxes[bi]))
            outLines.append(*line);
    }
    writeOcrOutput(request.outputPath, outLines);
}

void respond(int protocol, bool ok, const char* code = nullptr) {
    QJsonObject response{{QStringLiteral("protocol"), protocol}, {QStringLiteral("ok"), ok}};
    if (protocol >= 2) response.insert(QStringLiteral("type"), QStringLiteral("result"));
    if (code) response.insert(QStringLiteral("error"), QString::fromLatin1(code));
    // 协议 3/4 响应上限只有 1 KB:中文系统 GBK->UTF-8 + JSON 转义可能放大 3 倍,截短到 240 字节防超限。
    if (!ok && !g_ortDetail.isEmpty())
        response.insert(QStringLiteral("detail"),
                        QString::fromLocal8Bit(g_ortDetail.left(protocol >= 3 ? 240 : 400)));
    emitJson(response);
}

#ifdef __APPLE__
void startAppleParentExitWatchdog() {
    const pid_t parentPid = ::getppid();
    if (parentPid <= 1) {
        ::_exit(1);
    }
    const int kq = ::kqueue();
    if (kq < 0) return;
    struct kevent kev{};
    EV_SET(&kev, static_cast<uintptr_t>(parentPid), EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
    if (::kevent(kq, &kev, 1, nullptr, 0, nullptr) < 0) {
        ::close(kq);
        if (::getppid() != parentPid) ::_exit(1);
        return;
    }
    if (::getppid() != parentPid) {
        ::close(kq);
        ::_exit(1);
    }
    std::thread([kq, parentPid]() noexcept {
        struct kevent out{};
        for (;;) {
            const int rc = ::kevent(kq, nullptr, 0, &out, 1, nullptr);
            if (rc > 0 && (out.fflags & NOTE_EXIT)) {
                ::_exit(1);
            }
            if (rc < 0 && errno == EINTR) continue;
            if (::getppid() != parentPid) {
                ::_exit(1);
            }
            if (rc < 0) break;
        }
        ::close(kq);
    }).detach();
}
#endif

bool loadProviderLibrary(const Request& request, QLibrary& providerLibOut) {
    if (request.providerLibraryPath.isEmpty()) return true;
    verifyAsset(request.providerLibraryPath, request.providerLibrarySha256, kMaxRuntimeBytes);
#ifdef _WIN32
    Q_UNUSED(providerLibOut);
    // onnxruntime.dll 静态导入 DirectML.dll;System32 里也有一份旧版。先按完整路径
    // 装入校验过的这份,之后按名字解析时加载器直接复用已装入的模块。
    return LoadLibraryExW(reinterpret_cast<LPCWSTR>(request.providerLibraryPath.utf16()), nullptr,
                          LOAD_WITH_ALTERED_SEARCH_PATH) != nullptr;
#else
    providerLibOut.setFileName(request.providerLibraryPath);
    return providerLibOut.load();
#endif
}

struct DaemonSessionKey {
    int protocol = 0;
    QString modelId;
    QString modelPath;
    QString modelSha256;
    QString runtimePath;
    QString runtimeSha256;
    QString provider;
    int deviceId = 0;
    QString providerLibraryPath;
    QString providerLibrarySha256;
    int threads = 1;
    qint64 modelFileSize = -1;
    qint64 modelMtimeMs = -1;
    qint64 runtimeFileSize = -1;
    qint64 runtimeMtimeMs = -1;

    bool operator==(const DaemonSessionKey&) const = default;
};

struct DaemonSessionSlot {
    DaemonSessionKey key;
    QLibrary providerLibrary;
    std::unique_ptr<Session> session;

    void clear() noexcept {
        session.reset();
        key = {};
    }
};

class StdinLineQueue final {
public:
    StdinLineQueue() {
        m_reader = std::thread([this]() noexcept {
            char buf[8192];
            while (std::fgets(buf, sizeof(buf), stdin) != nullptr) {
                QByteArray line(buf);
                while (!line.isEmpty() && (line.endsWith('\n') || line.endsWith('\r')))
                    line.chop(1);
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_lines.push_back(std::move(line));
                }
                m_cv.notify_one();
            }
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_eof = true;
            }
            m_cv.notify_one();
        });
        m_reader.detach();
    }

    bool popLine(int timeoutMs, QByteArray& outLine) {
        std::unique_lock<std::mutex> lock(m_mutex);
        const bool ready = m_cv.wait_for(
            lock, std::chrono::milliseconds(timeoutMs),
            [this]() { return !m_lines.empty() || m_eof; });
        if (!ready || m_lines.empty()) return false;
        outLine = std::move(m_lines.front());
        m_lines.pop_front();
        return true;
    }

    bool tryPopImmediate(QByteArray& outLine) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_lines.empty()) return false;
        outLine = std::move(m_lines.front());
        m_lines.pop_front();
        return true;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<QByteArray> m_lines;
    bool m_eof = false;
    std::thread m_reader;
};

[[noreturn]] void runDaemonMode(int idleTimeoutMs) {
    StdinLineQueue queue;
    QByteArray gate;
    if (!queue.popLine(std::min(idleTimeoutMs, 15000), gate) || gate != "GO") {
        respond(1, false, "handshake_failed");
        std::_Exit(1);
    }

    DaemonSessionSlot slot;
    for (;;) {
        QByteArray cmd;
        if (!queue.popLine(idleTimeoutMs, cmd)) {
            slot.clear();
            // F-B2: Re-check if a RUN command arrived in stdin while releasing a multi-GiB model slot.
            if (!queue.tryPopImmediate(cmd)) {
                std::fflush(stdout);
                std::_Exit(0);
            }
        }
        if (cmd == "QUIT") {
            slot.clear();
            std::fflush(stdout);
            std::_Exit(0);
        }

        int responseProtocol = 1;
        g_ortDetail.clear();
        try {
            require(cmd.startsWith("RUN ") && cmd.size() > 4, "invalid_arguments");
            const QString reqPath = QString::fromUtf8(cmd.constData() + 4, cmd.size() - 4).trimmed();
            const Request request = readRequest(reqPath, responseProtocol);

            if (request.protocol == 4) {
                // Dual-model OCR releases any cached single-model session first so
                // two model families never coexist inside the Job memory ceiling.
                slot.clear();
                QByteArray detModel = readVerifiedModel(request);
                verifyAsset(request.runtimePath, request.runtimeSha256, kMaxRuntimeBytes);
                QByteArray recModel = readVerifiedBytes(request.recModelPath, request.recModelSha256, kMaxModelBytes);
                const QImage image = readOcrInput(request.inputPath);
                runOcrPipeline(request, image, std::move(detModel), std::move(recModel));
            } else {
                const QFileInfo mInfo(request.modelPath);
                const QFileInfo rInfo(request.runtimePath);
                DaemonSessionKey desired{
                    request.protocol,
                    request.modelId,
                    request.modelPath,
                    request.modelSha256.toLower(),
                    request.runtimePath,
                    request.runtimeSha256.toLower(),
                    request.provider,
                    request.deviceId,
                    request.providerLibraryPath,
                    request.providerLibrarySha256.toLower(),
                    request.threads,
                    mInfo.exists() ? mInfo.size() : -1,
                    mInfo.exists() ? mInfo.lastModified().toMSecsSinceEpoch() : -1,
                    rInfo.exists() ? rInfo.size() : -1,
                    rInfo.exists() ? rInfo.lastModified().toMSecsSinceEpoch() : -1,
                };

                if (!slot.session || !(slot.key == desired) || desired.modelFileSize <= 0 || desired.runtimeFileSize <= 0) {
                    // Release previous OrtSession BEFORE allocating the next one (FM-08).
                    slot.clear();
                    QByteArray model = readVerifiedModel(request);
                    verifyAsset(request.runtimePath, request.runtimeSha256, kMaxRuntimeBytes);
                    if (!request.providerLibraryPath.isEmpty()) {
                        require(loadProviderLibrary(request, slot.providerLibrary), "gpu_unavailable");
                    }
                    const QFileInfo mVerified(request.modelPath);
                    const QFileInfo rVerified(request.runtimePath);
                    desired.modelFileSize = mVerified.size();
                    desired.modelMtimeMs = mVerified.lastModified().toMSecsSinceEpoch();
                    desired.runtimeFileSize = rVerified.size();
                    desired.runtimeMtimeMs = rVerified.lastModified().toMSecsSinceEpoch();
                    slot.session = std::make_unique<Session>(request, std::move(model));
                    slot.key = std::move(desired);
                }

                if (request.protocol == 3) {
                    const QImage image = readRgbaInput(request);
                    const QImage mask = readInpaintingMask(request);
                    writeResult(inpaintWithSession(request, image, mask, *slot.session), request.outputPath);
                } else if (request.protocol == 2) {
                    const QImage image = readRgbaInput(request);
                    writeResult(upscaleWithSession(request, image, *slot.session), request.outputPath);
                } else {
                    const QImage image = readInput(request.inputPath);
                    writeResult(inferWithSession(request, image, *slot.session), request.outputPath);
                }
            }
            respond(responseProtocol, true);
        } catch (const Failure& failure) {
            if (std::strcmp(failure.what(), "memory_limit_exceeded") == 0 ||
                std::strcmp(failure.what(), "allocation_failed") == 0) {
                slot.clear();
            }
            respond(responseProtocol, false, failure.what());
        } catch (const std::bad_alloc&) {
            slot.clear();
            respond(responseProtocol, false, "allocation_failed");
        } catch (...) {
            slot.clear();
            respond(responseProtocol, false, "worker_failed");
        }
    }
}

} // namespace

int main(int argc, char* argv[]) {
    janus::ai::detail::WorkerStartupProbe<> startup;
#ifdef __APPLE__
    startAppleParentExitWatchdog();
#endif
#ifdef JANUS_AI_DELAY_QTGUI_DLL
    const DWORD qtGuiStartupStatus = janus::ai::detail::loadWorkerQtGuiImports();
    if (qtGuiStartupStatus) {
        // Match startup dependency failure: no ready/result, no GO read, no
        // image/model/runtime access. Qt's parent reports CrashExit for this
        // NTSTATUS range, as it does for ordinary loader dependency failures.
        ExitProcess(qtGuiStartupStatus);
    }
#endif
    QCoreApplication application(argc, argv);
    startup.qcoreReady();
    const auto arguments = application.arguments();
    if (arguments.size() >= 2 && arguments[1] == QStringLiteral("--daemon")) {
        int idleTimeoutMs = 60000;
        if (arguments.size() == 4 && arguments[2] == QStringLiteral("--idle-timeout-ms")) {
            bool ok = false;
            const int parsed = arguments[3].toInt(&ok);
            if (!ok || parsed < 50 || parsed > 300000) {
                respond(1, false, "invalid_arguments");
                return 1;
            }
            idleTimeoutMs = parsed;
        } else if (arguments.size() != 2) {
            respond(1, false, "invalid_arguments");
            return 1;
        }
        runDaemonMode(idleTimeoutMs);
    }
    janus::base::PerfSession diagnostics("ai-worker");
    startup.perfReady();
    janus::base::PerfScope trace("ai.worker_main", janus::base::perfNewContext());
    startup.publish(trace.context(), diagnostics.started());
    trace.outcome("failed");
    int responseProtocol = 1;
    try {
        require(arguments.size() == 3 && arguments[1] == QStringLiteral("--request"),
                "invalid_arguments");
        // Parent sends GO only after binding the child to a memory-limited job.
        // No model or runtime is opened/loaded before this gate.
        QFile input;
        require(input.open(stdin, QIODevice::ReadOnly), "handshake_failed");
        const QByteArray gate = input.readLine(16);
        require(gate == "GO\n" || gate == "GO\r\n", "handshake_failed");
        const Request request = readRequest(arguments[2], responseProtocol);
        QByteArray model = readVerifiedModel(request);
        verifyAsset(request.runtimePath, request.runtimeSha256, kMaxRuntimeBytes);
        QLibrary providerLibrary;
        if (!request.providerLibraryPath.isEmpty()) {
            require(loadProviderLibrary(request, providerLibrary), "gpu_unavailable");
        }
        if (request.protocol == 4) {
            QByteArray recModel = readVerifiedBytes(request.recModelPath, request.recModelSha256, kMaxModelBytes);
            const QImage image = readOcrInput(request.inputPath);
            runOcrPipeline(request, image, std::move(model), std::move(recModel));
        } else if (request.protocol == 3) {
            const QImage image = readRgbaInput(request);
            const QImage mask = readInpaintingMask(request);
            writeResult(inpaint(request, image, mask, std::move(model)), request.outputPath);
        } else if (request.protocol == 2) {
            const QImage image = readRgbaInput(request);
            writeResult(upscale(request, image, std::move(model)), request.outputPath);
        } else {
            const QImage image = readInput(request.inputPath);
            writeResult(infer(request, image, std::move(model)), request.outputPath);
        }
        respond(responseProtocol, true);
        trace.outcome("ok");
        return 0;
    } catch (const Failure& failure) {
        respond(responseProtocol, false, failure.what());
    } catch (const std::bad_alloc&) {
        respond(responseProtocol, false, "allocation_failed");
    } catch (...) {
        respond(responseProtocol, false, "worker_failed");
    }
    return 1;
}
