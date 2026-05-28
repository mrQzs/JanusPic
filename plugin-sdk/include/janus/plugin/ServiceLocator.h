#pragma once

#include "janus/plugin/janus_plugin_export.h"

#include <QHash>
#include <QString>

#include <mutex>
#include <typeinfo>

namespace janus::plugin {

class JANUS_PLUGIN_API IServiceLocator {
public:
    virtual ~IServiceLocator() = default;

    virtual void  registerServiceVoid(const QString& iface, void* svc) = 0;
    virtual void* getServiceVoid(const QString& iface) const = 0;
    virtual void  unregisterService(const QString& iface) = 0;

    template <typename Iface>
    void registerService(Iface* svc) {
        registerServiceVoid(QString::fromUtf8(typeid(Iface).name()),
                            static_cast<void*>(svc));
    }

    template <typename Iface>
    Iface* get() const {
        return static_cast<Iface*>(
            getServiceVoid(QString::fromUtf8(typeid(Iface).name())));
    }

    template <typename Iface>
    void unregisterService() {
        unregisterService(QString::fromUtf8(typeid(Iface).name()));
    }
};

class JANUS_PLUGIN_API ServiceLocator final : public IServiceLocator {
public:
    ServiceLocator();
    ~ServiceLocator() override;

    void  registerServiceVoid(const QString& iface, void* svc) override;
    void* getServiceVoid(const QString& iface) const override;
    void  unregisterService(const QString& iface) override;

private:
    mutable std::mutex     m_mutex;
    QHash<QString, void*>  m_services;
};

}  // namespace janus::plugin
