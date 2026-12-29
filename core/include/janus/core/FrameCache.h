#pragma once

#include "janus/core/ExactImageBacking.h"

#include <QCache>
#include <QImage>
#include <QHash>
#include <QMutex>
#include <QString>
#include <QSet>

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>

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
    // Host-only storage metadata. image is the resident decode, preview is a
    // bounded display copy after release; the exact file is independent of the
    // original path. External copies of this entry may keep either lease alive.
    QImage preview;
    std::shared_ptr<const ExactImageBacking> backing;
    quint64 identity = 0;
    quint64 storageEpoch = 0;
    bool memoryPyramid = false;
    std::optional<bool> hasNonOpaqueAlpha{};
    QImage displayImage() const { return image.isNull() ? preview : image; }
    bool hasUsablePixels() const { return !image.isNull() || (!preview.isNull() && (backing || pyramid)); }
};

// 线程安全的解码帧 LRU 缓存：按总字节封顶；单帧超过 maxEntryBytes 不缓存
// （巨图靠异步加载，不让其占满缓存）。Header-only。
class FrameCache {
public:
    struct Token { quint64 identity = 0, storageEpoch = 0, absenceEpoch = 0; };
    struct Snapshot { FrameEntry entry; Token token; };
    enum class Exchange { Stored, Stale, Rejected };
    explicit FrameCache(qint64 maxBytes      = 256LL * 1024 * 1024,
                        qint64 maxEntryBytes = 128LL * 1024 * 1024)   // ~32MP
        : m_cache(budgetKb(maxBytes)), m_maxEntryKb(budgetKb(maxEntryBytes)) {}

    QImage get(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        const FrameEntry* p = m_cache.object(path);
        return p ? p->displayImage() : QImage();
    }

    FrameEntry entry(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        const FrameEntry* p = m_cache.object(path);
        return p ? *p : FrameEntry{};
    }

    bool contains(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        const auto* p = m_cache.object(path);
        return p && p->hasUsablePixels();
    }

    Token token(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        const auto* p = m_cache.object(path);
        const quint64 absEpoch = absenceEpochForLocked(path);
        return p ? Token{p->identity, p->storageEpoch, absEpoch} : Token{0, 0, absEpoch};
    }
    Snapshot snapshot(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        const auto* p = m_cache.object(path);
        const quint64 absEpoch = absenceEpochForLocked(path);
        return p ? Snapshot{*p, {p->identity, p->storageEpoch, absEpoch}}
                 : Snapshot{{}, {0, 0, absEpoch}};
    }
    bool matches(const QString& path, const Token& token) const {
        QMutexLocker lock(&m_mutex);
        return matchesLocked(path, token);
    }
    // Atomically preserve a frame's identity while changing its storage. A
    // stale worker cannot overwrite a newer decode, release, clear or eviction.
    Exchange compareExchange(const QString& path, const Token& expected, const FrameEntry& replacement) {
        QMutexLocker lock(&m_mutex);
        if (!matchesLocked(path, expected)) return Exchange::Stale;
        return insertLocked(path, replacement, expected.identity, expected.storageEpoch + 1)
            ? Exchange::Stored : Exchange::Rejected;
    }

    void put(const QString& path, const QImage& img) {
        FrameEntry entry;
        entry.image = img;
        put(path, entry);
    }

    void put(const QString& path, const FrameEntry& e) {
        QMutexLocker lock(&m_mutex);
        insertLocked(path, e, 0, 1);
    }

    void remove(const QString& path) {
        QMutexLocker lock(&m_mutex);
        touchKeyEpochLocked(path);
        m_cache.remove(path);
        m_entries.remove(path);
    }

    // T8.1:清「裸 path + 其全部页条目(path\n#page:N)」——invalidate/
    // 文件重写是文件级失效,须一次清全页。前缀匹配带分隔符 \n(Windows
    // 路径非法字符),相似路径(a.tif vs a.tiff)不互清。
    void removeByPrefix(const QString& path) {
        const QString pagePrefix = path + QLatin1String("\n#page:");
        QMutexLocker lock(&m_mutex);
        touchKeyEpochLocked(path);
        m_cache.remove(path);
        m_entries.remove(path);
        const QList<QString> keys = m_cache.keys();
        for (const QString& k : keys) {
            if (k.startsWith(pagePrefix)) {
                touchKeyEpochLocked(k);
                m_cache.remove(k);
                m_entries.remove(k);
            }
        }
    }

    void clear() {
        QMutexLocker lock(&m_mutex);
        invalidateAllEpochsLocked();
        m_cache.clear();
        m_entries.clear();
    }

    void setBudget(qint64 maxBytes, qint64 maxEntryBytes) {
        QMutexLocker lock(&m_mutex);
        invalidateAllEpochsLocked();
        m_cache.setMaxCost(budgetKb(maxBytes));
        m_maxEntryKb = budgetKb(maxEntryBytes);
        m_cache.clear();   // 立即生效：清掉旧条目（含超过新单帧上限者），按新策略重建
        m_entries.clear();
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
    qint64 backingUsedBytes() const {
        QMutexLocker lock(&m_mutex);
        const qint64 bytes = backingBytesLocked(QString(), nullptr);
        return bytes < 0 ? std::numeric_limits<qint64>::max() : bytes;
    }
    void setBackingBudget(qint64 bytes) {
        QMutexLocker lock(&m_mutex);
        m_backingBudget = std::max<qint64>(0, bytes);
        invalidateAllEpochsLocked();
        m_cache.clear();
        m_entries.clear();
    }

private:
    static constexpr int kMaxTombstones = 4096;

    static int budgetKb(qint64 bytes) {
        return int(std::clamp<qint64>(bytes / 1024, 1, std::numeric_limits<int>::max()));
    }
    quint64 absenceEpochForLocked(const QString& key) const {
        quint64 ep = std::max(m_floorAbsenceEpoch, m_tombstones.value(key, m_floorAbsenceEpoch));
        if (const qsizetype nl = key.indexOf(QLatin1Char('\n')); nl >= 0)
            ep = std::max(ep, m_tombstones.value(key.left(nl), m_floorAbsenceEpoch));
        return ep;
    }
    void touchKeyEpochLocked(const QString& key) {
        const quint64 next = ++m_epochClock;
        if (m_tombstones.size() >= kMaxTombstones && !m_tombstones.contains(key)) {
            m_tombstones.clear();
            m_floorAbsenceEpoch = next;
        } else {
            m_tombstones.insert(key, next);
        }
    }
    void invalidateAllEpochsLocked() {
        m_tombstones.clear();
        m_floorAbsenceEpoch = ++m_epochClock;
    }
    bool matchesLocked(const QString& path, const Token& token) const {
        const auto* p = m_cache.object(path);
        return p ? token.identity == p->identity && token.storageEpoch == p->storageEpoch
                 : token.identity == 0 && token.absenceEpoch == absenceEpochForLocked(path);
    }
    qint64 backingBytesLocked(const QString& replacing, const ExactImageBacking* replacement,
                              bool excludeExisting = false) const {
        QSet<const ExactImageBacking*> owners;
        qint64 bytes = 0;
        auto add = [&](const ExactImageBacking* owner) {
            if (!owner || owners.contains(owner)) return true;
            owners.insert(owner);
            const qint64 cost = owner->storedBytes();
            if (cost < 0 || cost > std::numeric_limits<qint64>::max() - bytes) return false;
            bytes += cost;
            return true;
        };
        if (!add(replacement)) return -1;
        // Inspect without QCache::object(), which would reorder the LRU while
        // merely accounting disk bytes. Pointers are synchronized under lock.
        for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
            if (excludeExisting && it.key() == replacing) continue;
            if (!add(it.value()->backing.get())) return -1;
        }
        return bytes;
    }
    bool insertLocked(const QString& path, const FrameEntry& e, quint64 identity, quint64 epoch) {
        if (!e.hasUsablePixels() || e.retainedBytes < 0) return false;
        qint64 bytes = e.image.sizeInBytes();
        const qint64 previewBytes = e.preview.cacheKey() == e.image.cacheKey() ? 0 : e.preview.sizeInBytes();
        if (previewBytes > std::numeric_limits<qint64>::max() - bytes) return false;
        bytes += previewBytes;
        if (e.retainedBytes > std::numeric_limits<qint64>::max() - bytes) return false;
        bytes += e.retainedBytes;
        const qint64 cost = std::max<qint64>(1, bytes / 1024);
        // Check both limits before QCache::insert: an over-budget insert may
        // otherwise remove the old entry, violating compare/exchange rollback.
        if (cost > m_maxEntryKb || cost > m_cache.maxCost()) return false;
        const qint64 diskBytes = backingBytesLocked(path, e.backing.get(), true);
        if (diskBytes < 0 || diskBytes > m_backingBudget) return false;
        auto* entry = new FrameEntry(e);
        entry->identity = identity ? identity : ++m_nextIdentity;
        entry->storageEpoch = epoch;
        touchKeyEpochLocked(path);
        const bool inserted = m_cache.insert(path, entry, int(cost));
        for (auto it = m_entries.begin(); it != m_entries.end();) {
            if (!m_cache.contains(it.key())) it = m_entries.erase(it); else ++it;
        }
        if (inserted && entry->backing) m_entries.insert(path, entry);
        else m_entries.remove(path);
        return inserted;
    }
    mutable QMutex              m_mutex;
    QCache<QString, FrameEntry> m_cache;
    // Only backed entries: normal decoding keeps the previous O(1) cache path.
    QHash<QString, const FrameEntry*> m_entries;
    QHash<QString, quint64>     m_tombstones;
    int                         m_maxEntryKb;
    quint64                     m_nextIdentity = 0, m_epochClock = 1, m_floorAbsenceEpoch = 1;
    qint64                      m_backingBudget = ExactImageBacking::DefaultMaximumBytes;
};

}  // namespace janus::core
