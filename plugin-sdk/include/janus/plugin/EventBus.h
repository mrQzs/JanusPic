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
    // 线程契约(R1/T3.4):同步派发、不做线程编组——handler 在 publish 调用方
    // 线程执行。宿主发布点均在主线程,订阅方普遍据此直接触碰 UI;插件须在
    // 主线程 publish(worker 结果先经 QueuedConnection 回主线程),违规会记
    // qWarning。订阅方若需跨线程安全,自行编组(MainWindow 先例:订阅 lambda
    // 内 invokeMethod QueuedConnection)。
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
