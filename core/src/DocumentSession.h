#pragma once

#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/FrameCache.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QThreadPool>

namespace janus::base   { class ILogger; }
namespace janus::plugin { class IEventBus; }

namespace janus::core {

class DocumentSession final : public QObject, public IDocumentSession {
    Q_OBJECT
public:
    // precisionPipeline:16d 逃生舱(D2),false=全链降 8。构造读定,重启生效。
    DocumentSession(IImageSourceRegistry*        registry,
                    janus::plugin::IEventBus*    bus,
                    janus::base::ILogger*        logger,
                    bool                         precisionPipeline = true);
    ~DocumentSession() override;

    bool    open(const QString& filePath) override;   // 受理即 true（解码成败走事件）
    void    close() override;
    bool    isOpen() const noexcept override { return !m_currentPath.isEmpty(); }
    QString currentPath() const override { return m_currentPath; }
    QImage  currentImage() const override { return m_currentImage; }
    void    prefetch(const QStringList& paths) override;
    void    setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) override;
    void    invalidate(const QString& filePath) override;
    void    setDecodeThreads(int n) override;         // A6:钳 1..16

    int decodeThreadsForTest() const { return m_pool.maxThreadCount(); }

private:
    void   requestDecode(const QString& path);                  // 缓存/在飞去重后提交 worker
    void   onFrameReady(const QString& path, const QImage& img, int generation); // GUI 线程
    QImage decode(const QString& path) const;                   // worker 安全

    IImageSourceRegistry*        m_registry = nullptr;
    janus::plugin::IEventBus*    m_bus      = nullptr;
    janus::base::ILogger*        m_logger   = nullptr;
    QString                      m_currentPath;
    QImage                       m_currentImage;
    FrameCache                   m_cache;
    QThreadPool                  m_pool;
    const bool                   m_precisionPipeline = true;   // 构造后只读,worker 可安全访问
    QSet<QString>                m_inFlight;   // 仅 GUI 线程访问
    QHash<QString, int>          m_generation; // 路径代际：invalidate 递增，飞行中旧结果按代丢弃
};

}  // namespace janus::core
