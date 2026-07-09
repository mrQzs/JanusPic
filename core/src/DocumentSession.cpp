#include "DocumentSession.h"

#include <algorithm>

#include "janus/base/Logger.h"
#include "janus/core/Precision.h"
#include "janus/plugin/EventBus.h"

#include <QElapsedTimer>
#include <QVariantMap>

namespace janus::core {

namespace { constexpr auto kLogCat = "janus.core.document"; }

DocumentSession::DocumentSession(IImageSourceRegistry*     registry,
                                 janus::plugin::IEventBus* bus,
                                 janus::base::ILogger*     logger,
                                 bool                      precisionPipeline)
    : m_registry(registry), m_bus(bus), m_logger(logger),
      m_precisionPipeline(precisionPipeline) {
    m_pool.setMaxThreadCount(2);   // 当前图 + 预读
}

DocumentSession::~DocumentSession() {
    m_pool.clear();
    m_pool.waitForDone();
}

QImage DocumentSession::decode(const QString& path) const {
    if (!m_registry) return {};
    auto stream = m_registry->open(path);
    if (!stream) return {};
    QImage img = stream->readFrame(0);
    // 16d 逃生舱(设计 D2):edit/precisionPipeline=false 时全链降 8——
    // 高位深帧在会话出口即钳回现状路径。构造时一次读定(A6 先例:
    // IConfigStore 跨解码线程读不安全),重启生效;m_precisionPipeline
    // 构造后只读,worker 线程访问安全。
    if (!m_precisionPipeline && isDeepColor(img))
        img = img.convertToFormat(QImage::Format_ARGB32);
    return img;
}

void DocumentSession::requestDecode(const QString& path) {
    if (path.isEmpty()) return;
    if (m_cache.contains(path) || m_inFlight.contains(path)) return;
    m_inFlight.insert(path);
    const QString p = path;
    const int gen = m_generation.value(path, 0);
    m_pool.start([this, p, gen]() {
        m_stats.decodeStarted.fetch_add(1, std::memory_order_relaxed);
        QElapsedTimer timer;
        timer.start();
        const QImage img = decode(p);
        const qint64 ms = timer.elapsed();
        m_stats.decodeFinished.fetch_add(1, std::memory_order_relaxed);
        m_stats.decodeMsLast.store(ms, std::memory_order_relaxed);
        // CAS 循环:并发 worker 下 max 不丢更新。
        qint64 prevMax = m_stats.decodeMsMax.load(std::memory_order_relaxed);
        while (ms > prevMax &&
               !m_stats.decodeMsMax.compare_exchange_weak(prevMax, ms, std::memory_order_relaxed)) {}
        QMetaObject::invokeMethod(this, [this, p, img, gen]() { onFrameReady(p, img, gen); },
                                  Qt::QueuedConnection);
    });
}

void DocumentSession::onFrameReady(const QString& path, const QImage& img, int generation) {
    // 文件在解码期间被 invalidate（重写）：本结果是旧字节解出的陈旧帧，
    // 整体丢弃，且不得清掉新一代飞行标记。
    if (generation != m_generation.value(path, 0)) {
        m_stats.staleDropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    m_inFlight.remove(path);
    if (!img.isNull()) m_cache.put(path, img);

    if (path != m_currentPath) return;   // 预读 / 陈旧结果：静默

    if (img.isNull()) {
        if (m_logger) m_logger->warn(kLogCat, QStringLiteral("decode failed: %1").arg(path));
        if (m_bus)
            m_bus->publish(topics::kDocumentError,
                           {{QStringLiteral("path"), path},
                            {QStringLiteral("message"), QStringLiteral("decode failed")}});
        return;
    }
    m_currentImage = img;
    if (m_logger) m_logger->info(kLogCat, QStringLiteral("opened %1").arg(path));
    if (m_bus) m_bus->publish(topics::kDocumentOpened, {{QStringLiteral("path"), path}});
}

bool DocumentSession::open(const QString& filePath) {
    if (filePath.isEmpty() || !m_registry) return false;
    m_currentPath = filePath;

    if (const QImage cached = m_cache.get(filePath); !cached.isNull()) {
        m_stats.cacheHit.fetch_add(1, std::memory_order_relaxed);
        m_currentImage = cached;
        if (m_bus) m_bus->publish(topics::kDocumentOpened, {{QStringLiteral("path"), filePath}});
        return true;
    }

    m_stats.cacheMiss.fetch_add(1, std::memory_order_relaxed);
    m_currentImage = QImage();
    if (m_bus) m_bus->publish(topics::kDocumentLoading, {{QStringLiteral("path"), filePath}});
    requestDecode(filePath);
    return true;
}

void DocumentSession::invalidate(const QString& filePath) {
    if (filePath.isEmpty()) return;
    ++m_generation[filePath];        // 飞行中的旧解码按代丢弃
    m_inFlight.remove(filePath);     // 允许随后的 open 立即发起新解码
    m_cache.remove(filePath);
}

void DocumentSession::prefetch(const QStringList& paths) {
    for (const QString& p : paths) requestDecode(p);
}

void DocumentSession::setDecodeThreads(int n) {
    // A6:1..16 防误配(0/负值会瘫痪解码,过大无益)。运行中调整仅
    // 影响后续任务的并发上限,在飞任务不受影响。
    m_pool.setMaxThreadCount(std::clamp(n, 1, 16));
}

void DocumentSession::setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) {
    m_cache.setBudget(maxBytes, maxEntryBytes);
}

void DocumentSession::close() {
    if (!isOpen()) return;
    m_currentPath.clear();
    m_currentImage = QImage();
    if (m_bus) m_bus->publish(topics::kDocumentClosed, {});
}

}  // namespace janus::core
