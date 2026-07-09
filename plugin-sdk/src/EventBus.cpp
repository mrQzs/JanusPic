#include "janus/plugin/EventBus.h"

#include <QCoreApplication>
#include <QDebug>
#include <QThread>

#include <algorithm>
#include <utility>

namespace janus::plugin {

EventBus::EventBus() = default;
EventBus::~EventBus() = default;

EventBus::SubscriptionId EventBus::subscribe(const QString& topic, Handler handler) {
    if (!handler) return 0;
    const SubscriptionId id = m_nextId.fetch_add(1, std::memory_order_relaxed);
    std::scoped_lock lock(m_mutex);
    m_subs[topic].append(Subscription{id, topic, std::move(handler)});
    return id;
}

void EventBus::unsubscribe(SubscriptionId id) {
    std::scoped_lock lock(m_mutex);
    for (auto it = m_subs.begin(); it != m_subs.end(); ++it) {
        auto& list = it.value();
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [id](const Subscription& s) { return s.id == id; }),
                   list.end());
    }
}

void EventBus::publish(const QString& topic, const QVariantMap& payload) {
    // R1/T3.4:线程契约告警——总线同步派发不做编组,handler 跑在调用方
    // 线程;宿主约定发布点在主线程(订阅方普遍按此假设直接触碰 UI)。
    // 非主线程 publish 是未来插件最易踩的坑:告警不拦截(行为不变),
    // 违规方需自行 QueuedConnection 编组或回主线程再发。
    if (QCoreApplication::instance() &&
        QThread::currentThread() != QCoreApplication::instance()->thread()) {
        qWarning().noquote()
            << QStringLiteral("EventBus::publish from non-main thread (topic=%1): "
                              "handlers run on caller thread; marshal to the main "
                              "thread before publishing.").arg(topic);
    }
    QList<Subscription> snapshot;
    {
        std::scoped_lock lock(m_mutex);
        snapshot = m_subs.value(topic);
    }
    for (const auto& s : snapshot) {
        if (s.handler) s.handler(payload);
    }
}

}  // namespace janus::plugin
