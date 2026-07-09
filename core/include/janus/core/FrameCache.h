#pragma once

#include <QCache>
#include <QImage>
#include <QMutex>
#include <QString>

#include <algorithm>

namespace janus::core {

// 16d:memory/maxFrameMP → 单帧字节上限的统一换算系数,按最深工作位深
// (RGBA64 = 8 B/px)。曾按 4 B/px 换算导致 32MP 的 16-bit 帧超单帧上限
// 不缓存(设计阻断项 3);所有换算点(启动/设置页应用/清缓存/恢复默认)
// 必须引用本常量,禁止再写魔数。
inline constexpr qint64 kFrameBudgetBytesPerMegapixel = 8'000'000;

// R1/T4.3:缓存条目——帧 + 文件戳 + 降采样元数据(T2 消费 fullSize/
// downscaled)。条目级元数据随 LRU 淘汰/覆盖/clear 自动一致,替代独立
// side-map(Codex 设计门中级项)。哨兵 -1 = 无戳(便捷 QImage 重载)。
struct FrameEntry {
    QImage image;
    qint64 mtimeMs    = -1;
    qint64 fileSize   = -1;
    QSize  fullSize;
    bool   downscaled = false;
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
        const int costKb = int(std::max<qsizetype>(1, e.image.sizeInBytes() / 1024));
        QMutexLocker lock(&m_mutex);
        if (costKb > m_maxEntryKb) return;   // 单帧过大不缓存；m_maxEntryKb 读写均在锁内
        m_cache.insert(path, new FrameEntry(e), costKb);
    }

    void remove(const QString& path) {
        QMutexLocker lock(&m_mutex);
        m_cache.remove(path);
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

private:
    mutable QMutex              m_mutex;
    QCache<QString, FrameEntry> m_cache;
    int                         m_maxEntryKb;
};

}  // namespace janus::core
