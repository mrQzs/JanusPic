#include "ResizeExportWorker.h"

#include "janus/base/ThreadPoolTuning.h"
#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QImageWriter>
#include <QPainter>
#include <QTemporaryFile>
#include <QtConcurrentRun>

namespace resize_export {
namespace {
bool isCancelled(const CancelToken& token) {
    return token && token->load(std::memory_order_relaxed);
}
}

QImage flattenForFormat(const QImage& source, const QString& format) {
    if ((format != QLatin1String("jpg") && format != QLatin1String("webp"))
        || !source.hasAlphaChannel()) return source;
    QImage flat(source.size(), QImage::Format_RGB32);
    if (flat.isNull()) return {};
    flat.fill(Qt::white);
    QPainter painter(&flat);
    painter.drawImage(0, 0, source);
    painter.end();
    flat.setDotsPerMeterX(source.dotsPerMeterX());
    flat.setDotsPerMeterY(source.dotsPerMeterY());
    flat.setColorSpace(source.colorSpace());
    return flat;
}

QString validate(const Parameters& parameters) {
    if (parameters.source.isNull() || parameters.target.isEmpty())
        return qtTrId("没有可导出的图像。");
    if (!QImageWriter::supportedImageFormats().contains(parameters.format.toLatin1()))
        return qtTrId("当前环境不支持此导出格式。");
    constexpr qint64 kMaxPixels = 64'000'000;
    constexpr qint64 kMaxWorkingBytes = 768 * 1024 * 1024;
    const qint64 pixels = qint64(parameters.target.width()) * parameters.target.height();
    // Include the retained source, premultiplied conversion, resized image,
    // format/color conversions and codec/resampling scratch. Reject before
    // allocation; do not silently resize or use a lower-quality encoding.
    const qint64 bytesPerPixel = parameters.source.depth() > 32 ? 32 : 16;
    const qint64 estimated = parameters.source.sizeInBytes() * 2
        + pixels * bytesPerPixel + 64 * 1024 * 1024;
    if (pixels > kMaxPixels || estimated > kMaxWorkingBytes)
        return qtTrId("尺寸超过安全导出预算（6400 万像素／768 MiB 工作内存），请减小尺寸。");
    return {};
}

Result encode(const Parameters& parameters, const CancelToken& cancelled) {
    Result result;
    result.error = validate(parameters);
    if (!result.error.isEmpty() || isCancelled(cancelled)) return result;
    try {
        janus::base::CancelableHeavyWorkPermit permit(cancelled.get());
        if (!permit.acquired() || isCancelled(cancelled)) return {};
        QImage output = resize_engine::resize(parameters.source, parameters.target,
                                              parameters.algorithm);
        if (isCancelled(cancelled)) return {};
        if (output.isNull()) return {{}, qtTrId("无法分配缩放图像，请减小尺寸。")};
        // The resampling kernel returns pixels without image metadata. Restore
        // the source profile before conversion rather than mislabeling its RGB.
        output.setColorSpace(parameters.source.colorSpace());
        const int dpm = parameters.dpi > 0 ? qRound(parameters.dpi / 0.0254) : 0;
        output.setDotsPerMeterX(dpm > 0 ? dpm : parameters.source.dotsPerMeterX());
        output.setDotsPerMeterY(dpm > 0 ? dpm : parameters.source.dotsPerMeterY());
        if (parameters.srgb) {
            if (output.colorSpace().isValid()) output.convertToColorSpace(QColorSpace::SRgb);
            else output.setColorSpace(QColorSpace::SRgb);
        }
        output = flattenForFormat(output, parameters.format);
        if (output.isNull()) return {{}, qtTrId("无法分配导出图像，请减小尺寸。")};
        if (isCancelled(cancelled)) return {};
        auto file = std::make_unique<QTemporaryFile>(
            QDir::tempPath() + QStringLiteral("/janus-resize-XXXXXX.tmp"));
        if (!file->open()) return {{}, file->errorString()};
        {
            QImageWriter writer(file.get(), parameters.format.toLatin1());
            if (parameters.format != QLatin1String("png")) writer.setQuality(parameters.quality);
            if (!writer.write(output)) return {{}, writer.errorString()};
        }
        if (isCancelled(cancelled)) return {};
        result.artifact = EncodedArtifact::adopt(parameters.format, std::move(file), &result.error);
    } catch (...) {
        result.error = qtTrId("导出准备失败，可能没有足够的内存或临时磁盘空间。");
    }
    return result;
}

Worker::Worker(QThreadPool* pool) : m_pool(pool) {}
Worker::~Worker() { cancelAndWait(); }

void Worker::request(Parameters parameters, CancelToken cancelled, QObject* receiver,
                     std::function<void(Result)> completion) {
    if (!cancelled) cancelled = std::make_shared<std::atomic_bool>(false);
    if (m_activeCancel) m_activeCancel->store(true, std::memory_order_relaxed);
    if (m_pending) m_pending->cancelled->store(true, std::memory_order_relaxed);
    janus::base::wakeHeavyWorkWaiters();
    m_pending = Request{std::move(parameters), std::move(cancelled), receiver,
                        std::move(completion)};
    launchPending();
}

void Worker::launchPending() {
    if (m_watcher || !m_pending) return;
    Request request = std::move(*m_pending);
    m_pending.reset();
    if (!request.receiver || isCancelled(request.cancelled)) return;
    m_activeCancel = request.cancelled;
    auto* watcher = new QFutureWatcher<Result>(this);
    m_watcher = watcher;
    const auto parameters = request.parameters;
    const auto cancelled = request.cancelled;
    connect(watcher, &QFutureWatcher<Result>::finished, this,
            [this, watcher, request = std::move(request)]() mutable {
        Result result;
        try { result = watcher->future().takeResult(); } catch (...) {
            result.error = qtTrId("导出准备失败，可能没有足够的内存或临时磁盘空间。");
        }
        m_watcher = nullptr;
        m_activeCancel.reset();
        watcher->deleteLater();
        if (request.receiver && !isCancelled(request.cancelled))
            request.completion(std::move(result));
        launchPending();
    });
    watcher->setFuture(QtConcurrent::run(m_pool, [parameters, cancelled] {
        return encode(parameters, cancelled);
    }));
}

void Worker::cancelAndWait() {
    if (m_activeCancel) m_activeCancel->store(true, std::memory_order_relaxed);
    if (m_pending) m_pending->cancelled->store(true, std::memory_order_relaxed);
    janus::base::wakeHeavyWorkWaiters();
    m_pending.reset();
    if (m_watcher) {
        disconnect(m_watcher, nullptr, this, nullptr);
        m_watcher->waitForFinished();
        delete m_watcher;
        m_watcher = nullptr;
    }
    m_activeCancel.reset();
}

Result Worker::buildNow(const Parameters& parameters) {
    cancelAndWait();
    return encode(parameters);
}
} // namespace resize_export
