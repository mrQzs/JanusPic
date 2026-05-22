#pragma once

#include <QCache>
#include <QImage>
#include <QMutex>
#include <QString>

#include <algorithm>

namespace janus::core {

// 线程安全的解码帧 LRU 缓存，按字节封顶（cost 以 KB 计）。Header-only：
// core 内部与测试各自内联使用，无需导出符号。
class FrameCache {
public:
    explicit FrameCache(qint64 maxBytes = 512LL * 1024 * 1024)
        : m_cache(int(std::max<qint64>(1, maxBytes / 1024))) {}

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
        m_cache.insert(path, new QImage(img), costKb);
    }

    void clear() {
        QMutexLocker lock(&m_mutex);
        m_cache.clear();
    }

private:
    mutable QMutex          m_mutex;
    QCache<QString, QImage> m_cache;
};

}  // namespace janus::core
