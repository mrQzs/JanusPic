#pragma once

#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/FrameCache.h"

#include <QDeadlineTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QVariantMap>

#include <atomic>

namespace janus::base   { class ILogger; }
namespace janus::plugin { class IEventBus; }

namespace janus::core {

// R1/T1.1:会话统计快照(仅测试/benchmark 消费,不进 IDocumentSession ABI 面)。
// decodeMs* 哨兵 -1 = 尚无解码;skipped 由 T3.2 软取消启用,本片仅建位。
struct SessionStats {
    qint64 cacheHit       = 0;
    qint64 cacheMiss      = 0;
    qint64 decodeStarted  = 0;
    qint64 decodeFinished = 0;
    qint64 staleDropped   = 0;
    qint64 skipped        = 0;
    qint64 decodeMsLast   = -1;
    qint64 decodeMsMax    = -1;
};

class DocumentSession final : public QObject, public IDocumentSession {
    Q_OBJECT
public:
    // precisionPipeline:16d 逃生舱(D2),false=全链降 8。构造读定,重启生效。
    DocumentSession(IImageSourceRegistry*        registry,
                    janus::plugin::IEventBus*    bus,
                    janus::base::ILogger*        logger,
                    bool                         precisionPipeline = true);
    ~DocumentSession() override;

    bool    open(const QString& filePath) override;   // 受理即 true（解码成败走事件）
    void    close() override;
    bool    isOpen() const noexcept override { return !m_currentPath.isEmpty(); }
    QString currentPath() const override { return m_currentPath; }
    QImage  currentImage() const override { return m_currentImage; }
    void    prefetch(const QStringList& paths) override;
    void    setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) override;
    void    invalidate(const QString& filePath) override;
    void    setDecodeThreads(int n) override;         // A6:钳 1..16
    // R1/T2.3
    void    setViewportHint(const QSize& physicalPx) override;
    bool    currentIsDownscaled() const override;
    void    requestFullResolution() override;
    QImage  decodeCurrentFullSync() override;   // R1/T2.4
    // T8.1:多页页态(currentPage 成功才提交;setCurrentPage 契约见接口注释)
    int     pageCount() const override { return m_pageCount; }
    int     currentPage() const override { return m_currentPage; }
    void    setCurrentPage(int page) override;
    // 片9:缓存用量条数据源(FrameCache 只读快照,线程安全)。
    qint64  cacheUsedBytes() const override { return m_cache.usedBytes(); }
    qint64  cacheBudgetBytes() const override { return m_cache.budgetBytes(); }
    quint64 stateRevision() const override { return m_stateRevision; }

    int decodeThreadsForTest() const { return m_pool.maxThreadCount(); }
    void setFailureTtlForTest(int ms) { m_failTtlMs = ms; }   // R1/T4.1:负缓存 TTL 缩短供测
    int  failCacheSizeForTest() const { return int(m_failCache.size()); }
    int  verifyInFlightForTest() const { return int(m_verifyInFlight.size()); }   // T8.1 复核修正回归用

    SessionStats statsForTest() const {
        SessionStats s;
        s.cacheHit       = m_stats.cacheHit.load(std::memory_order_relaxed);
        s.cacheMiss      = m_stats.cacheMiss.load(std::memory_order_relaxed);
        s.decodeStarted  = m_stats.decodeStarted.load(std::memory_order_relaxed);
        s.decodeFinished = m_stats.decodeFinished.load(std::memory_order_relaxed);
        s.staleDropped   = m_stats.staleDropped.load(std::memory_order_relaxed);
        s.skipped        = m_stats.skipped.load(std::memory_order_relaxed);
        s.decodeMsLast   = m_stats.decodeMsLast.load(std::memory_order_relaxed);
        s.decodeMsMax    = m_stats.decodeMsMax.load(std::memory_order_relaxed);
        return s;
    }

private:
    void publishState(const char* topic, QVariantMap payload);
    quint64 m_stateRevision = 1; // GUI thread; distinct from decode/cache generations
    // R1/T3.2:解码任务分类——Current(用户正看,高优先+导航代际软取消)/
    // Prefetch(预读,低优先,不软取消:结果入缓存总有用)。
    enum class DecodeClass { Current, Prefetch };
    struct InFlight { DecodeClass cls; quint64 navGen; bool forceFull = false; };

    // R1/T2.3:worker→GUI 的解码结果打包(参数爆炸收口)。
    struct DecodeResult {
        QImage  image;
        qint64  mtimeMs  = -1;
        qint64  fileSize = -1;
        bool    fileChanged = false;   // 解码期间文件被改写(T4.3 双取)
        QSize   fullSize;              // 原始全尺寸(读头声明)
        bool    downscaled = false;    // 帧为降采样
        bool    forcedFull = false;    // 放大回清晰通道(失败不入负缓存/不发 error)
        QString error;                 // 非空=定性错误消息(如 image too large)
        int     pageCount = 1;         // T8.1:worker 从 stream 顺手取(≥1)
    };

    // T8.1:缓存/在飞的复合 key——页 0 = 裸 path(prefetch/负缓存/复核等
    // 既有语义位零改动);页 N = path+"\n#page:N"(\n 路径非法防碰撞)。
    static QString frameKey(const QString& path, int page) {
        return page <= 0 ? path
                         : path + QLatin1String("\n#page:") + QString::number(page);
    }

    void   requestDecode(const QString& path, int page, DecodeClass cls,
                         bool forceFull = false);
    // GUI 线程回投。T8.1:携带 page+navGen——同文件异页 path 相同,仅
    // path 校验会放行旧页覆盖终态(设计门一审高1);发布须 page 与
    // pending 匹配且 navGen 现值一致,不匹配只入缓存不发布。
    void   onFrameReady(const QString& path, int page, int generation,
                        quint64 navGen, const DecodeResult& r);
    void   onFrameSkipped(const QString& path, int page, quint64 navGen); // 软取消回投(按代匹配)
    void   onStampVerified(const QString& path, bool stale);    // GUI 线程:命中复核回投
    // R1/T4.3 复核入口(T8.1 复核修正抽出共享):open/翻页 cache-hit 均须
    // 发起文件级 stamp 后台复核——翻页自增 navGen 会让 open 发起的旧
    // verifier 提前弃(worker 代际守卫),翻页 hit 不补发则文件级新鲜度
    // 兜底被翻页动作杀掉(实现门中1)。GUI 线程调用。
    void   scheduleStampVerify(const QString& path, qint64 mtimeMs, qint64 fileSize);
    DecodeResult decode(const QString& path, int page, bool forceFull) const;   // worker 安全

    IImageSourceRegistry*        m_registry = nullptr;
    janus::plugin::IEventBus*    m_bus      = nullptr;
    janus::base::ILogger*        m_logger   = nullptr;
    QString                      m_currentPath;
    QImage                       m_currentImage;
    FrameCache                   m_cache;
    QThreadPool                  m_pool;
    const bool                   m_precisionPipeline = true;   // 构造后只读,worker 可安全访问
    QHash<QString, InFlight>     m_inFlight;   // 仅 GUI 线程访问(worker 只读原子代际)
    QHash<QString, int>          m_generation; // 路径代际：invalidate 递增，飞行中旧结果按代丢弃
    // R1/T3.2:导航代际——open() 自增;Current 任务开跑时不符即放弃(软取消)。
    // 与 m_generation(文件失效)正交:前者防「切走后白跑」,后者防「重写后陈旧帧」。
    std::atomic<quint64>         m_navGeneration{0};

    // R1/T4.1:失败负缓存——坏文件 TTL 内不反复重走全部源的解码回退链
    //(现状每次切到坏图都全链重试)。gen 绑定文件代际:invalidate/重写后
    // 失效;不放 FrameCache(QImage 语义,错误态污染职责)。仅 GUI 线程。
    struct FailEntry { int gen; QDeadlineTimer ttl; };
    QHash<QString, FailEntry>    m_failCache;
    int                          m_failTtlMs = 30000;

    // R1/T4.3:命中后台复核在飞去重(每路径同时只一个)。仅 GUI 线程。
    QSet<QString>                m_verifyInFlight;

    // R1/T2.3:视口物理像素提示(worker 读,GUI 写)。0=未设(全尺寸)。
    std::atomic<int>             m_hintW{0};
    std::atomic<int>             m_hintH{0};
    // R1/T2.4 复核(高):当前帧降采样真值——不依赖缓存条目(超单帧预算
    // put 被拒/LRU 淘汰时缓存判定失真,曾致「ensure 后仍误判→保存时磁盘
    // 原图覆盖用户编辑」的数据丢失链)。仅 GUI 线程。
    bool                         m_currentDownscaled = false;

    // T8.1:页态(仅 GUI 线程)。m_currentPage 成功才提交;m_pendingPage
    // -1 = 无 pending(open 置 0 pending,setCurrentPage 置目标页,回投
    // 发布/页失败/close 复位)。m_pageCount 由发布分支自 DecodeResult/
    // FrameEntry 更新(预读结果不动它)。
    int                          m_currentPage = 0;
    int                          m_pageCount   = 1;
    int                          m_pendingPage = -1;

    // R1/T1.1:计数器。decode 起止/耗时在 worker 线程更新,其余在 GUI 线程——
    // 统一 atomic,statsForTest 无锁快照。
    struct AtomicStats {
        std::atomic<qint64> cacheHit{0};
        std::atomic<qint64> cacheMiss{0};
        std::atomic<qint64> decodeStarted{0};
        std::atomic<qint64> decodeFinished{0};
        std::atomic<qint64> staleDropped{0};
        std::atomic<qint64> skipped{0};
        std::atomic<qint64> decodeMsLast{-1};
        std::atomic<qint64> decodeMsMax{-1};
    };
    mutable AtomicStats          m_stats;
};

}  // namespace janus::core
