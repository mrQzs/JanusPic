#include "ScopedPluginContext.h"

#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"

#include <QList>

#include <utility>

namespace janus::core {

namespace jp = janus::plugin;

// ── 命令:只记成功注册的 id;回滚逆序注销 ──────────────────────────────
class ScopedPluginContext::RecordingCommands final : public jp::ICommandRegistry {
public:
    explicit RecordingCommands(jp::ICommandRegistry* real) : m_real(real) {}

    bool registerCommand(jp::Command cmd) override {
        const QString id = cmd.id;
        const bool ok = m_real && m_real->registerCommand(std::move(cmd));
        // 只记成功项:id 冲突时 registerCommand 返回 false、未写注册表,故不记、
        // 回滚不动前一插件同 id 命令(审查 H2 关键)。
        if (ok) m_ids.push_back(id);
        return ok;
    }
    bool unregisterCommand(const QString& id) override {
        const bool ok = m_real && m_real->unregisterCommand(id);
        if (ok) m_ids.removeOne(id);   // 显式注销同步账本,回滚不重复注销
        return ok;
    }
    bool trigger(const QString& id) override { return m_real && m_real->trigger(id); }
    QList<jp::Command> all() const override {
        return m_real ? m_real->all() : QList<jp::Command>{};
    }
    // 命令变更监听器不转发(设计 §3.3 MVP:代理拒绝该 API,审查片1 P1)——
    // ICommandRegistry 无退订机制,转发的监听器捕获插件 this 无法随 rollback
    // 撤销;插件 initialize 失败/析构后,下次命令增删触发它即 UAF。一方插件
    // 不经作用域上下文注册命令变更监听(那是宿主 UI 侧对真注册表的关切),
    // 故 no-op 安全;归属化/token 化留开放生态长线。
    void onCommandRegistered(ChangeHandler) override {}
    void onCommandUnregistered(RemovalHandler) override {}

    void rollback() {
        // 复审(高 Re-3):逐项异常隔离——某项注销抛出不得跳过其余项。PluginManager
        // 在 rollback 之后无条件 destroy 插件,故 rollback 必须**完整**撤销所有已记账
        // 项且不抛;否则残留注册指向已销毁插件→UAF。清空账本以幂等。
        // 完整性不变量:三个真实注册表(CommandRegistry/ServiceLocator/EventBus)的
        // unregister 均在锁内**先移除资源、再(隔离地)通知**——移除必先于任何抛出,
        // 故本 catch 吞掉的只可能是移除之后的通知异常,资源已确实撤销、无残留。
        // 「移除前就抛」的注册表在一方可信 in-process 下不可达(插件无法注入注册表);
        // 若长线开放不可信生态需支持,再让 rollback 返失败并在残留时隔离/禁止 destroy。
        for (auto it = m_ids.rbegin(); it != m_ids.rend(); ++it) {
            if (!m_real) continue;
            try { m_real->unregisterCommand(*it); } catch (...) {}
        }
        m_ids.clear();
    }

private:
    jp::ICommandRegistry* m_real;
    QList<QString>        m_ids;
};

// ── 服务:记 iface;回滚逆序注销(iface 跨插件冲突的精确恢复留长线)──────
class ScopedPluginContext::RecordingServices final : public jp::IServiceLocator {
public:
    explicit RecordingServices(jp::IServiceLocator* real) : m_real(real) {}

    void registerServiceVoid(const QString& iface, void* svc) override {
        if (!m_real) return;
        m_real->registerServiceVoid(iface, svc);
        if (!m_ifaces.contains(iface)) m_ifaces.push_back(iface);
    }
    void* getServiceVoid(const QString& iface) const override {
        return m_real ? m_real->getServiceVoid(iface) : nullptr;
    }
    void unregisterService(const QString& iface) override {
        if (m_real) m_real->unregisterService(iface);
        m_ifaces.removeOne(iface);
    }

    void rollback() {
        // 复审 Re-3:逐项隔离,完整撤销不抛(理由同 RecordingCommands)。
        for (auto it = m_ifaces.rbegin(); it != m_ifaces.rend(); ++it) {
            if (!m_real) continue;
            try { m_real->unregisterService(*it); } catch (...) {}
        }
        m_ifaces.clear();
    }

private:
    jp::IServiceLocator* m_real;
    QList<QString>       m_ifaces;
};

// ── 事件:记订阅 id;回滚逆序退订 ──────────────────────────────────────
class ScopedPluginContext::RecordingEvents final : public jp::IEventBus {
public:
    explicit RecordingEvents(jp::IEventBus* real) : m_real(real) {}

    SubscriptionId subscribe(const QString& topic, Handler handler) override {
        if (!m_real) return 0;
        const SubscriptionId id = m_real->subscribe(topic, std::move(handler));
        if (id != 0) m_subs.push_back(id);
        return id;
    }
    void unsubscribe(SubscriptionId id) override {
        if (m_real) m_real->unsubscribe(id);
        m_subs.removeOne(id);
    }
    void publish(const QString& topic, const QVariantMap& payload) override {
        if (m_real) m_real->publish(topic, payload);
    }

    void rollback() {
        // 复审 Re-3:逐项隔离,完整撤销不抛(理由同 RecordingCommands)。
        for (auto it = m_subs.rbegin(); it != m_subs.rend(); ++it) {
            if (!m_real) continue;
            try { m_real->unsubscribe(*it); } catch (...) {}
        }
        m_subs.clear();
    }

private:
    jp::IEventBus*                        m_real;
    QList<jp::IEventBus::SubscriptionId>  m_subs;
};

// ── ScopedPluginContext ───────────────────────────────────────────────
ScopedPluginContext::ScopedPluginContext(ICoreContext* parent, QString ownerId)
    : m_parent(parent),
      m_ownerId(std::move(ownerId)),
      m_commands(std::make_unique<RecordingCommands>(parent ? parent->commands() : nullptr)),
      m_services(std::make_unique<RecordingServices>(parent ? parent->services() : nullptr)),
      m_events(std::make_unique<RecordingEvents>(parent ? parent->eventBus() : nullptr)) {}

ScopedPluginContext::~ScopedPluginContext() = default;

void ScopedPluginContext::rollback() {
    m_events->rollback();
    m_services->rollback();
    m_commands->rollback();
}

IDocumentSession* ScopedPluginContext::document() const noexcept {
    return m_parent ? m_parent->document() : nullptr;
}
IImageSourceRegistry* ScopedPluginContext::imageSources() const noexcept {
    return m_parent ? m_parent->imageSources() : nullptr;
}
jp::IServiceLocator* ScopedPluginContext::services() const noexcept {
    return m_services.get();
}
jp::IEventBus* ScopedPluginContext::eventBus() const noexcept {
    return m_events.get();
}
jp::ICommandRegistry* ScopedPluginContext::commands() const noexcept {
    return m_commands.get();
}
janus::base::ILogger* ScopedPluginContext::logger() const noexcept {
    return m_parent ? m_parent->logger() : nullptr;
}
janus::base::IConfigStore* ScopedPluginContext::config() const noexcept {
    return m_parent ? m_parent->config() : nullptr;
}
IDirectoryNavigator* ScopedPluginContext::navigator() const noexcept {
    return m_parent ? m_parent->navigator() : nullptr;
}

}  // namespace janus::core
