#include "BatchThumbLoader.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"

#include <QFutureWatcher>
#include <QModelIndex>
#include <QScrollBar>
#include <QTimer>
#include <QTreeWidget>
#include <QtConcurrentRun>

#include <algorithm>

namespace {
constexpr int kThumbW = 64;
constexpr int kThumbH = 48;
}  // namespace

BatchThumbLoader::BatchThumbLoader(QObject* parent) : QObject(parent) {
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(60);
    connect(m_timer, &QTimer::timeout, this, &BatchThumbLoader::requestTriggered);
}

QImage BatchThumbLoader::cached(const QString& path) const {
    const auto it = m_thumbs.constFind(path);
    return (it != m_thumbs.constEnd() && !it->isNull()) ? *it : QImage();
}

void BatchThumbLoader::schedule() {
    if (m_timer) m_timer->start();
}

void BatchThumbLoader::requestVisible(QTreeWidget* queueList,
                                      const QVector<batch_internal::QueueItem>& queue,
                                      janus::core::IImageSourceRegistry* sources,
                                      bool closeWhenIdle) {
    if (!queueList || queue.isEmpty() || closeWhenIdle) return;
    const QRect vp = queueList->viewport()->rect();
    const QModelIndex top = queueList->indexAt(vp.topLeft());
    const int first = top.isValid() ? top.row() : 0;
    const int perPage = std::max(1, vp.height() / 38);
    const int last = std::min(int(queue.size()) - 1, first + perPage * 2);
    QStringList todo;
    for (int i = first; i <= last; ++i) {
        const QString& path = queue[i].path;
        if (!m_thumbs.contains(path) && !m_pending.contains(path)) todo << path;
    }
    if (todo.isEmpty()) return;
    for (const QString& p : std::as_const(todo)) m_pending.insert(p);
    const auto cancelFlag = m_cancel;
    using Thumbs = QVector<QPair<QString, QImage>>;
    auto* watcher = new QFutureWatcher<Thumbs>(this);
    m_watchers.append(watcher);
    connect(watcher, &QFutureWatcher<Thumbs>::finished, this, [this, watcher]() {
        m_watchers.removeAll(watcher);
        const Thumbs result = watcher->result();
        watcher->deleteLater();
        for (const auto& [path, image] : result) {
            m_pending.remove(path);
            m_thumbs.insert(path, image);
        }
        emit batchDecoded(result);
        emit idleCheckRequested();
    });
    watcher->setFuture(QtConcurrent::run(&m_pool, [sources, todo, cancelFlag]() {
        Thumbs out;
        for (const QString& path : todo) {
            if (cancelFlag->load(std::memory_order_acquire)) break;
            QImage img;
            try {
                janus::base::HeavyWorkPermit permit;
                if (sources) {
                    if (auto stream = sources->open(path))
                        img = stream->readFrameScaled(0, QSize(kThumbW, kThumbH));
                }
            } catch (...) {
            }
            out.push_back({path, img});
        }
        return out;
    }));
}

void BatchThumbLoader::cancel() {
    if (m_cancel) m_cancel->store(true, std::memory_order_release);
}

void BatchThumbLoader::disconnectWatchers() {
    for (auto* watcher : std::as_const(m_watchers))
        disconnect(watcher, nullptr, this, nullptr);
}

void BatchThumbLoader::clearPool() {
    m_pool.clear();
}

void BatchThumbLoader::waitForDone() {
    m_pool.waitForDone();
}
