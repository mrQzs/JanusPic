#pragma once

#include "janus/plugin/janus_plugin_export.h"

#include <QHash>
#include <QString>

#include <functional>
#include <mutex>
#include <type_traits>

namespace janus::plugin {

template <typename Iface, typename = void>
struct ServiceInterfaceKey {
    static constexpr const char* value = nullptr;
};

template <typename Iface>
struct ServiceInterfaceKey<Iface, std::void_t<decltype(Iface::kInterfaceId)>> {
    static constexpr const char* value = Iface::kInterfaceId;
};

class JANUS_PLUGIN_API IServiceLocator {
public:
    virtual ~IServiceLocator() = default;

    template <typename Iface>
    void registerService(std::type_identity_t<Iface>* svc) {
        static_assert(!std::is_const_v<Iface> && !std::is_volatile_v<Iface>,
                      "IServiceLocator: service interface type must not be cv-qualified.");
        registerServiceVoid(interfaceKey<Iface>(), static_cast<void*>(svc));
    }

    template <typename Iface>
    Iface* get() const {
        return static_cast<Iface*>(getServiceVoid(interfaceKey<Iface>()));
    }

    template <typename Iface>
    void unregisterService() {
        unregisterService(interfaceKey<Iface>());
    }

    bool hasServiceId(const QString& ifaceId) const {
        return !ifaceId.isEmpty() && getServiceVoid(ifaceId) != nullptr;
    }

protected:
    virtual void  registerServiceVoid(const QString& iface, void* svc) = 0;
    virtual void* getServiceVoid(const QString& iface) const = 0;
    virtual void  unregisterService(const QString& iface) = 0;

    static void forwardRegisterService(IServiceLocator* target, const QString& iface, void* svc) {
        if (target) target->registerServiceVoid(iface, svc);
    }
    static void* forwardGetService(const IServiceLocator* target, const QString& iface) {
        return target ? target->getServiceVoid(iface) : nullptr;
    }
    static void forwardUnregisterService(IServiceLocator* target, const QString& iface) {
        if (target) target->unregisterService(iface);
    }

private:
    template <typename Iface>
    static QString interfaceKey() {
        using Base = std::remove_cv_t<Iface>;
        static_assert(!std::is_void_v<Base>,
                      "IServiceLocator: service interface type must not be void.");
        static_assert(std::is_class_v<Base>,
                      "IServiceLocator: service interface type must be a class/struct.");
        static_assert(ServiceInterfaceKey<Base>::value != nullptr,
                      "IServiceLocator: service interface must define "
                      "`static constexpr const char* kInterfaceId = \"...\";` "
                      "or specialize `janus::plugin::ServiceInterfaceKey<Iface>`.");
        constexpr const char* id = ServiceInterfaceKey<Base>::value;
        static_assert(id == nullptr || id[0] != '\0',
                      "IServiceLocator: kInterfaceId must be a non-empty string literal.");
        return QString::fromLatin1(id);
    }
};

class JANUS_PLUGIN_API ServiceLocator final : public IServiceLocator {
public:
    using LazyServiceLoader = std::function<void()>;

    ServiceLocator();
    ~ServiceLocator() override;

    template <typename Iface>
    void unregisterService() {
        IServiceLocator::unregisterService<Iface>();
    }

    void registerLazyProvider(const QString& iface, LazyServiceLoader loader);
    void unregisterLazyProvider(const QString& iface);
    bool hasRegisteredService(const QString& iface) const;
    bool hasLazyProvider(const QString& iface) const;

protected:
    void  registerServiceVoid(const QString& iface, void* svc) override;
    void* getServiceVoid(const QString& iface) const override;
    void  unregisterService(const QString& iface) override;

private:
    mutable std::mutex                   m_mutex;
    QHash<QString, void*>                m_services;
    mutable QHash<QString, LazyServiceLoader> m_lazyProviders;
};

}  // namespace janus::plugin
