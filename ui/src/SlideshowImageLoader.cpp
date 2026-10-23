#include "SlideshowImageLoader.h"
#include "ImageLoadCoordinator.h"
#include "UiPerf.h"

namespace janus::ui {
struct SlideshowImageLoader::State {
    ImageLoadCoordinator* loader = nullptr;
};
SlideshowImageLoader::SlideshowImageLoader(core::IImageSourceRegistry* sources, QObject* parent)
    : QObject(parent), m_state(std::make_unique<State>()) {
    ImageLoadCoordinator::Options options;
    // Missing current frames retain immediate admission and parallel prefetch.
    // Once current is cached/finished, defer new neighbors so a same-stack close can
    // cancel them before any codec starts.
    options.deferRequestDispatch = true;
    // Experimental until an end-to-end A/B capture meets the acceptance gate.
    options.foregroundPrimary = qgetenv("JANUS_EXPERIMENTAL_FOREGROUND_LANE") == "1";
    m_state->loader = new ImageLoadCoordinator(sources, options, this);
    connect(m_state->loader, &ImageLoadCoordinator::imageFailed, this,
            &SlideshowImageLoader::imageFailed);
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
