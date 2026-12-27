#include "PyramidRenderer.h"
#include "UiPerf.h"

#include <QColorSpace>
#include <QPainter>
#include <QRunnable>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace janus::ui {
namespace { constexpr int TileSide = 256; }

PyramidRenderer::PyramidRenderer(QObject* parent) : QObject(parent) {
    m_pool.setMaxThreadCount(3);
    m_pool.setExpiryTimeout(5000);
}
PyramidRenderer::~PyramidRenderer() {
    base::PerfScope drain("ui.pyramid.destroy_drain", m_perfContext);
    if (m_cancel) m_cancel->store(true);
    m_pool.waitForDone(); // queued replies have this QObject as their context
}
void PyramidRenderer::clear() {
    resetSource();
    emit sourceChanged(m_generation);
}
void PyramidRenderer::resetSource() {
    base::perfInstant("ui.pyramid.cancel_generation", m_perfContext, qint64(m_generation));
    if (m_cancel) m_cancel->store(true);
    ++m_generation;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_provider.reset(); m_sizes.clear(); m_rawOverview = {}; m_overview = {};
    m_cache.clear(); m_cacheBytes = 0;
    m_perfVisibleComplete = false;
    perf::counter(this, "perfCacheBytes", "ui.pyramid.cache_unique_bytes", 0, m_perfContext);
    if (perf::observing()) setProperty("perfVisibleComplete", false);
    m_inflight.clear(); m_failed.clear(); m_visible.clear(); m_attempted.clear();
    for (auto& interest : m_interests) interest.clear();
    // m_running counts old generations too, so rapid replacement cannot queue
    // an unbounded number of stale reads behind the worker limit.
}
void PyramidRenderer::setSource(std::shared_ptr<const core::IImagePyramid> provider,
                                const QImage& overview) {
    base::PerfScope scope("ui.pyramid.set_source", m_perfContext);
    resetSource();
    const bool installed = [&] {
        if (!provider) return false;
        const auto sizes = provider->levelSizes();
        if (sizes.isEmpty() || sizes.size() > 64) return false;
        QSize previous;
        for (const QSize size : sizes) {
            if (size.isEmpty() || (!previous.isEmpty()
                && (size.width() > previous.width() || size.height() > previous.height()
                    || size == previous))) return false;
            previous = size;
        }
        m_provider = std::move(provider); m_sizes = sizes;
        // Preview inputs are also bounded defensively; never convert a full deep
        // raster before scaling it down.
        if (!overview.isNull()) {
            m_rawOverview = overview.scaled(1024, 1024, Qt::KeepAspectRatio,
                                            Qt::SmoothTransformation);
            m_overview = core::convertImageForDisplay(m_rawOverview, m_displayProfile, m_displayColorSettings)
                             .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }
        return true;
    }();
    const quint64 generation = m_generation;
    emit sourceChanged(generation);
    if (installed && generation == m_generation) emit updated();
}
void PyramidRenderer::setDisplayColor(const core::DisplayProfileInfo& profile,
                                      const core::DisplayColorSettings& settings) {
    if (m_displayProfile.sameDisplayTransform(profile) && m_displayColorSettings == settings)
        return;
    m_displayProfile = profile;
    m_displayColorSettings = settings;
    if (!m_provider) return;
    if (m_cancel) m_cancel->store(true);
    ++m_generation;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_cache.clear(); m_cacheBytes = 0;
    m_perfVisibleComplete = false;
    perf::counter(this, "perfCacheBytes", "ui.pyramid.cache_unique_bytes", 0, m_perfContext);
    if (perf::observing()) setProperty("perfVisibleComplete", false);
    m_inflight.clear(); m_failed.clear(); m_attempted.clear();
    if (!m_rawOverview.isNull()) {
        m_overview = core::convertImageForDisplay(m_rawOverview, m_displayProfile, m_displayColorSettings)
                         .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    const quint64 generation = m_generation;
    emit sourceChanged(generation);
    if (generation == m_generation) {
        emit updated();
        pump();
    }
}
QSize PyramidRenderer::sourceSize() const { return m_sizes.isEmpty() ? QSize() : m_sizes.first(); }
void PyramidRenderer::setCacheBudget(qint64 bytes) {
    m_budget = std::max<qint64>(1, bytes); trim();
}
void PyramidRenderer::setConcurrencyLimit(int count) {
    m_concurrency = std::clamp(count, 1, 3);
    m_pool.setMaxThreadCount(m_concurrency);
    pump();
}
int PyramidRenderer::chooseLevel(const QList<QSize>& sizes, qreal scale) {
    if (sizes.isEmpty()) return -1;
    if (!std::isfinite(scale) || scale <= 0) return 0;
    const QSize full = sizes.first();
    if (full.isEmpty()) return -1;
    int result = 0;
    for (int i = 1; i < sizes.size(); ++i) {
        const qreal ratio = std::min(qreal(sizes[i].width()) / full.width(),
                                     qreal(sizes[i].height()) / full.height());
        if (ratio >= scale) result = i;
        else break;
    }
    return result;
}
QRect PyramidRenderer::coreRect(Key key) const {
    return QRect(key.x * TileSide, key.y * TileSide, TileSide, TileSide)
        .intersected(QRect(QPoint(), m_sizes.value(key.level)));
}
QRect PyramidRenderer::sampleRect(Key key) const {
    return coreRect(key).adjusted(-1, -1, 1, 1)
        .intersected(QRect(QPoint(), m_sizes.value(key.level)));
}
QList<PyramidRenderer::Key> PyramidRenderer::keysFor(int level, const QRect& region) const {
    QList<Key> result;
    const QRect clipped = region.intersected(QRect(QPoint(), m_sizes.value(level)));
    if (clipped.isEmpty()) return result;
    for (int y = clipped.top() / TileSide; y <= clipped.bottom() / TileSide; ++y)
        for (int x = clipped.left() / TileSide; x <= clipped.right() / TileSide; ++x)
            result.append(Key{level, x, y});
    const QPoint center = clipped.center();
    std::stable_sort(result.begin(), result.end(), [center](Key a, Key b) {
        const auto distance = [center](Key k) {
            const qint64 dx = qint64(k.x) * TileSide + TileSide / 2 - center.x();
            const qint64 dy = qint64(k.y) * TileSide + TileSide / 2 - center.y();
            return dx * dx + dy * dy;
        };
        return distance(a) < distance(b);
    });
    return result;
}
PyramidRenderer::ViewportSelection PyramidRenderer::selectViewport(const QRectF& visibleSource,
                                                                   qreal scale) {
    if (visibleSource.isEmpty() || !std::isfinite(visibleSource.x())
        || !std::isfinite(visibleSource.y()) || !std::isfinite(visibleSource.width())
        || !std::isfinite(visibleSource.height()) || !std::isfinite(visibleSource.right())
        || !std::isfinite(visibleSource.bottom())) {
        m_visible.clear();
        return ViewportSelection::Empty;
    }
    const int level = chooseLevel(m_sizes, scale);
    if (level < 0) return ViewportSelection::Empty;
    const QSize full = sourceSize(), size = m_sizes[level];
    const qreal rx = qreal(size.width()) / full.width();
    const qreal ry = qreal(size.height()) / full.height();
    const QRectF visible = visibleSource.intersected(QRectF(QPointF(), full));
    if (visible.isEmpty()) { m_visible.clear(); return ViewportSelection::Empty; }
    const QRect levelRect = QRectF(visible.x() * rx, visible.y() * ry,
                                  visible.width() * rx, visible.height() * ry).toAlignedRect();
    // Sparse pyramids can have a very large gap between levels. Never enumerate
    // millions of full-resolution tiles just to fit such a page on screen.
    const qint64 columns = (qint64(levelRect.width()) + TileSide - 1) / TileSide + 1;
    const qint64 rows = (qint64(levelRect.height()) + TileSide - 1) / TileSide + 1;
    if (columns * rows > 2048) {
        m_visible.clear();
        return ViewportSelection::Overview;
    }
    const auto wanted = keysFor(level, levelRect);
    if (wanted.isEmpty()) {
        m_visible.clear();
        return ViewportSelection::Empty;
    }
    if (wanted != m_visible) {
        m_visible = wanted; m_attempted.clear(); m_perfVisibleComplete = false;
        if (perf::observing()) {
            setProperty("perfVisibleComplete", false);
            base::perfInstant("ui.pyramid.viewport_request", m_perfContext, level);
        }
    }
    return ViewportSelection::Tiles;
}
void PyramidRenderer::requestViewport(const QRectF& visibleSource, qreal scale) {
    if (selectViewport(visibleSource, scale) != ViewportSelection::Empty) pump();
}
QList<PyramidRenderer::VisibleTile> PyramidRenderer::visibleTiles() const {
    QList<VisibleTile> tiles;
    tiles.reserve(m_visible.size());
    const QSize full = sourceSize();
    for (const Key key : m_visible) {
        const QSize size = m_sizes[key.level];
        const qreal rx = qreal(size.width()) / full.width();
        const qreal ry = qreal(size.height()) / full.height();
        const QRect core = coreRect(key), sample = sampleRect(key);
        tiles.append({key, core, sample,
            QRectF(core.x() / rx, core.y() / ry, core.width() / rx, core.height() / ry),
            QRectF(sample.x() / rx, sample.y() / ry, sample.width() / rx, sample.height() / ry)});
    }
    return tiles;
}
QImage PyramidRenderer::cachedDisplayTile(quint64 expectedGeneration, TileKey key) {
    if (expectedGeneration != m_generation) return {};
    auto tile = m_cache.find(key);
    if (tile == m_cache.end()) return {};
    tile->used = ++m_tick;
    return tile->display;
}
void PyramidRenderer::paint(QPainter* p, const QRectF& visibleSource, qreal scale) {
    base::PerfScope scope("ui.pyramid.paint", m_perfContext);
    const auto selection = selectViewport(visibleSource, scale);
    m_visibleReady = m_visibleTotal = 0;
    if (selection == ViewportSelection::Empty) return;
    const QSize full = sourceSize();
    const bool hasClip = p->hasClipping();
    const QRectF clipRect = hasClip ? p->clipBoundingRect() : QRectF();
    if (selection == ViewportSelection::Overview) {
        if (!hasClip || QRectF(QPointF(), full).intersects(clipRect))
            p->drawImage(QRectF(QPointF(), full), m_overview, QRectF(m_overview.rect()));
        pump(); return;
    }
    m_visibleTotal = int(m_visible.size());
    const int level = m_visible.first().level;
    const QSize size = m_sizes[level];
    const qreal rx = qreal(size.width()) / full.width();
    const qreal ry = qreal(size.height()) / full.height();
    bool complete = !m_visible.isEmpty();
    p->save();
    p->setRenderHint(QPainter::Antialiasing, false);
    p->setRenderHint(QPainter::SmoothPixmapTransform, true);
    for (const Key key : std::as_const(m_visible)) {
        const QRect core = coreRect(key);
        const QRectF target(core.x() / rx, core.y() / ry, core.width() / rx, core.height() / ry);
        auto it = m_cache.find(key);
        if (it == m_cache.end()) {
            complete = false;
        } else {
            ++m_visibleReady;
            it->used = ++m_tick;
        }
        if (hasClip && !target.intersects(clipRect)) continue;
        p->save();
        p->setClipRect(target, Qt::IntersectClip);
        if (it != m_cache.end()) {
            const QRect r = it->region;
            p->drawImage(QRectF(r.x() / rx, r.y() / ry, r.width() / rx, r.height() / ry),
                         it->display, QRectF(it->display.rect()));
        } else if (!m_overview.isNull()) {
            // A tile replaces the overview, rather than blending a second
            // transparent image over it. Halo pixels only supply interpolation.
            p->drawImage(QRectF(QPointF(), full), m_overview, QRectF(m_overview.rect()));
        }
        p->restore();
    }
    p->restore();
    if (perf::observing() && complete && !m_perfVisibleComplete) {
        m_perfVisibleComplete = true;
        setProperty("perfVisibleComplete", true);
        base::perfInstant("ui.pyramid.visible_complete_paint", m_perfContext, level);
    }
    pump();
}
void PyramidRenderer::requestRegion(const QRect& region, int interest) {
    if (interest < 0 || interest >= int(m_interests.size())) return;
    const auto wanted = (region.width() <= 512 && region.height() <= 512)
        ? keysFor(0, region) : QList<Key>();
    if (m_interests[interest] != wanted) {
        for (Key key : wanted) m_attempted.remove(key);
        m_interests[interest] = wanted;
    }
    pump();
}
QImage PyramidRenderer::cachedRegion(const QRect& region) {
    base::PerfScope scope("ui.pyramid.assemble_roi", m_perfContext);
    if (region.isEmpty() || region.width() > 512 || region.height() > 512
        || !QRect(QPoint(), sourceSize()).contains(region)) return {};
    const auto keys = keysFor(0, region);
    if (keys.isEmpty()) return {};
    for (Key key : keys) if (!m_cache.contains(key)) return {};
    const QImage& first = m_cache[keys.first()].raw;
    QImage result(region.size(), first.format());
    if (result.isNull()) return {};
    result.setColorSpace(first.colorSpace());
    result.setColorTable(first.colorTable());
    const int bpp = first.depth() / 8;
    if (bpp == 0) { // monochrome sources: preserve their palette and exact values
        for (int y = 0; y < region.height(); ++y)
            for (int x = 0; x < region.width(); ++x) {
                Key key{0, (x + region.x()) / TileSide, (y + region.y()) / TileSide};
                const auto& tile = m_cache[key];
                result.setPixel(x, y, tile.raw.pixelIndex(QPoint(x, y) + region.topLeft() - tile.region.topLeft()));
            }
    } else for (Key key : keys) {
        auto& tile = m_cache[key]; tile.used = ++m_tick;
        if (tile.raw.format() != result.format()) return {};
        const QRect part = coreRect(key).intersected(region);
        for (int y = part.top(); y <= part.bottom(); ++y)
            std::memcpy(result.scanLine(y - region.y()) + (part.x() - region.x()) * bpp,
                        tile.raw.constScanLine(y - tile.region.y()) + (part.x() - tile.region.x()) * bpp,
                        size_t(part.width()) * bpp);
    }
    return result;
}
bool PyramidRenderer::cachedColor(QPoint point, QColor& color) {
    if (!QRect(QPoint(), sourceSize()).contains(point)) return false;
    auto it = m_cache.find(Key{0, point.x() / TileSide, point.y() / TileSide});
    if (it == m_cache.end()) return false;
    it->used = ++m_tick;
    color = it->raw.pixelColor(point - it->region.topLeft());
    return true;
}
PyramidRenderer::GpuResidencyState PyramidRenderer::gpuResidencyState() const noexcept {
    // This scheduler owns only CPU images. RhiResidencyWidget may separately
    // cache display textures; those do not replace its exact source/ROI data.
    return m_provider ? GpuResidencyState::CpuFallback : GpuResidencyState::Unavailable;
}
PyramidRenderer::ReadbackResult PyramidRenderer::requestReadback(const QRect& region) {
    if (!m_provider) {
        return {ReadbackSource::None, {}, QStringLiteral("No image source is available.")};
    }
    const QImage image = cachedRegion(region);
    if (image.isNull()) {
        return {ReadbackSource::None,
                {},
                QStringLiteral("GPU readback is unavailable and the CPU tile cache is incomplete.")};
    }
    return {ReadbackSource::CpuFallback, image, {}};
}
void PyramidRenderer::trim() {
    base::PerfScope scope("ui.pyramid.trim", m_perfContext);
    while (m_cacheBytes > m_budget && !m_cache.isEmpty()) {
        auto oldest = m_cache.begin();
        for (auto it = m_cache.begin(); it != m_cache.end(); ++it)
            if (it->used < oldest->used) oldest = it;
        m_cacheBytes -= oldest->cost; m_cache.erase(oldest);
    }
    perf::counter(this, "perfCacheBytes", "ui.pyramid.cache_unique_bytes", m_cacheBytes, m_perfContext);
}
void PyramidRenderer::pump() {
    if (!m_provider || m_running >= m_concurrency) return;
    QList<Key> wanted;
    // Click completion is independent of subsequent hover/loupe movement.
    for (int i = 2; i >= 0; --i) wanted.append(m_interests[i]);
    wanted.append(m_visible);
    for (Key key : wanted) {
        if (m_running >= m_concurrency) break;
        if (m_cache.contains(key) || m_inflight.contains(key) || m_failed.contains(key)
            || m_attempted.contains(key)) continue;
        const QRect region = sampleRect(key);
        const auto provider = m_provider;
        const auto cancel = m_cancel;
        const quint64 generation = m_generation;
        const auto profile = m_displayProfile;
        const auto settings = m_displayColorSettings;
        const auto trace = base::perfNewContext(m_perfContext);
        base::perfInstant("ui.pyramid.tile_submit", trace, qint64(generation));
        base::perfCounter("ui.pyramid.tile_level", key.level, trace);
        m_inflight.insert(key); m_attempted.insert(key); ++m_running;
        perf::counter(this, "perfInFlight", "ui.pyramid.inflight", m_running, m_perfContext);
        m_pool.start(QRunnable::create([this, provider, cancel, generation, key, region, profile, settings, trace] {
            base::perfInstant("ui.pyramid.tile_worker_start", trace);
            base::PerfScope work("ui.pyramid.tile_work", trace);
            QImage raw, display;
            try {
                if (!cancel->load()) {
                    base::PerfScope read("ui.pyramid.read_region", trace);
                    raw = provider->readRegion(key.level, region, cancel.get());
                    if (cancel->load()) read.outcome("cancelled");
                    else if (raw.isNull() || raw.size() != region.size()) read.outcome("failed");
                }
                if (!cancel->load() && raw.size() == region.size()) {
                    base::PerfScope convert("ui.pyramid.display_convert", trace, raw.sizeInBytes());
                    display = core::convertImageForDisplay(raw, profile, settings)
                                  .convertToFormat(QImage::Format_ARGB32_Premultiplied);
                    if (display.isNull()) convert.outcome("failed");
                } else raw = {};
            } catch (...) { raw = {}; }
            if (cancel->load()) work.outcome("cancelled");
            else if (raw.isNull() || display.isNull()) work.outcome("failed");
            const qint64 pending = perf::uniqueImageBytes({&raw, &display});
            if (perf::observing()) {
                base::perfCounter("ui.pyramid.pending_delivery_unique_bytes", m_perfPendingBytes.fetch_add(pending) + pending, trace);
                base::perfInstant("ui.pyramid.tile_posted", trace);
            }
            QMetaObject::invokeMethod(this, [this, generation, key, region, raw, display, trace, pending] {
                base::PerfScope deliver("ui.pyramid.gui_delivery", trace);
                if (perf::observing()) base::perfCounter("ui.pyramid.pending_delivery_unique_bytes", m_perfPendingBytes.fetch_sub(pending) - pending, trace);
                --m_running;
                perf::counter(this, "perfInFlight", "ui.pyramid.inflight", m_running, m_perfContext);
                if (generation == m_generation) {
                    m_inflight.remove(key);
                    if (!raw.isNull() && !display.isNull()) {
                        // Shared raw/display storage is only charged once.
                        const qint64 cost = raw.sizeInBytes()
                            + (raw.constBits() == display.constBits() ? 0 : display.sizeInBytes());
                        if (cost <= m_budget) {
                            m_cache.insert(key, Tile{raw, display, region, cost, ++m_tick});
                            m_cacheBytes += cost; trim();
                        } else {
                            deliver.outcome("failed");
                            m_failed.insert(key);
                        }
                    } else {
                        deliver.outcome("failed");
                        m_failed.insert(key);
                        if (key.level == 0) emit regionFailed(region);
                    }
                    emit updated();
                } else deliver.outcome("stale");
                pump();
            }, Qt::QueuedConnection);
        }));
    }
}
} // namespace janus::ui
