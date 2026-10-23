#pragma once

#include <QImage>
#include <QObject>
#include <QSize>
#include <QStringList>
#include <memory>

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

// GUI-thread coordinator for slideshow image work. The registry must outlive
// this object; destruction cancels and joins its private worker pool.
class SlideshowImageLoader final : public QObject {
    Q_OBJECT
public:
    explicit SlideshowImageLoader(janus::core::IImageSourceRegistry* sources,
                                  QObject* parent = nullptr);
    ~SlideshowImageLoader() override;

    // Only the latest requested path can be published. Up to two neighboring
    // paths are prefetched in parallel and promoted if requested at the same
    // size. Missing current images launch immediately, with parallel prefetch.
    // When the current image is cached or its future has finished, additional
    // launches coalesce until the next GUI turn. Desired paths,
    // obsolete-task cancellation and cache-hit delivery are synchronous.
    // Obsolete paths/sizes are cancelled and cannot populate the cache.
    // physicalViewport is captured by the caller on the GUI thread.
    void request(const QString& path, const QStringList& neighbors,
                 const QSize& physicalViewport);
    bool busy() const;

    // Terminal, nonblocking and idempotent. Stops publishing images immediately;
    // drained is emitted once all outstanding work has returned to this thread.
    void shutdown();

signals:
    void imageReady(const QString& path, const QImage& image, const QString& exifText);
    void imageFailed(const QString& path);   // B11-05:解不出来(放映窗出「无法显示」卡)
    void drained();

private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace janus::ui
