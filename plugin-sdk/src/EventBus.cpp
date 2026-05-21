#include "janus/plugin/EventBus.h"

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
