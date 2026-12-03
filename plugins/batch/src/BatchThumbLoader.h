#pragma once

#include "BatchTypes.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPair>
#include <QSet>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <memory>

class QFutureWatcherBase;
class QTimer;
class QTreeWidget;

namespace janus::core {
class IImageSourceRegistry;
}

class BatchThumbLoader final : public QObject {
    Q_OBJECT
public:
    explicit BatchThumbLoader(QObject* parent = nullptr);

    QImage cached(const QString& path) const;
    void schedule();
    void requestVisible(QTreeWidget* queueList,
                        const QVector<batch_internal::QueueItem>& queue,
                        janus::core::IImageSourceRegistry* sources,
                        bool closeWhenIdle);

    void cancel();
    void disconnectWatchers();
    void clearPool();
    void waitForDone();
    bool hasPending() const { return !m_watchers.isEmpty(); }

signals:
    void requestTriggered();
    void batchDecoded(const QVector<QPair<QString, QImage>>& items);
    void idleCheckRequested();

private:
    QThreadPool m_pool;
    QHash<QString, QImage> m_thumbs;
    QSet<QString> m_pending;
    QList<QFutureWatcherBase*> m_watchers;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QTimer* m_timer = nullptr;
};
