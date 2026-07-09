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

void DocumentSession::requestDecode(const QString& path, DecodeClass cls) {
    if (path.isEmpty()) return;
    // 在飞去重:Prefetch 在飞时 Current 到达沿用共享解码(结果回投走当前
    // 路径分支正常发 opened,实测无双解码);运行中任务无法升优先级,队列
    // 短(≤reach+1)可接受——设计 R1 §4 取舍。
    if (m_cache.contains(path) || m_inFlight.contains(path)) return;
    // R1/T4.1 复核(中):预读同样尊重负缓存——好/坏混排目录中邻居预读
    // 不反复重走已知坏文件的解码链(静默跳过,不发事件;Current 类由
    // open() 负责同步发 error,不会走到这里)。
    if (cls == DecodeClass::Prefetch) {
        if (const auto it = m_failCache.constFind(path);
            it != m_failCache.constEnd() && !it->ttl.hasExpired() &&
            it->gen == m_generation.value(path, 0))
            return;
    }
    const quint64 navGen = m_navGeneration.load(std::memory_order_relaxed);
    m_inFlight.insert(path, {cls, navGen});
    const QString p = path;
    const int gen = m_generation.value(path, 0);
    m_pool.start([this, p, gen, navGen, cls]() {
        // R1/T3.2 软取消:仅 Current 检查导航代际——开跑时用户已切走则整体
        // 放弃(不白跑解码);in-flight 是 GUI 线程数据,经回投清理。
        if (cls == DecodeClass::Current &&
            navGen != m_navGeneration.load(std::memory_order_relaxed)) {
            m_stats.skipped.fetch_add(1, std::memory_order_relaxed);
            QMetaObject::invokeMethod(this, [this, p, navGen]() { onFrameSkipped(p, navGen); },
                                      Qt::QueuedConnection);
            return;
        }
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
    }, cls == DecodeClass::Current ? 1 : 0);   // Current 插队(QThreadPool priority)
}

// R1/T3.2:软取消回投——按 navGen 匹配才清飞行标记(Codex 复核中级项:
// 无条件 remove 会误删「invalidate 后同路径重开」的新一代条目并重复补提,
// 造成双解码双 opened);匹配后若该路径恰是当前图(skip 在途时用户切回,
// 同路径新 open 已被去重拒绝),立即补提 Current,堵死「无人解码」死等。
void DocumentSession::onFrameSkipped(const QString& path, quint64 navGen) {
    const auto it = m_inFlight.constFind(path);
    if (it == m_inFlight.constEnd() || it->navGen != navGen) return;   // 陈旧回投:丢弃
    m_inFlight.erase(it);
    if (path == m_currentPath && !m_cache.contains(path))
        requestDecode(path, DecodeClass::Current);
}

void DocumentSession::onFrameReady(const QString& path, const QImage& img, int generation) {
    // 文件在解码期间被 invalidate（重写）：本结果是旧字节解出的陈旧帧，
    // 整体丢弃，且不得清掉新一代飞行标记。
    if (generation != m_generation.value(path, 0)) {
        m_stats.staleDropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    m_inFlight.remove(path);
    if (!img.isNull()) {
        m_cache.put(path, img);
    } else {
        // R1/T4.1:失败登记(预读失败同样登记——翻到坏图时同步报错不重解)。
        // 复核(低):登记时机会性清过期项 + 容量上限 256——扫大量唯一坏
        // 文件不无界驻留;满则不插(退化为重解,由 TTL 自然腾位)。
        for (auto it = m_failCache.begin(); it != m_failCache.end();)
            it = it->ttl.hasExpired() ? m_failCache.erase(it) : std::next(it);
        if (m_failCache.size() < 256)
            m_failCache.insert(path, {generation, QDeadlineTimer(m_failTtlMs)});
    }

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
    // R1/T3.2:每次用户导航推进代际——排队/在跑的旧 Current 任务开跑即放弃。
    m_navGeneration.fetch_add(1, std::memory_order_relaxed);
    m_currentPath = filePath;

    if (const QImage cached = m_cache.get(filePath); !cached.isNull()) {
        m_stats.cacheHit.fetch_add(1, std::memory_order_relaxed);
        m_currentImage = cached;
        if (m_bus) m_bus->publish(topics::kDocumentOpened, {{QStringLiteral("path"), filePath}});
        return true;
    }

    // R1/T4.1:负缓存命中——TTL 内且文件代际一致的已知坏文件,同步报错
    // 不再触发解码(payload 带 cached=true 供测试/诊断区分);过期/失效
    // 条目顺手清除,走正常解码重试。
    if (const auto it = m_failCache.constFind(filePath); it != m_failCache.constEnd()) {
        if (!it->ttl.hasExpired() && it->gen == m_generation.value(filePath, 0)) {
            m_currentImage = QImage();
            if (m_bus)
                m_bus->publish(topics::kDocumentError,
                               {{QStringLiteral("path"), filePath},
                                {QStringLiteral("message"), QStringLiteral("decode failed")},
                                {QStringLiteral("cached"), true}});
            return true;
        }
        m_failCache.erase(it);
    }

    m_stats.cacheMiss.fetch_add(1, std::memory_order_relaxed);
    m_currentImage = QImage();
    if (m_bus) m_bus->publish(topics::kDocumentLoading, {{QStringLiteral("path"), filePath}});
    requestDecode(filePath, DecodeClass::Current);
    return true;
}

void DocumentSession::invalidate(const QString& filePath) {
    if (filePath.isEmpty()) return;
    ++m_generation[filePath];        // 飞行中的旧解码按代丢弃
    m_inFlight.remove(filePath);     // 允许随后的 open 立即发起新解码
    m_cache.remove(filePath);
    m_failCache.remove(filePath);    // R1/T4.1:文件已变,失败结论作废
}

void DocumentSession::prefetch(const QStringList& paths) {
    for (const QString& p : paths) requestDecode(p, DecodeClass::Prefetch);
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
