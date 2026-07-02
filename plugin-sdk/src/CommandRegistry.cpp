#include "janus/plugin/CommandRegistry.h"

#include <utility>

namespace janus::plugin {

CommandRegistry::CommandRegistry()  = default;
CommandRegistry::~CommandRegistry() = default;

bool CommandRegistry::registerCommand(Command cmd) {
    if (cmd.id.isEmpty()) return false;

    QList<ChangeHandler> listenersSnapshot;
    Command snapshot;
    {
        std::scoped_lock lock(m_mutex);
        if (m_commands.contains(cmd.id)) return false;
        snapshot = cmd;
        m_commands.insert(cmd.id, std::move(cmd));
        listenersSnapshot = m_listeners;
    }
    for (const auto& l : listenersSnapshot) {
        if (l) l(snapshot);
    }
    return true;
}

bool CommandRegistry::unregisterCommand(const QString& id) {
    QList<RemovalHandler> listenersSnapshot;
    {
        std::scoped_lock lock(m_mutex);
        if (!m_commands.remove(id)) return false;
        listenersSnapshot = m_removalListeners;
    }
    // 与 registerCommand 一致:锁外通知,避免监听器回调重入死锁。
    // 约束:同一命令 id 的注册/注销须在同一线程(当前为主线程)串行执行;
    // 跨线程并发注册+注销时,锁外通知的到达顺序不保证与注册表终态一致。
    for (const auto& l : listenersSnapshot) {
        if (l) l(id);
    }
    return true;
}

bool CommandRegistry::trigger(const QString& id) {
    std::function<void()> fn;
    {
        std::scoped_lock lock(m_mutex);
        auto it = m_commands.find(id);
        if (it == m_commands.end() || !it->trigger) return false;
        fn = it->trigger;
    }
    fn();
    return true;
}

QList<Command> CommandRegistry::all() const {
    std::scoped_lock lock(m_mutex);
    return m_commands.values();
}

void CommandRegistry::onCommandRegistered(ChangeHandler h) {
    if (!h) return;
    std::scoped_lock lock(m_mutex);
    m_listeners.append(std::move(h));
}

void CommandRegistry::onCommandUnregistered(RemovalHandler h) {
    if (!h) return;
    std::scoped_lock lock(m_mutex);
    m_removalListeners.append(std::move(h));
}

}  // namespace janus::plugin
