#include "janus/plugin/EventBus.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDebug>
#include <QThread>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <utility>

namespace janus::plugin {

namespace {
// 审查 H4 片3:订阅者回调抛异常的诊断——绕可能抛的 Qt message handler(QDebug 析构
// noexcept),直写 stderr,整段 try 吞并。使派发循环不因一次日志失败中断后续订阅者。
void warnHandlerThrew(const QString& topic, const char* detail) noexcept {
    try {
        QString line = QStringLiteral("EventBus handler threw (topic=") + topic + QLatin1Char(')');
        if (detail) line += QStringLiteral(": ") + QString::fromUtf8(detail);
        const QByteArray u = line.toUtf8();
        std::fputs("janus.pluginmgr(event): ", stderr);
        std::fputs(u.constData(), stderr);
        std::fputc('\n', stderr);
    } catch (...) {
    }
}
}  // namespace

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
    // 审查 H4 片3:as_const 迭代快照——非 const QList::begin() 会 detach 复制
    // Subscription(内含 std::function handler,复制可抛),发生在 try 之外(同片2
    // Re-1)。每个订阅者回调是第三方代码,抛异常须隔离:一个坏订阅者不得中断其余
    // 订阅者的派发、也不得穿透 publish 逃入调用方(宿主线程→terminate)。
    for (const auto& s : std::as_const(snapshot)) {
        if (!s.handler) continue;
        try {
            s.handler(payload);
        } catch (const std::exception& ex) {
            warnHandlerThrew(topic, ex.what());
        } catch (...) {
            warnHandlerThrew(topic, nullptr);
        }
    }
}

}  // namespace janus::plugin
