#include "ThumbnailLoader.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"

#include <QDebug>
#include <QImage>

#include <exception>

namespace janus::ui {

ThumbnailLoader::ThumbnailLoader(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QObject(parent), m_registry(registry) {
    // 缩略图池不再自成 4 路并发；与文档解码/插件算法共享进程预算。
    m_pool.setMaxThreadCount(janus::base::heavyWorkLimit());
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
        try {
            janus::base::HeavyWorkPermit permit;
            if (auto stream = registry->open(p)) {
                // R1/T2.6:解码级降采样——读头(open 已轻)按 KeepAspectRatio 算
                // 保比例目标再 readFrameScaled(setScaledSize 语义不保比例,直传
                // edge×edge 会拉方);JPEG 直达 DCT 缩放,大图目录缩略不再全解。
                // 读头无尺寸(个别格式)回退全解后缩(语义不变)。
                const QSize full = stream->size();
                if (edge > 0 && full.isValid() &&
                    (full.width() > edge || full.height() > edge)) {
                    const QSize target = full.scaled(edge, edge, Qt::KeepAspectRatio);
                    thumb = stream->readFrameScaled(0, target);
                } else {
                    const QImage img = stream->readFrame(0);
                    if (!img.isNull() && edge > 0)
                        thumb = img.scaled(edge, edge, Qt::KeepAspectRatio,
                                           Qt::SmoothTransformation);
                }
            }
        } catch (const std::exception& e) {
            qWarning() << "Thumbnail decode threw for" << p << ':' << e.what();
        } catch (...) {
            qWarning() << "Thumbnail decode threw an unknown exception for" << p;
        }
        QMetaObject::invokeMethod(this, [this, p, thumb, gen]() {
            // R1/T4.4:旧代回投丢弃(in-flight 已在 clearPending 清空,勿动新代)。
            if (gen != m_generation.load(std::memory_order_relaxed)) return;
            m_inFlight.remove(p);
            if (!thumb.isNull()) emit ready(p, thumb);
            else emit failed(p);   // 失败也必发信号:模型据此清登记并有限重试
        }, Qt::QueuedConnection);
    });
}

}  // namespace janus::ui
