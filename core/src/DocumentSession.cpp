#include "DocumentSession.h"

#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QVariantMap>

namespace janus::core {

namespace { constexpr auto kLogCat = "janus.core.document"; }

DocumentSession::DocumentSession(IImageSourceRegistry*     registry,
                                 janus::plugin::IEventBus* bus,
                                 janus::base::ILogger*     logger)
    : m_registry(registry), m_bus(bus), m_logger(logger) {}

bool DocumentSession::open(const QString& filePath) {
    if (!m_registry) return false;

    auto stream = m_registry->open(filePath);
    if (!stream) {
        if (m_logger) m_logger->warn(kLogCat, QStringLiteral("no source for %1").arg(filePath));
        if (m_bus) {
            QVariantMap p{{QStringLiteral("path"), filePath},
                          {QStringLiteral("message"), QStringLiteral("no compatible image source")}};
            m_bus->publish(topics::kDocumentError, p);
        }
        return false;
    }
    QImage img = stream->readFrame(0);
    if (img.isNull()) {
        if (m_logger) m_logger->warn(kLogCat, QStringLiteral("decode failed: %1").arg(filePath));
        if (m_bus) {
            QVariantMap p{{QStringLiteral("path"), filePath},
                          {QStringLiteral("message"), QStringLiteral("decode failed")}};
            m_bus->publish(topics::kDocumentError, p);
        }
        return false;
    }
    m_currentPath  = filePath;
    m_currentImage = std::move(img);
    if (m_logger) m_logger->info(kLogCat, QStringLiteral("opened %1").arg(filePath));
    if (m_bus) {
        m_bus->publish(topics::kDocumentOpened, {{QStringLiteral("path"), filePath}});
    }
    return true;
}

void DocumentSession::close() {
    if (!isOpen()) return;
    m_currentPath.clear();
    m_currentImage = QImage();
    if (m_bus) m_bus->publish(topics::kDocumentClosed, {});
}

}  // namespace janus::core
