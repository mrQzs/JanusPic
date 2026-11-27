#pragma once

#include "janus/core/DisplayColor.h"
#include "janus/core/IImagePyramid.h"
#include "janus/base/PerfTrace.h"
#include "janus/ui/janus_ui_export.h"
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
class JANUS_UI_API PyramidRenderer final : public QObject {
    Q_OBJECT
public:
    struct TileKey {
        int level = 0, x = 0, y = 0;
        bool operator==(const TileKey&) const = default;
        friend size_t qHash(const TileKey& key, size_t seed = 0) noexcept {
            return qHashMulti(seed, key.level, key.x, key.y);
        }
    };
    // Metadata only: these entries never retain image storage. coreRect and
    // sampleRect use level pixels; sampleRect includes the clipped one-pixel
    // interpolation halo. Source rectangles use original level-zero pixels.
    struct VisibleTile {
        TileKey key;
        QRect coreRect, sampleRect;
        QRectF sourceRect, sampleSourceRect;
    };
    // This class owns the bounded CPU tile cache and optional QPainter path.
    // CpuFallback describes its own storage. RhiResidencyWidget independently
    // owns display textures; their presence does not change source/ROI reads.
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
    void setDisplayColor(const core::DisplayProfileInfo& profile,
                         const core::DisplayColorSettings& settings);
    void clear();
    quint64 generation() const noexcept { return m_generation; }
    QSize sourceSize() const;
    QImage overview() const { return m_overview; }
    void setCacheBudget(qint64 bytes);
    void setConcurrencyLimit(int count);
    qint64 cacheBytes() const { return m_cacheBytes; }
    int inFlight() const { return m_running; }
    int cacheCount() const { return m_cache.size(); }
    void setPerfContextForDiagnostics(base::PerfContext context) { m_perfContext = base::perfNewContext(context); }
    static int chooseLevel(const QList<QSize>& sizes, qreal pixelsPerSourcePixel);
    // Select and schedule the viewport independently of a paint device. Scale
    // is physical display pixels per source pixel (including the viewport DPR).
    // Source generation does not change on viewport changes.
    void requestViewport(const QRectF& visibleSource, qreal pixelsPerSourcePixel);
    QList<VisibleTile> visibleTiles() const;
    // GUI-thread cache lookup only: no decoding or pixel conversion. Returned
    // display images are implicitly shared ARGB32 premultiplied copies. Keep
    // them only through upload; retaining them would extend cache allocations
    // beyond eviction. The expected generation prevents stale-key aliasing.
    QImage cachedDisplayTile(quint64 expectedGeneration, TileKey key);
    void paint(QPainter* painter, const QRectF& visibleSource,
               qreal pixelsPerSourcePixel);
    // Separate bounded interests for loupe, hover and a pending click. Reads
    // only return complete original-precision regions already in the cache.
    void requestRegion(const QRect& region, int interest = 0);
    QImage cachedRegion(const QRect& region);
    bool cachedColor(QPoint sourcePixel, QColor& color);
    // No GPU texture is allocated by this class. Reads use complete cached
    // source-precision regions, or explicitly fail so callers can use their
    // existing source/encode path. GPU display textures are not source data.
    GpuResidencyState gpuResidencyState() const noexcept;
    ReadbackResult requestReadback(const QRect& region);
    // B3-02:最近一次 QPainter 绘制时可见瓦片的就绪数 / 总数(总览层或无瓦片时 0 / 0)。
    // 只在绘制里记下,不发信号(避免「绘制 → 通知 → 再绘制」循环)。
    int visibleTilesReady() const noexcept { return m_visibleReady; }
    int visibleTilesTotal() const noexcept { return m_visibleTotal; }

signals:
    // Emitted once after clear/setSource reaches its final observable state.
    void sourceChanged(quint64 generation);
    void updated();
    void regionFailed(QRect sourceRegion);
private:
    using Key = TileKey;
    enum class ViewportSelection { Empty, Overview, Tiles };
    struct Tile { QImage raw, display; QRect region; qint64 cost = 0; quint64 used = 0; };
    void resetSource();
    ViewportSelection selectViewport(const QRectF& visibleSource, qreal scale);
    QList<Key> keysFor(int level, const QRect& region) const;
    QRect coreRect(Key key) const;
    QRect sampleRect(Key key) const;
    void pump();
    void trim();
    std::shared_ptr<const core::IImagePyramid> m_provider;
    QList<QSize> m_sizes;
    QImage m_rawOverview;
    QImage m_overview;
    core::DisplayProfileInfo m_displayProfile;
    core::DisplayColorSettings m_displayColorSettings;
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
    int m_visibleReady = 0;
    int m_visibleTotal = 0;
    std::atomic<qint64> m_perfPendingBytes{0};
};
} // namespace janus::ui
