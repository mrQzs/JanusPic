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
        if (m_sealed) return false;   // 复审五轮 4-1:封闭后拒绝新增注册
        const QString id = cmd.id;
        const bool ok = m_real && m_real->registerCommand(std::move(cmd));
        // 只记成功项:id 冲突时 registerCommand 返回 false、未写注册表,故不记、
        // 回滚不动前一插件同 id 命令(审查 H2 关键)。
        if (ok) m_ids.push_back(id);
        return ok;
    }
    void seal() noexcept { m_sealed = true; }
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

    bool rollback() {
        // 复审(高 Re-3):逐项异常隔离——某项注销抛出不得跳过其余项;整体不抛。
        // 返回完整性:某项 unregister 抛出即无法确认该资源已移除(残留可能仍指向
        // 插件),标记 complete=false,由 PluginManager 改走「泄漏隔离」不 destroy。
        // 正常情形(真实注册表锁内先移除再隔离通知)恒 complete=true。
        // 复审四轮(中 4-4):只从账本剔除**已确认移除**的项;未确认(抛出)的保留,
        // 使二次调用仍如实报不完整、且可重试(接口契约:幂等、true=全部确认撤销)。
        bool complete = true;
        QList<QString> remaining;
        for (auto it = m_ids.rbegin(); it != m_ids.rend(); ++it) {
            bool removed = false;
            if (m_real) {
                try { m_real->unregisterCommand(*it); removed = true; }
                catch (...) { complete = false; }
            }
            if (!removed) remaining.push_front(*it);
        }
        m_ids = std::move(remaining);
        return complete;
    }

private:
    jp::ICommandRegistry* m_real;
    QList<QString>        m_ids;
    bool                  m_sealed = false;
};

// ── 服务:记 iface;回滚逆序注销(iface 跨插件冲突的精确恢复留长线)──────
class ScopedPluginContext::RecordingServices final : public jp::IServiceLocator {
public:
    explicit RecordingServices(jp::IServiceLocator* real) : m_real(real) {}

    void registerServiceVoid(const QString& iface, void* svc) override {
        if (m_sealed || !m_real) return;   // 复审五轮 4-1:封闭后拒绝新增注册
        m_real->registerServiceVoid(iface, svc);
        if (!m_ifaces.contains(iface)) m_ifaces.push_back(iface);
    }
    void seal() noexcept { m_sealed = true; }
    void* getServiceVoid(const QString& iface) const override {
        return m_real ? m_real->getServiceVoid(iface) : nullptr;
    }
    void unregisterService(const QString& iface) override {
        if (m_real) m_real->unregisterService(iface);
        m_ifaces.removeOne(iface);
    }

    bool rollback() {
        // 复审 Re-3 / 4-4:逐项隔离、返回完整性、只剔除已确认移除项(理由同上)。
        bool complete = true;
        QList<QString> remaining;
        for (auto it = m_ifaces.rbegin(); it != m_ifaces.rend(); ++it) {
            bool removed = false;
            if (m_real) {
                try { m_real->unregisterService(*it); removed = true; }
                catch (...) { complete = false; }
            }
            if (!removed) remaining.push_front(*it);
        }
        m_ifaces = std::move(remaining);
        return complete;
    }

private:
    jp::IServiceLocator* m_real;
    QList<QString>       m_ifaces;
    bool                 m_sealed = false;
};

// ── 事件:记订阅 id;回滚逆序退订 ──────────────────────────────────────
class ScopedPluginContext::RecordingEvents final : public jp::IEventBus {
public:
    explicit RecordingEvents(jp::IEventBus* real) : m_real(real) {}

    SubscriptionId subscribe(const QString& topic, Handler handler) override {
        if (m_sealed || !m_real) return 0;   // 复审五轮 4-1:封闭后拒绝新增订阅
        const SubscriptionId id = m_real->subscribe(topic, std::move(handler));
        if (id != 0) m_subs.push_back(id);
        return id;
    }
    void seal() noexcept { m_sealed = true; }
    void unsubscribe(SubscriptionId id) override {
        if (m_real) m_real->unsubscribe(id);
        m_subs.removeOne(id);
    }
    void publish(const QString& topic, const QVariantMap& payload) override {
        if (m_real) m_real->publish(topic, payload);
    }

    bool rollback() {
        // 复审 Re-3 / 4-4:逐项隔离、返回完整性、只剔除已确认移除项(理由同上)。
        bool complete = true;
        QList<jp::IEventBus::SubscriptionId> remaining;
        for (auto it = m_subs.rbegin(); it != m_subs.rend(); ++it) {
            bool removed = false;
            if (m_real) {
                try { m_real->unsubscribe(*it); removed = true; }
                catch (...) { complete = false; }
            }
            if (!removed) remaining.push_front(*it);
        }
        m_subs = std::move(remaining);
        return complete;
    }

private:
    jp::IEventBus*                        m_real;
    QList<jp::IEventBus::SubscriptionId>  m_subs;
    bool                                  m_sealed = false;
};

// ── ScopedPluginContext ───────────────────────────────────────────────
ScopedPluginContext::ScopedPluginContext(ICoreContext* parent, QString ownerId)
    : m_parent(parent),
      m_ownerId(std::move(ownerId)),
      m_commands(std::make_unique<RecordingCommands>(parent ? parent->commands() : nullptr)),
      m_services(std::make_unique<RecordingServices>(parent ? parent->services() : nullptr)),
      m_events(std::make_unique<RecordingEvents>(parent ? parent->eventBus() : nullptr)) {}

ScopedPluginContext::~ScopedPluginContext() = default;

void ScopedPluginContext::seal() noexcept {
    m_commands->seal();
    m_services->seal();
    m_events->seal();
}

bool ScopedPluginContext::rollback() {
    // 三者全部执行(独立变量,不短路),AND 汇总完整性(复审 Re-3)。
    const bool e = m_events->rollback();
    const bool s = m_services->rollback();
    const bool c = m_commands->rollback();
    return e && s && c;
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
