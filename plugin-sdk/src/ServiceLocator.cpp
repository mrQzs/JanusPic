#include "janus/plugin/ServiceLocator.h"

#include <QCoreApplication>
#include <QThread>

#include <utility>

namespace janus::plugin {

ServiceLocator::ServiceLocator()  = default;
ServiceLocator::~ServiceLocator() = default;

void ServiceLocator::registerLazyProvider(const QString& iface, LazyServiceLoader loader) {
    if (iface.isEmpty() || !loader)
        return;
    std::scoped_lock lock(m_mutex);
    m_lazyProviders.insert(iface, std::move(loader));
}

void ServiceLocator::unregisterLazyProvider(const QString& iface) {
    if (iface.isEmpty())
        return;
    std::scoped_lock lock(m_mutex);
    m_lazyProviders.remove(iface);
}

bool ServiceLocator::hasRegisteredService(const QString& iface) const {
    if (iface.isEmpty())
        return false;
    std::scoped_lock lock(m_mutex);
    return m_services.value(iface, nullptr) != nullptr;
}

bool ServiceLocator::hasLazyProvider(const QString& iface) const {
    if (iface.isEmpty())
        return false;
    std::scoped_lock lock(m_mutex);
    return m_lazyProviders.contains(iface);
}

void ServiceLocator::registerServiceVoid(const QString& iface, void* svc) {
    std::scoped_lock lock(m_mutex);
    m_services.insert(iface, svc);
    if (svc != nullptr)
        m_lazyProviders.remove(iface);
}

void* ServiceLocator::getServiceVoid(const QString& iface) const {
    LazyServiceLoader loader;
    {
        std::scoped_lock lock(m_mutex);
        if (auto it = m_services.constFind(iface); it != m_services.constEnd() && it.value() != nullptr)
            return it.value();
        auto* app = QCoreApplication::instance();
        const bool onMainThread = (!app || QThread::currentThread() == app->thread());
        if (onMainThread) {
            if (auto pit = m_lazyProviders.find(iface); pit != m_lazyProviders.end()) {
                loader = pit.value();
                m_lazyProviders.erase(pit);
            }
        }
    }
    if (loader) {
        try {
            loader();
        } catch (...) {
        }
        std::scoped_lock lock(m_mutex);
        void* resolved = m_services.value(iface, nullptr);
        if (resolved == nullptr && !m_lazyProviders.contains(iface)) {
            // Preserve lazy loader on transient initialization failure so future retries remain possible.
            m_lazyProviders.insert(iface, std::move(loader));
        }
        return resolved;
    }
    return nullptr;
}

void ServiceLocator::unregisterService(const QString& iface) {
    std::scoped_lock lock(m_mutex);
    m_services.remove(iface);
}

}  // namespace janus::plugin
