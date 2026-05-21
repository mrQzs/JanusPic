#pragma once

#include "janus/plugin/janus_plugin_export.h"

#include <QHash>
#include <QString>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <mutex>

namespace janus::plugin {

class JANUS_PLUGIN_API IEventBus {
public:
    using SubscriptionId = quint64;
    using Handler        = std::function<void(const QVariantMap&)>;

    virtual ~IEventBus() = default;

    virtual SubscriptionId subscribe(const QString& topic, Handler handler) = 0;
    virtual void           unsubscribe(SubscriptionId id) = 0;
    virtual void           publish(const QString& topic,
                                   const QVariantMap& payload = {}) = 0;
};

class JANUS_PLUGIN_API EventBus final : public IEventBus {
public:
    EventBus();
    ~EventBus() override;

    SubscriptionId subscribe(const QString& topic, Handler handler) override;
    void           unsubscribe(SubscriptionId id) override;
    void           publish(const QString& topic,
                           const QVariantMap& payload = {}) override;

private:
    struct Subscription {
        SubscriptionId id;
        QString        topic;
        Handler        handler;
    };

    mutable std::mutex          m_mutex;
    std::atomic<SubscriptionId> m_nextId{1};
    QHash<QString, QList<Subscription>> m_subs;
};

}  // namespace janus::plugin
