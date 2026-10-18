#pragma once

#include "janus/core/IImagePyramid.h"
#include "janus/base/PerfTrace.h"
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QString>
#include <QThreadPool>
#include <array>

class QPainter;
namespace janus::ui {

// GUI-owned bounded tile cache. Providers and pixel conversion run exclusively
// on its private workers. No full-size raster or pixmap is allocated here.
class PyramidRenderer final : public QObject {
    Q_OBJECT
public:
    // The current renderer still paints through QPainter/QGraphicsView.  Keep
    // the residency contract explicit so a future QRhi backend can publish a
    // real GPU texture without making callers guess whether a readback is
    // available.  CpuFallback means the source is present, but pixels remain
    // in the bounded CPU tile cache for now.
    enum class GpuResidencyState { Unavailable, CpuFallback, GpuResident };
    enum class ReadbackSource { None, CpuFallback, GpuResident };
    struct ReadbackResult {
        ReadbackSource source = ReadbackSource::None;
        QImage image;
        QString error;
        bool succeeded() const noexcept { return !image.isNull(); }
    };

    explicit PyramidRenderer(QObject* parent = nullptr);
    ~PyramidRenderer() override;
    void setSource(std::shared_ptr<const core::IImagePyramid> provider,
                   const QImage& overview = {});
    void clear();
    QSize sourceSize() const;
    QImage overview() const { return m_overview; }
    void setCacheBudget(qint64 bytes);
    void setConcurrencyLimit(int count);
    qint64 cacheBytes() const { return m_cacheBytes; }
    int inFlight() const { return m_running; }
    int cacheCount() const { return m_cache.size(); }
    void setPerfContextForDiagnostics(base::PerfContext context) { m_perfContext = base::perfNewContext(context); }
    static int chooseLevel(const QList<QSize>& sizes, qreal pixelsPerSourcePixel);
    void paint(QPainter* painter, const QRectF& visibleSource,
               qreal pixelsPerSourcePixel);
    // Separate bounded interests for loupe, hover and a pending click. Reads
    // only return complete original-precision regions already in the cache.
    void requestRegion(const QRect& region, int interest = 0);
    QImage cachedRegion(const QRect& region);
    bool cachedColor(QPoint sourcePixel, QColor& color);
    // Capability boundary for a future QRhi renderer.  No GPU texture is
    // allocated by this class today; requests use a complete CPU tile cache
    // when available and otherwise return an explicit failure for callers to
    // fall back to their existing source/encode path.
    GpuResidencyState gpuResidencyState() const noexcept;
    ReadbackResult requestReadback(const QRect& region);
signals:
    void updated();
    void regionFailed(QRect sourceRegion);
private:
    struct Key {
        int level = 0, x = 0, y = 0;
        bool operator==(const Key&) const = default;
        friend size_t qHash(const Key& k, size_t seed = 0) noexcept {
            return qHashMulti(seed, k.level, k.x, k.y);
        }
    };
    struct Tile { QImage raw, display; QRect region; qint64 cost = 0; quint64 used = 0; };
    QList<Key> keysFor(int level, const QRect& region) const;
    QRect coreRect(Key key) const;
    void pump();
    void trim();
    std::shared_ptr<const core::IImagePyramid> m_provider;
    QList<QSize> m_sizes;
    QImage m_overview;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic_bool> m_cancel;
    quint64 m_generation = 0, m_tick = 0;
    int m_running = 0, m_concurrency = 3;
    QHash<Key, Tile> m_cache;
    QSet<Key> m_inflight, m_failed, m_attempted;
    QList<Key> m_visible;
    std::array<QList<Key>, 3> m_interests;
    qint64 m_budget = 96ll * 1024 * 1024, m_cacheBytes = 0;
    base::PerfContext m_perfContext;
    bool m_perfVisibleComplete = false;
    std::atomic<qint64> m_perfPendingBytes{0};
};
} // namespace janus::ui
