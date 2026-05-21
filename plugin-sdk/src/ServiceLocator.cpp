#include "janus/plugin/ServiceLocator.h"

namespace janus::plugin {

ServiceLocator::ServiceLocator()  = default;
ServiceLocator::~ServiceLocator() = default;

void ServiceLocator::registerServiceVoid(const QString& iface, void* svc) {
    std::scoped_lock lock(m_mutex);
    m_services.insert(iface, svc);
}

void* ServiceLocator::getServiceVoid(const QString& iface) const {
    std::scoped_lock lock(m_mutex);
    return m_services.value(iface, nullptr);
}

void ServiceLocator::unregisterService(const QString& iface) {
    std::scoped_lock lock(m_mutex);
    m_services.remove(iface);
}

}  // namespace janus::plugin
