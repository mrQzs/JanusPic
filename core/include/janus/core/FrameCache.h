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
        const QImage* p = m_cache.object(path);
        return p ? *p : QImage();
    }

    bool contains(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        return m_cache.contains(path);
    }

    void put(const QString& path, const QImage& img) {
        if (img.isNull()) return;
        const int costKb = int(std::max<qsizetype>(1, img.sizeInBytes() / 1024));
        QMutexLocker lock(&m_mutex);
        if (costKb > m_maxEntryKb) return;   // 单帧过大不缓存；m_maxEntryKb 读写均在锁内
        m_cache.insert(path, new QImage(img), costKb);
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
    mutable QMutex          m_mutex;
    QCache<QString, QImage> m_cache;
    int                     m_maxEntryKb;
};

}  // namespace janus::core
