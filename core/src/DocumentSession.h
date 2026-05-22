#pragma once

#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/FrameCache.h"

#include <QObject>
#include <QSet>
#include <QThreadPool>

namespace janus::base   { class ILogger; }
namespace janus::plugin { class IEventBus; }

namespace janus::core {

class DocumentSession final : public QObject, public IDocumentSession {
    Q_OBJECT
public:
    DocumentSession(IImageSourceRegistry*        registry,
                    janus::plugin::IEventBus*    bus,
                    janus::base::ILogger*        logger);
    ~DocumentSession() override;

    bool    open(const QString& filePath) override;   // 受理即 true（解码成败走事件）
    void    close() override;
    bool    isOpen() const noexcept override { return !m_currentPath.isEmpty(); }
    QString currentPath() const override { return m_currentPath; }
    QImage  currentImage() const override { return m_currentImage; }
    void    prefetch(const QStringList& paths) override;
    void    setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) override;

private:
    void   requestDecode(const QString& path);                  // 缓存/在飞去重后提交 worker
    void   onFrameReady(const QString& path, const QImage& img); // GUI 线程
    QImage decode(const QString& path) const;                   // worker 安全

    IImageSourceRegistry*        m_registry = nullptr;
    janus::plugin::IEventBus*    m_bus      = nullptr;
    janus::base::ILogger*        m_logger   = nullptr;
    QString                      m_currentPath;
    QImage                       m_currentImage;
    FrameCache                   m_cache;
    QThreadPool                  m_pool;
    QSet<QString>                m_inFlight;   // 仅 GUI 线程访问
};

}  // namespace janus::core
