#pragma once

#include "BatchTypes.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <memory>

namespace janus::core {
class ICoreContext;
class IImageSourceRegistry;
}

class BatchRunCoordinator final : public QObject {
    Q_OBJECT
public:
    struct PrepareOutcome {
        bool ok = false;
        bool forcePngFormat = false;
        QString errorText;
    };

    explicit BatchRunCoordinator(QObject* parent = nullptr);

    static batch_internal::WorkResult runOne(batch_internal::RunJob job);

    PrepareOutcome prepareRun(janus::core::ICoreContext* ctx,
                              const QVector<batch_engine::Step>& steps,
                              const batch_engine::Services& svc,
                              const batch_engine::OutputSpec& spec,
                              const QString& currentFormat);

    void startBatch(bool keepSubdirs, const QString& commonRoot, const QString& presetName);
    void submitBatchItem(int index, const QString& path);
    void submitWatchJob(const QString& path,
                        const QString& presetName,
                        QFutureWatcher<batch_internal::WorkResult>* watcher);

    bool running() const { return m_running; }
    void markStopped() { m_running = false; }
    bool cancelRequested() const { return m_cancelRequested; }
    void requestCancel();

    int cursor() const { return m_cursor; }
    int advanceCursor() { return m_cursor++; }
    int okCount() const { return m_okCount; }
    int skipCount() const { return m_skipCount; }
    int failCount() const { return m_failCount; }
    int runDone() const { return m_runDone; }
    int runEtaSeconds() const { return m_runEtaSeconds; }
    const QString& runCurrent() const { return m_runCurrent; }
    qint64 lastRunMs() const { return m_lastRunMs; }

    const QVector<batch_engine::Step>& frozenSteps() const { return m_runSteps; }
    const batch_engine::Services& frozenServices() const { return m_runServices; }
    const batch_engine::OutputSpec& frozenSpec() const { return m_runSpec; }
    janus::core::IImageSourceRegistry* frozenSources() const { return m_runSources; }

    void recordOutcome(const batch_internal::WorkResult& result, int queueSize);
    qint64 finishBatch();
    void clearWatchRunScope();

    void cancelFlag();
    void disconnectWatchers();
    void clearPool();
    void waitForDone();

signals:
    void workFinished(const batch_internal::WorkResult& result);

private:
    QThreadPool m_workerPool;
    QFutureWatcher<batch_internal::WorkResult>* m_workWatcher = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancelFlag;

    bool m_running = false;
    bool m_cancelRequested = false;
    int m_cursor = 0;
    int m_okCount = 0;
    int m_skipCount = 0;
    int m_failCount = 0;
    int m_runDone = 0;
    int m_runEtaSeconds = -1;
    QString m_runCurrent;
    int m_seq = 0;
    qint64 m_lastRunMs = 0;
    QElapsedTimer m_elapsed;

    QVector<batch_engine::Step> m_runSteps;
    batch_engine::Services m_runServices;
    batch_engine::OutputSpec m_runSpec;
    bool m_runKeepSubdirs = false;
    QString m_runCommonRoot;
    QString m_runPresetName;
    janus::core::IImageSourceRegistry* m_runSources = nullptr;
};
