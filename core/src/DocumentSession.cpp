#include "DocumentSession.h"

#include <algorithm>

#include "janus/base/Logger.h"
#include "janus/core/DecodePolicy.h"
#include "janus/core/Precision.h"
#include "janus/plugin/EventBus.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QVariantMap>

namespace {
// R1/T4.3:文件戳(mtime/size)。worker 线程安全(QFileInfo 无共享态)。
struct FileStamp {
    qint64 mtimeMs = -1;
    qint64 size    = -1;
    bool operator==(const FileStamp& o) const { return mtimeMs == o.mtimeMs && size == o.size; }
};
FileStamp statStamp(const QString& path) {
    const QFileInfo fi(path);
    if (!fi.exists()) return {};
    return {fi.lastModified().toMSecsSinceEpoch(), fi.size()};
}
}  // namespace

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

DocumentSession::DecodeResult DocumentSession::decode(const QString& path,
                                                      bool forceFull) const {
    DecodeResult r;
    if (!m_registry) return r;
    auto stream = m_registry->open(path);
    if (!stream) return r;

    // R1/T2.3:读头→决策→按需降采样。hint 空/forceFull → 全尺寸(向后
    // 兼容+ensure-full 通道);读头无尺寸(个别格式)→ FullSize 直解。
    const QSize full = stream->size();
    r.fullSize = full;
    const QSize hint = forceFull
        ? QSize{}
        : QSize{m_hintW.load(std::memory_order_relaxed),
                m_hintH.load(std::memory_order_relaxed)};
    const DecodeDecision d = chooseTarget(full, hint);
    if (d.action == DecodeDecision::Reject) {
        r.error = QStringLiteral("image too large");
        return r;
    }
    QImage img = (d.action == DecodeDecision::Scaled)
        ? stream->readFrameScaled(0, d.target)
        : stream->readFrame(0);
    r.downscaled = (d.action == DecodeDecision::Scaled) && !img.isNull();
    if (r.fullSize.isEmpty()) r.fullSize = img.size();
    // 16d 逃生舱(设计 D2):edit/precisionPipeline=false 时全链降 8——
    // 高位深帧在会话出口即钳回现状路径。构造时一次读定(A6 先例:
    // IConfigStore 跨解码线程读不安全),重启生效;m_precisionPipeline
    // 构造后只读,worker 线程访问安全。
    if (!m_precisionPipeline && isDeepColor(img))
        img = img.convertToFormat(QImage::Format_ARGB32);
    r.image = img;
    return r;
}

void DocumentSession::requestDecode(const QString& path, DecodeClass cls, bool forceFull) {
    if (path.isEmpty()) return;
    // 在飞去重:Prefetch 在飞时 Current 到达沿用共享解码(结果回投走当前
    // 路径分支正常发 opened,实测无双解码);运行中任务无法升优先级,队列
    // 短(≤reach+1)可接受——设计 R1 §4 取舍。
    if ((!forceFull && m_cache.contains(path)) || m_inFlight.contains(path)) return;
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
    m_inFlight.insert(path, {cls, navGen, forceFull});
    const QString p = path;
    const int gen = m_generation.value(path, 0);
    m_pool.start([this, p, gen, navGen, cls, forceFull]() {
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
        // R1/T4.3:stamp 双取——解码前后各取一次,期间文件被改写则结果
        // 整体丢弃(旧字节配新戳会让后台复核误判新鲜,Codex 设计门中级项)。
        const FileStamp before = statStamp(p);
        DecodeResult r = decode(p, forceFull);
        r.forcedFull = forceFull;
        const FileStamp after = statStamp(p);
        if (!r.image.isNull() && !(before == after)) {
            r.image = QImage();
            r.fileChanged = true;
        }
        r.mtimeMs = after.mtimeMs;
        r.fileSize = after.size;
        const qint64 ms = timer.elapsed();
        m_stats.decodeFinished.fetch_add(1, std::memory_order_relaxed);
        m_stats.decodeMsLast.store(ms, std::memory_order_relaxed);
        // CAS 循环:并发 worker 下 max 不丢更新。
        qint64 prevMax = m_stats.decodeMsMax.load(std::memory_order_relaxed);
        while (ms > prevMax &&
               !m_stats.decodeMsMax.compare_exchange_weak(prevMax, ms, std::memory_order_relaxed)) {}
        QMetaObject::invokeMethod(
            this, [this, p, gen, r]() { onFrameReady(p, gen, r); },
            Qt::QueuedConnection);
    }, cls == DecodeClass::Current ? 1 : 0);   // Current 插队(QThreadPool priority)
}

// R1/T4.3(Codex 复核高级项收敛):文件戳不符只**作废缓存**,不自动重开
// ——重开走完整导航路径(loading→动作禁用→撤销清空→150ms 清画布→opened
// 重置基态),后台复核触发它会异步打断正在编辑的用户并覆盖编辑帧。
// 保守语义:缓存不脏即达兜底目标;当前显示不受打扰,用户下次导航/重开
// 或 watcher(可用时)自然拿到新帧。「脏态感知的静默刷新」需跨层编辑态
// 查询,记设计遗留(§5)。
void DocumentSession::onStampVerified(const QString& path, bool stale) {
    m_verifyInFlight.remove(path);
    if (stale) invalidate(path);
}

// R1/T3.2:软取消回投——按 navGen 匹配才清飞行标记(Codex 复核中级项:
// 无条件 remove 会误删「invalidate 后同路径重开」的新一代条目并重复补提,
// 造成双解码双 opened);匹配后若该路径恰是当前图(skip 在途时用户切回,
// 同路径新 open 已被去重拒绝),立即补提 Current,堵死「无人解码」死等。
void DocumentSession::onFrameSkipped(const QString& path, quint64 navGen) {
    const auto it = m_inFlight.constFind(path);
    if (it == m_inFlight.constEnd() || it->navGen != navGen) return;   // 陈旧回投:丢弃
    const bool wasForceFull = it->forceFull;
    m_inFlight.erase(it);
    if (path != m_currentPath) return;
    if (!m_cache.contains(path)) {
        requestDecode(path, DecodeClass::Current);
    } else if (wasForceFull && currentIsDownscaled()) {
        // R1 终审(低):排队中的放大回清晰被导航代际吞(缓存有降采样帧,
        // 上面分支不补)——按原意图重提 full-res,清晰化不必等下次 zoom。
        requestDecode(path, DecodeClass::Current, /*forceFull=*/true);
    }
}

void DocumentSession::onFrameReady(const QString& path, int generation,
                                   const DecodeResult& r) {
    const QImage& img = r.image;
    // 文件在解码期间被 invalidate（重写）：本结果是旧字节解出的陈旧帧，
    // 整体丢弃，且不得清掉新一代飞行标记。
    if (generation != m_generation.value(path, 0)) {
        m_stats.staleDropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    m_inFlight.remove(path);
    if (!img.isNull()) {
        m_cache.put(path, FrameEntry{img, r.mtimeMs, r.fileSize, r.fullSize, r.downscaled});
    } else if (r.forcedFull) {
        // R1 复核(高):放大回清晰失败=维持降采样现状,不入负缓存(降采样
        // 可解≠文件坏,登记会让 30s 内普通 open 直接报错)、不发 error
        // (error 会清画布,把「能看」变错误态)。仅日志。
        if (m_logger)
            m_logger->warn(kLogCat,
                           QStringLiteral("full-res redecode failed, keep downscaled: %1").arg(path));
        return;
    } else if (!r.fileChanged) {
        // R1/T4.1:失败登记(预读失败同样登记——翻到坏图时同步报错不重解)。
        // 复核(低):登记时机会性清过期项 + 容量上限 256——扫大量唯一坏
        // 文件不无界驻留;满则不插(退化为重解,由 TTL 自然腾位)。
        // R1/T4.3:解码期间文件被改写(fileChanged)不登记——文件并非坏,
        // watcher/重开即可解。
        for (auto it = m_failCache.begin(); it != m_failCache.end();)
            it = it->ttl.hasExpired() ? m_failCache.erase(it) : std::next(it);
        if (m_failCache.size() < 256)
            m_failCache.insert(path, {generation, QDeadlineTimer(m_failTtlMs)});
    }

    if (path != m_currentPath) return;   // 预读 / 陈旧结果：静默

    if (img.isNull()) {
        const QString message = !r.error.isEmpty() ? r.error
                              : r.fileChanged      ? QStringLiteral("file changed during decode")
                                                   : QStringLiteral("decode failed");
        if (m_logger)
            m_logger->warn(kLogCat, QStringLiteral("decode failed: %1 (%2)").arg(path, message));
        if (m_bus)
            m_bus->publish(topics::kDocumentError,
                           {{QStringLiteral("path"), path},
                            {QStringLiteral("message"), message}});
        return;
    }
    m_currentImage = img;
    m_currentDownscaled = r.downscaled;   // R1 复核(高):真值不依赖缓存条目
    if (m_logger) m_logger->info(kLogCat, QStringLiteral("opened %1").arg(path));
    if (m_bus) m_bus->publish(topics::kDocumentOpened, {{QStringLiteral("path"), path}});
}

bool DocumentSession::open(const QString& filePath) {
    if (filePath.isEmpty() || !m_registry) return false;
    // R1/T3.2:每次用户导航推进代际——排队/在跑的旧 Current 任务开跑即放弃。
    m_navGeneration.fetch_add(1, std::memory_order_relaxed);
    m_currentPath = filePath;

    if (const FrameEntry cached = m_cache.entry(filePath); !cached.image.isNull()) {
        m_stats.cacheHit.fetch_add(1, std::memory_order_relaxed);
        m_currentImage = cached.image;
        m_currentDownscaled = cached.downscaled;
        if (m_bus) m_bus->publish(topics::kDocumentOpened, {{QStringLiteral("path"), filePath}});
        // R1/T4.3:命中立即显示(快路径零 stat),随后低优先后台复核文件戳
        // ——外部改写且 watcher 未覆盖(网络盘)时自动换新帧。每路径同时
        // 只一个复核;任务带导航代际,过期即弃。
        if (cached.mtimeMs >= 0 && !m_verifyInFlight.contains(filePath)) {
            m_verifyInFlight.insert(filePath);
            const QString p = filePath;
            const qint64 mt = cached.mtimeMs;
            const qint64 sz = cached.fileSize;
            const quint64 navGen = m_navGeneration.load(std::memory_order_relaxed);
            m_pool.start([this, p, mt, sz, navGen]() {
                if (navGen != m_navGeneration.load(std::memory_order_relaxed)) {
                    QMetaObject::invokeMethod(
                        this, [this, p]() { m_verifyInFlight.remove(p); },
                        Qt::QueuedConnection);
                    return;
                }
                const FileStamp now = statStamp(p);
                const bool stale = !(now == FileStamp{mt, sz});
                QMetaObject::invokeMethod(
                    this, [this, p, stale]() { onStampVerified(p, stale); },
                    Qt::QueuedConnection);
            }, 0);   // Prefetch 级低优先
        }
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
    m_currentDownscaled = false;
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

// --- R1/T2.3 ---
void DocumentSession::setViewportHint(const QSize& physicalPx) {
    m_hintW.store(qMax(0, physicalPx.width()), std::memory_order_relaxed);
    m_hintH.store(qMax(0, physicalPx.height()), std::memory_order_relaxed);
}

bool DocumentSession::currentIsDownscaled() const {
    if (m_currentPath.isEmpty() || m_currentImage.isNull()) return false;
    return m_currentDownscaled;   // R1 复核(高):缓存条目可被预算拒收/LRU 淘汰
}

QImage DocumentSession::decodeCurrentFullSync() {
    if (m_currentPath.isEmpty()) return {};
    // R1 复核(中):同步路径同样 stamp 双取——期间文件改写则弃(否则旧
    // 字节配新戳,后台复核误判新鲜)。
    const FileStamp before = statStamp(m_currentPath);
    const DecodeResult r = decode(m_currentPath, /*forceFull=*/true);
    const FileStamp after = statStamp(m_currentPath);
    if (r.image.isNull() || !(before == after)) return {};
    // 覆盖缓存;超单帧预算被拒收时**移除旧降采样条目**(防后续命中旧帧
    // 与真值矛盾;下次 open 走 miss 重解,正确性优先)。
    m_cache.put(m_currentPath,
                FrameEntry{r.image, after.mtimeMs, after.size, r.fullSize, false});
    if (m_cache.entry(m_currentPath).downscaled) m_cache.remove(m_currentPath);
    m_currentImage = r.image;
    m_currentDownscaled = false;   // R1 复核(高):数据丢失链的钉子
    return r.image;
}

void DocumentSession::requestFullResolution() {
    if (m_currentPath.isEmpty() || !currentIsDownscaled()) return;
    // 全尺寸重解走既有 Current 通道(优先级/软取消/stamp 双取全部复用),
    // 成功经 onFrameReady put 覆盖同 key 条目。R1 复核(高):**不预删缓存**
    // ——失败链会把「能看降采样」退化成错误态(条目没了+失败入负缓存+
    // error 清画布);forceFull 在 requestDecode 内绕过 cache 去重。
    requestDecode(m_currentPath, DecodeClass::Current, /*forceFull=*/true);
}

void DocumentSession::close() {
    if (!isOpen()) return;
    m_currentPath.clear();
    m_currentImage = QImage();
    m_currentDownscaled = false;
    if (m_bus) m_bus->publish(topics::kDocumentClosed, {});
}

}  // namespace janus::core
