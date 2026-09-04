#pragma once

#include "janus/plugin/janus_plugin_export.h"

#include <QHash>
#include <QObject>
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
    // 线程契约:在 EventBus 所属线程 publish 时同步派发；worker 发布时
    // 总线自动以 QueuedConnection 回所属线程再派发。因此 GUI 订阅者
    // 不会被意外地从 worker 调用；跨线程 publish 是异步的。
    virtual void           publish(const QString& topic,
                                   const QVariantMap& payload = {}) = 0;
};

class JANUS_PLUGIN_API EventBus final : public QObject, public IEventBus {
public:
    explicit EventBus(QObject* parent = nullptr);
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
