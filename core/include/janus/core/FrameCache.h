#pragma once

#include <QCache>
#include <QImage>
#include <QMutex>
#include <QString>

#include <algorithm>
#include <limits>
#include <memory>

namespace janus::core {
class IImagePyramid;

// 16d:memory/maxFrameMP → 单帧字节上限的统一换算系数,按最深工作位深
// (RGBA64 = 8 B/px)。曾按 4 B/px 换算导致 32MP 的 16-bit 帧超单帧上限
// 不缓存(设计阻断项 3);所有换算点(启动/设置页应用/清缓存/恢复默认)
// 必须引用本常量,禁止再写魔数。
inline constexpr qint64 kFrameBudgetBytesPerMegapixel = 8'000'000;

// R1/T4.3:缓存条目——帧 + 文件戳 + 降采样元数据(T2 消费 fullSize/
// downscaled)。条目级元数据随 LRU 淘汰/覆盖/clear 自动一致,替代独立
// side-map(Codex 设计门中级项)。哨兵 -1 = 无戳(便捷 QImage 重载)。
// T8.1:pageCount 随条目——cache-hit(prefetch→open/重开)不经 worker,
// 无它则多页文档命中缓存后翻页 UI 恒禁用(设计 T8 门二审高2)。默认 1。
struct FrameEntry {
    QImage image;
    qint64 mtimeMs    = -1;
    qint64 fileSize   = -1;
    QSize  fullSize;
    bool   downscaled = false;
    int    pageCount  = 1;
    std::shared_ptr<const IImagePyramid> pyramid;
    // Additional retained storage beyond image's implicit-shared backing.
    // Native region providers keep no full frame; memory providers sharing
    // image are already charged by image.sizeInBytes().
    qint64 retainedBytes = 0;
};

// 线程安全的解码帧 LRU 缓存：按总字节封顶；单帧超过 maxEntryBytes 不缓存
// （巨图靠异步加载，不让其占满缓存）。Header-only。
class FrameCache {
public:
    explicit FrameCache(qint64 maxBytes      = 256LL * 1024 * 1024,
                        qint64 maxEntryBytes = 128LL * 1024 * 1024)   // ~32MP
        : m_cache(int(std::max<qint64>(1, maxBytes / 1024))),
          m_maxEntryKb(int(std::max<qint64>(1, maxEntryBytes / 1024))) {}

    QImage get(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        const FrameEntry* p = m_cache.object(path);
        return p ? p->image : QImage();
    }

    FrameEntry entry(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        const FrameEntry* p = m_cache.object(path);
        return p ? *p : FrameEntry{};
    }

    bool contains(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        return m_cache.contains(path);
    }

    void put(const QString& path, const QImage& img) { put(path, FrameEntry{img, -1, -1, {}, false}); }

    void put(const QString& path, const FrameEntry& e) {
        if (e.image.isNull()) return;
        if (e.retainedBytes < 0 || e.retainedBytes > std::numeric_limits<qint64>::max() - e.image.sizeInBytes()) return;
        const qint64 cost = std::max<qint64>(1, (e.image.sizeInBytes() + e.retainedBytes) / 1024);
        if (cost > std::numeric_limits<int>::max()) return;
        const int costKb = int(cost);
        QMutexLocker lock(&m_mutex);
        if (costKb > m_maxEntryKb) return;   // 单帧过大不缓存；m_maxEntryKb 读写均在锁内
        m_cache.insert(path, new FrameEntry(e), costKb);
    }

    void remove(const QString& path) {
        QMutexLocker lock(&m_mutex);
        m_cache.remove(path);
    }

    // T8.1:清「裸 path + 其全部页条目(path\n#page:N)」——invalidate/
    // 文件重写是文件级失效,须一次清全页。前缀匹配带分隔符 \n(Windows
    // 路径非法字符),相似路径(a.tif vs a.tiff)不互清。
    void removeByPrefix(const QString& path) {
        const QString pagePrefix = path + QLatin1String("\n#page:");
        QMutexLocker lock(&m_mutex);
        m_cache.remove(path);
        const QList<QString> keys = m_cache.keys();
        for (const QString& k : keys)
            if (k.startsWith(pagePrefix)) m_cache.remove(k);
    }

    void clear() {
        QMutexLocker lock(&m_mutex);
        m_cache.clear();
    }

    void setBudget(qint64 maxBytes, qint64 maxEntryBytes) {
        QMutexLocker lock(&m_mutex);
        m_cache.setMaxCost(int(std::max<qint64>(1, maxBytes / 1024)));
        m_maxEntryKb = int(std::max<qint64>(1, maxEntryBytes / 1024));
        m_cache.clear();   // 立即生效：清掉旧条目（含超过新单帧上限者），按新策略重建
    }

    // 片9 缓存用量条:当前占用/预算只读快照(字节)。QCache 以 KB 记账,
    // 换算回字节;单条目成本 KB 下取整 → 显示口径 ≤ 真实占用,量级正确。
    qint64 usedBytes() const {
        QMutexLocker lock(&m_mutex);
        return qint64(m_cache.totalCost()) * 1024;
    }
    qint64 budgetBytes() const {
        QMutexLocker lock(&m_mutex);
        return qint64(m_cache.maxCost()) * 1024;
    }

private:
    mutable QMutex              m_mutex;
    QCache<QString, FrameEntry> m_cache;
    int                         m_maxEntryKb;
};

}  // namespace janus::core
