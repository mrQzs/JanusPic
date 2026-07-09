#include "ThumbnailLoader.h"

#include "janus/core/IImageSource.h"

#include <QImage>

namespace janus::ui {

ThumbnailLoader::ThumbnailLoader(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QObject(parent), m_registry(registry) {
    m_pool.setMaxThreadCount(4);
}

ThumbnailLoader::~ThumbnailLoader() {
    m_pool.clear();
    m_pool.waitForDone();   // 等在跑的任务结束（任务里 invokeMethod 仅投递事件）
}

void ThumbnailLoader::clearPending() {
    m_generation.fetch_add(1, std::memory_order_relaxed);   // R1/T4.4:旧代作废
    m_pool.clear();      // 丢弃旧目录排队中（尚未开始）的解码任务，避免拖慢新目录
    m_inFlight.clear();
}

void ThumbnailLoader::request(const QString& path, int edgePx) {
    if (path.isEmpty() || !m_registry) return;
    if (m_inFlight.contains(path)) return;
    m_inFlight.insert(path);

    auto* registry = m_registry;
    const int edge  = edgePx;
    const QString p = path;

    const quint64 gen = m_generation.load(std::memory_order_relaxed);
    m_pool.start([this, registry, p, edge, gen]() {
        QImage thumb;
        if (auto stream = registry->open(p)) {
            const QImage full = stream->readFrame(0);
            if (!full.isNull())
                thumb = full.scaled(edge, edge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        QMetaObject::invokeMethod(this, [this, p, thumb, gen]() {
            // R1/T4.4:旧代回投丢弃(in-flight 已在 clearPending 清空,勿动新代)。
            if (gen != m_generation.load(std::memory_order_relaxed)) return;
            m_inFlight.remove(p);
            if (!thumb.isNull()) emit ready(p, thumb);
        }, Qt::QueuedConnection);
    });
}

}  // namespace janus::ui
