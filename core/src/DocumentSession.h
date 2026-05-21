#pragma once

#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"

namespace janus::base   { class ILogger; }
namespace janus::plugin { class IEventBus; }

namespace janus::core {

class DocumentSession final : public IDocumentSession {
public:
    DocumentSession(IImageSourceRegistry*        registry,
                    janus::plugin::IEventBus*    bus,
                    janus::base::ILogger*        logger);

    bool    open(const QString& filePath) override;
    void    close() override;
    bool    isOpen() const noexcept override { return !m_currentPath.isEmpty(); }
    QString currentPath() const override { return m_currentPath; }
    QImage  currentImage() const override { return m_currentImage; }

private:
    IImageSourceRegistry*        m_registry = nullptr;
    janus::plugin::IEventBus*    m_bus      = nullptr;
    janus::base::ILogger*        m_logger   = nullptr;
    QString                      m_currentPath;
    QImage                       m_currentImage;
};

}  // namespace janus::core
