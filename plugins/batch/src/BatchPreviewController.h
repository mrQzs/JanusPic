#pragma once

#include "BatchTypes.h"

#include "janus/core/ImageMetadata.h"

#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <memory>

class QTimer;

namespace janus::core {
class IImageSourceRegistry;
}

class BatchPreviewController final : public QObject {
    Q_OBJECT
public:
    explicit BatchPreviewController(QObject* parent = nullptr);

    void schedule(bool closeWhenIdle);
    void invalidate();
    void startUpdate(const QString& path,
                     const QVector<batch_engine::Step>& steps,
                     const batch_engine::Services& svc,
                     janus::core::IImageSourceRegistry* sources);

    quint64 currentGeneration() const;
    bool hasPending() const { return !m_watchers.isEmpty(); }
    void cacheMetadata(const QString& path, const janus::core::ImageMetadata& meta);

    void disconnectWatchers();
    void clearPool();
    void waitForDone();

signals:
    void updateRequested();
    void previewFinished(const batch_internal::PreviewResult& result,
                         const QVector<batch_engine::Step>& steps);
    void idleCheckRequested();

private:
    QTimer* m_timer = nullptr;
    QString m_metaPath;
    janus::core::ImageMetadata m_meta;
    QThreadPool m_pool;
    QList<QFutureWatcher<batch_internal::PreviewResult>*> m_watchers;
    std::shared_ptr<std::atomic<quint64>> m_generation;
};
