#include "janus/plugin/CommandRegistry.h"

#include <QDebug>

#include <exception>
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
    // 审查 H2/片2 复核(高):命令已入表(锁内提交),此后监听器抛异常必须被隔离
    // ——否则 registerCommand 不返回,调用它的作用域上下文无法记账(m_ids 漏 id),
    // 失败插件回滚撤不掉这条已提交命令→留悬空回调 UAF。宿主监听器故障不得穿透
    // 进插件 initialize,也不得撕裂注册表终态。
    for (const auto& l : listenersSnapshot) {
        if (!l) continue;
        try {
            l(snapshot);
        } catch (const std::exception& ex) {
            qWarning().noquote() << QStringLiteral(
                "CommandRegistry onCommandRegistered listener threw (id=%1): %2")
                .arg(snapshot.id, QString::fromUtf8(ex.what()));
        } catch (...) {
            qWarning().noquote() << QStringLiteral(
                "CommandRegistry onCommandRegistered listener threw (id=%1)").arg(snapshot.id);
        }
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
    // 同 register:命令已从表移除,监听器抛异常须隔离——尤其回滚路径经此注销,
    // 监听器抛出会中断 rollback 使后续项残留(审查 H2/片2 复核 高)。
    for (const auto& l : listenersSnapshot) {
        if (!l) continue;
        try {
            l(id);
        } catch (const std::exception& ex) {
            qWarning().noquote() << QStringLiteral(
                "CommandRegistry onCommandUnregistered listener threw (id=%1): %2")
                .arg(id, QString::fromUtf8(ex.what()));
        } catch (...) {
            qWarning().noquote() << QStringLiteral(
                "CommandRegistry onCommandUnregistered listener threw (id=%1)").arg(id);
        }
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
