#include "BatchPreviewController.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"

#include <QTimer>
#include <QtConcurrentRun>

BatchPreviewController::BatchPreviewController(QObject* parent) : QObject(parent) {
    m_generation = std::make_shared<std::atomic<quint64>>(0);
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(200);
    connect(m_timer, &QTimer::timeout, this, &BatchPreviewController::updateRequested);
}

void BatchPreviewController::schedule(bool closeWhenIdle) {
    if (closeWhenIdle) return;
    invalidate();
    if (m_timer) m_timer->start();
}

void BatchPreviewController::invalidate() {
    if (m_generation) m_generation->fetch_add(1, std::memory_order_acq_rel);
}

quint64 BatchPreviewController::currentGeneration() const {
    return m_generation ? m_generation->load(std::memory_order_acquire) : 0;
}

void BatchPreviewController::cacheMetadata(const QString& path, const janus::core::ImageMetadata& meta) {
    m_metaPath = path;
    m_meta = meta;
}

void BatchPreviewController::startUpdate(const QString& path,
                                         const QVector<batch_engine::Step>& steps,
                                         const batch_engine::Services& svc,
                                         janus::core::IImageSourceRegistry* sources) {
    const quint64 generation = currentGeneration();
    const auto token = m_generation;
    const bool metadataCached = m_metaPath == path;
    const auto cachedMetadata = m_meta;

    auto* watcher = new QFutureWatcher<batch_internal::PreviewResult>(this);
    m_watchers.push_back(watcher);
    connect(watcher, &QFutureWatcher<batch_internal::PreviewResult>::finished,
            this, [this, watcher, steps]() {
        const batch_internal::PreviewResult result = watcher->result();
        m_watchers.removeAll(watcher);
        watcher->deleteLater();
        emit previewFinished(result, steps);
        emit idleCheckRequested();
    });

    watcher->setFuture(QtConcurrent::run(
        &m_pool,
        [sources, path, steps, svc, token, generation, metadataCached, cachedMetadata]() {
            batch_internal::PreviewResult result;
            result.generation = generation;
            result.path = path;
            if (token->load(std::memory_order_acquire) != generation) return result;
            const auto generate = [&]() -> batch_internal::PreviewResult {
                janus::base::HeavyWorkPermit permit;
                if (token->load(std::memory_order_acquire) != generation)
                    return result;
                if (sources) {
                    if (auto stream = sources->open(path)) {
                        result.sourceSize = stream->size();
                        result.before = stream->readFrameScaled(0, QSize(160, 120));
                    }
                }
                if (result.before.isNull()
                    || token->load(std::memory_order_acquire) != generation)
                    return result;
                result.metadata = metadataCached
                    ? cachedMetadata : janus::core::readImageMetadata(path);
                const QString caption = batch_internal::formatBatchExifCaption(result.metadata);
                result.after = batch_engine::applyPipeline(
                    result.before, steps, svc, result.metadata.orientation, caption);
                return result;
            };
            try {
                return generate();
            } catch (...) {
                result.before = QImage();
                result.after = QImage();
                return result;
            }
        }));
}

void BatchPreviewController::disconnectWatchers() {
    for (auto* watcher : std::as_const(m_watchers))
        disconnect(watcher, nullptr, this, nullptr);
}

void BatchPreviewController::clearPool() {
    m_pool.clear();
}

void BatchPreviewController::waitForDone() {
    m_pool.waitForDone();
}
