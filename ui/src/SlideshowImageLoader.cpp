#include "SlideshowImageLoader.h"
#include "ImageLoadCoordinator.h"
#include "UiPerf.h"

namespace janus::ui {
struct SlideshowImageLoader::State {
    ImageLoadCoordinator* loader = nullptr;
};
SlideshowImageLoader::SlideshowImageLoader(core::IImageSourceRegistry* sources, QObject* parent)
    : QObject(parent), m_state(std::make_unique<State>()) {
    m_state->loader = new ImageLoadCoordinator(sources, {}, this);
    connect(m_state->loader, &ImageLoadCoordinator::imageReady, this,
        [this](const QString& path, const QImage& image, const QString& exif) {
            perf::setContext(this, perf::context(m_state->loader));
            emit imageReady(path, image, exif);
        });
    connect(m_state->loader, &ImageLoadCoordinator::inventoryChanged, this, [this] {
        if (!perf::observing()) return;
        for (const auto* property : {"perfCacheBytes", "perfCacheCount", "perfInFlight", "perfQueued",
                                     "perfPendingBytes", "perfProcessingBytes"})
            setProperty(property, m_state->loader->property(property));
    });
    connect(m_state->loader, &ImageLoadCoordinator::drained, this, [this] {
        if (perf::observing()) setProperty("perfDrained", true);
        emit drained();
    });
}
SlideshowImageLoader::~SlideshowImageLoader() {
    base::PerfScope drain("ui.slideshow.destroy_drain", perf::context(this));
    delete m_state->loader;
}
void SlideshowImageLoader::request(const QString& path, const QStringList& neighbors, const QSize& viewport) {
    m_state->loader->request({path}, neighbors.mid(0, 2), viewport);
}
bool SlideshowImageLoader::busy() const { return m_state->loader->busy(); }
void SlideshowImageLoader::shutdown() { m_state->loader->shutdown(); }
} // namespace janus::ui
