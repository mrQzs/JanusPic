#include "BatchRunCoordinator.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageMetadata.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QtConcurrentRun>

#include <algorithm>

BatchRunCoordinator::BatchRunCoordinator(QObject* parent) : QObject(parent) {
    m_workerPool.setMaxThreadCount(1);
    m_workerPool.setExpiryTimeout(-1);
    m_workWatcher = new QFutureWatcher<batch_internal::WorkResult>(this);
    connect(m_workWatcher, &QFutureWatcher<batch_internal::WorkResult>::finished, this, [this] {
        if (!m_workWatcher->future().isValid()) return;
        emit workFinished(m_workWatcher->result());
    });
}

batch_internal::WorkResult BatchRunCoordinator::runOne(batch_internal::RunJob job) {
    using batch_internal::WorkResult;
    using batch_internal::WorkState;
    const int index = job.index;
    const QString& path = job.path;
    const auto& steps = job.steps;
    const auto& svc = job.services;
    auto& spec = job.spec;
    const auto& cancelled = job.cancelled;
    const auto wasCancelled = [&] {
        return cancelled && cancelled->load(std::memory_order_acquire);
    };
    if (wasCancelled())
        return {index, WorkState::Cancelled, qtTrId("任务已取消"), {}};

    const auto process = [&]() -> WorkResult {
        janus::base::HeavyWorkPermit permit;
        if (wasCancelled())
            return {index, WorkState::Cancelled, qtTrId("任务已取消"), {}};

        QImage src;
        if (job.sources) {
            if (auto stream = job.sources->open(path)) src = stream->readFrame(0);
        }
        if (wasCancelled())
            return {index, WorkState::Cancelled, qtTrId("任务已取消"), {}};
        if (src.isNull())
            return {index, WorkState::Err, qtTrId("无法解码：图像数据不完整。原文件没有被改动。"), {}};

        const auto meta = janus::core::readImageMetadata(path);
        const QString caption = batch_internal::formatBatchExifCaption(meta);
        const QImage out = batch_engine::applyPipeline(
            src, steps, svc, meta.orientation, caption, cancelled.get());
        if (wasCancelled())
            return {index, WorkState::Cancelled, qtTrId("任务已取消"), {}};
        if (out.isNull())
            return {index, WorkState::Err, qtTrId("流水线失败"), {}};

        if (job.keepSubdirs && !job.commonRoot.isEmpty()) {
            const QString rel = QDir(job.commonRoot).relativeFilePath(
                QFileInfo(path).absolutePath());
            if (!rel.isEmpty() && rel != QStringLiteral(".")) {
                spec.dir = QDir(spec.dir).absoluteFilePath(rel);
                if (!QDir().mkpath(spec.dir))
                    return {index, WorkState::Err, qtTrId("无法创建输出子目录"), {}};
            }
        }
        if (spec.format == QStringLiteral("jpg") && out.hasAlphaChannel()
            && src.hasAlphaChannel() && !src.isNull()) {
            bool transparent = false;
            for (int y = 0; y < src.height() && !transparent; y += std::max(1, src.height() / 64)) {
                for (int x = 0; x < src.width(); x += std::max(1, src.width() / 64)) {
                    if (qAlpha(src.pixel(x, y)) < 250) { transparent = true; break; }
                }
            }
            if (transparent) {
                return {index, WorkState::Skip,
                        qtTrId("目标格式 JPG 不支持透明背景。改用 PNG / WebP 输出可保留透明。"), {}};
            }
        }
        bool skipped = false;
        QString note;
        const QString written = batch_engine::writeOutput(
            out, path, spec, job.seq, job.presetName, &skipped, &note);
        if (!written.isEmpty()) {
            return {index, WorkState::Done,
                    note.isEmpty() ? written : written + QStringLiteral(" · ") + note,
                    written};
        }
        if (skipped) {
            return {index, WorkState::Skip,
                    note.isEmpty() ? qtTrId("同名冲突 · 跳过") : note, {}};
        }
        return {index, WorkState::Err,
                note.isEmpty() ? qtTrId("写盘失败") : note, {}};
    };
    try {
        return process();
    } catch (...) {
        return {index, WorkState::Err, qtTrId("处理异常"), {}};
    }
}

BatchRunCoordinator::PrepareOutcome BatchRunCoordinator::prepareRun(
    janus::core::ICoreContext* ctx,
    const QVector<batch_engine::Step>& steps,
    const batch_engine::Services& svc,
    const batch_engine::OutputSpec& spec,
    const QString& currentFormat) {
    PrepareOutcome out;
    bool hasTransparentMatting = false;
    for (const auto& step : steps) {
        if (step.enabled && step.type == batch_engine::StepType::RemoveBackground) {
            hasTransparentMatting = true;
            break;
        }
    }

    if (hasTransparentMatting && currentFormat == QStringLiteral("jpg"))
        out.forcePngFormat = true;

    if (hasTransparentMatting && !svc.matting) {
        out.errorText = qtTrId("抠图服务不可用 · 请确认背景移除插件已启用");
        return out;
    }

    if (spec.dir.isEmpty() || !QDir().mkpath(spec.dir)) {
        out.errorText = qtTrId("输出位置无效 · 请先选择输出文件夹");
        return out;
    }
    if (auto* cfg = ctx ? ctx->config() : nullptr)
        cfg->set(QStringLiteral("batch/lastOutputDir"), spec.dir);

    m_runSteps = steps;
    m_runServices = svc;
    m_runSpec = spec;
    if (out.forcePngFormat) m_runSpec.format = QStringLiteral("png");
    m_runSources = ctx ? ctx->imageSources() : nullptr;
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    m_seq = 0;
    out.ok = true;
    return out;
}

void BatchRunCoordinator::startBatch(bool keepSubdirs,
                                     const QString& commonRoot,
                                     const QString& presetName) {
    m_running = true;
    m_cancelRequested = false;
    m_cursor = 0;
    m_okCount = m_skipCount = m_failCount = 0;
    m_runDone = 0;
    m_runEtaSeconds = -1;
    m_runKeepSubdirs = keepSubdirs;
    m_runCommonRoot = commonRoot;
    m_runPresetName = presetName;
    m_elapsed.start();
}

void BatchRunCoordinator::submitBatchItem(int index, const QString& path) {
    m_runCurrent = QFileInfo(path).fileName();

    batch_internal::RunJob job;
    job.index = index;
    job.path = path;
    job.seq = ++m_seq;
    job.steps = m_runSteps;
    job.services = m_runServices;
    job.spec = m_runSpec;
    job.commonRoot = m_runCommonRoot;
    job.keepSubdirs = m_runKeepSubdirs;
    job.sources = m_runSources;
    job.cancelled = m_cancelFlag;
    job.presetName = m_runPresetName;
    m_workWatcher->setFuture(QtConcurrent::run(&m_workerPool, [job]() { return runOne(job); }));
}

void BatchRunCoordinator::submitWatchJob(const QString& path,
                                         const QString& presetName,
                                         QFutureWatcher<batch_internal::WorkResult>* watcher) {
    if (!watcher) return;
    batch_internal::RunJob job;
    job.path = path;
    job.seq = ++m_seq;
    job.steps = m_runSteps;
    job.services = m_runServices;
    job.spec = m_runSpec;
    job.sources = m_runSources;
    job.cancelled = m_cancelFlag;
    job.presetName = presetName;
    watcher->setProperty("watchPath", path);
    watcher->setFuture(QtConcurrent::run(&m_workerPool, [job]() { return runOne(job); }));
}

void BatchRunCoordinator::requestCancel() {
    if (!m_running || m_cancelRequested) return;
    m_cancelRequested = true;
    cancelFlag();
}

void BatchRunCoordinator::recordOutcome(const batch_internal::WorkResult& result, int queueSize) {
    switch (result.state) {
    case batch_internal::WorkState::Done:      ++m_okCount; break;
    case batch_internal::WorkState::Err:       ++m_failCount; break;
    case batch_internal::WorkState::Skip:      ++m_skipCount; break;
    case batch_internal::WorkState::Cancelled: break;
    }
    const int done = result.index + 1;
    m_runDone = done;
    const int remain = queueSize - done;
    if (remain > 0 && m_elapsed.elapsed() > 0 && !m_cancelRequested && done > 0) {
        const qint64 eta = m_elapsed.elapsed() / done * remain;
        m_runEtaSeconds = int((eta + 999) / 1000);
    } else {
        m_runEtaSeconds = -1;
    }
}

qint64 BatchRunCoordinator::finishBatch() {
    m_running = false;
    m_lastRunMs = m_elapsed.elapsed();
    return m_lastRunMs;
}

void BatchRunCoordinator::clearWatchRunScope() {
    m_runKeepSubdirs = false;
    m_runCommonRoot.clear();
}

void BatchRunCoordinator::cancelFlag() {
    if (m_cancelFlag) m_cancelFlag->store(true, std::memory_order_release);
}

void BatchRunCoordinator::disconnectWatchers() {
    if (m_workWatcher) disconnect(m_workWatcher, nullptr, this, nullptr);
}

void BatchRunCoordinator::clearPool() {
    m_workerPool.clear();
}

void BatchRunCoordinator::waitForDone() {
    m_workerPool.waitForDone();
}
