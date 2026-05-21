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
    std::scoped_lock lock(m_mutex);
    return m_commands.remove(id);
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

}  // namespace janus::plugin
