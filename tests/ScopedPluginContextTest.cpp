// 审查 H2 最小务实修法 片1:ScopedPluginContext 只记录本插件成功注册项,
// rollback 只撤本插件项——命令 id 冲突的失败注册不记、回滚不误删他插件命令。
#include "ScopedPluginContext.h"

#include "janus/core/IImageSource.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QHash>

#include <stdexcept>

using janus::core::ScopedPluginContext;
namespace jp = janus::plugin;

namespace {

// 冲突拒绝的假命令表(与真 CommandRegistry 同语义:同 id 返回 false)。
class FakeCommands : public jp::ICommandRegistry {
public:
    bool registerCommand(jp::Command cmd) override {
        if (m_cmds.contains(cmd.id)) return false;
        m_cmds.insert(cmd.id, cmd);
        return true;
    }
    bool unregisterCommand(const QString& id) override {
        // 复审 Re-3:模拟「移除前就抛」的注册表——资源残留、rollback 须报不完整。
        if (throwBeforeRemove) throw std::runtime_error("unregister boom");
        return m_cmds.remove(id);
    }
    bool trigger(const QString& id) override { return m_cmds.contains(id); }
    QList<jp::Command> all() const override { return m_cmds.values(); }
    void onCommandRegistered(ChangeHandler) override { ++m_listeners; }
    void onCommandUnregistered(RemovalHandler) override { ++m_listeners; }
    QHash<QString, jp::Command> m_cmds;
    int m_listeners = 0;
    bool throwBeforeRemove = false;
};

struct IFoo {
    static constexpr const char* kInterfaceId = "janus.test.IFoo";
};

struct IBar {
    static constexpr const char* kInterfaceId = "janus.test.IBar";
};

class FakeServices : public jp::IServiceLocator {
public:
    template <typename Iface>
    void unregisterService() {
        jp::IServiceLocator::unregisterService<Iface>();
    }

    QHash<QString, void*> m_svcs;

protected:
    void  registerServiceVoid(const QString& iface, void* svc) override { m_svcs.insert(iface, svc); }
    void* getServiceVoid(const QString& iface) const override { return m_svcs.value(iface, nullptr); }
    void  unregisterService(const QString& iface) override { m_svcs.remove(iface); }
};

class FakeEvents : public jp::IEventBus {
public:
    SubscriptionId subscribe(const QString& topic, Handler) override {
        const SubscriptionId id = ++m_next;
        m_subs.insert(id, topic);
        return id;
    }
    void unsubscribe(SubscriptionId id) override { m_subs.remove(id); }
    void publish(const QString&, const QVariantMap&) override {}
    SubscriptionId m_next = 0;
    QHash<SubscriptionId, QString> m_subs;
};

// 复审六轮:假图像源注册表——计 registerSource 到达次数,验证经作用域上下文封禁。
class FakeImageSources : public janus::core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<janus::core::IImageSource>) override { ++m_registered; }
    std::unique_ptr<janus::core::IImageStream> open(const QString&) override { return nullptr; }
    QStringList supportedExtensions() const override { return {QStringLiteral("fake")}; }
    QStringList sourceNames() const override { return {QStringLiteral("FakeSource")}; }
    int m_registered = 0;
};

class FakeContext : public janus::core::ICoreContext {
public:
    FakeContext(jp::ICommandRegistry* c, jp::IServiceLocator* s, jp::IEventBus* e,
                janus::core::IImageSourceRegistry* img = nullptr)
        : m_c(c), m_s(s), m_e(e), m_img(img) {}
    janus::core::IDocumentSession*     document()     const noexcept override { return nullptr; }
    janus::core::IImageSourceRegistry* imageSources() const noexcept override { return m_img; }
    jp::IServiceLocator*  services()  const noexcept override { return m_s; }
    jp::IEventBus*        eventBus()  const noexcept override { return m_e; }
    jp::ICommandRegistry* commands()  const noexcept override { return m_c; }
    janus::base::ILogger*      logger() const noexcept override { return nullptr; }
    janus::base::IConfigStore* config() const noexcept override { return nullptr; }
    janus::core::IDirectoryNavigator* navigator() const noexcept override { return nullptr; }
    jp::ICommandRegistry* m_c; jp::IServiceLocator* m_s; jp::IEventBus* m_e;
    janus::core::IImageSourceRegistry* m_img;
};

jp::Command cmd(const char* id) { jp::Command c; c.id = QString::fromLatin1(id); return c; }

}  // namespace

class ScopedPluginContextTest : public QObject {
    Q_OBJECT
private slots:
    // 经作用域上下文注册的命令/服务/订阅被记录;rollback 全撤。
    void recordsAndRollsBackOwnRegistrations() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events;
        FakeContext parent(&cmds, &svcs, &events);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.test"));

        QVERIFY(ctx.commands()->registerCommand(cmd("cmd.a")));
        QVERIFY(ctx.commands()->registerCommand(cmd("cmd.b")));
        IFoo svcMarker;
        ctx.services()->registerService<IFoo>(&svcMarker);
        const auto sub = ctx.eventBus()->subscribe(QStringLiteral("t"),
                                                   [](const QVariantMap&) {});
        QVERIFY(cmds.m_cmds.contains(QStringLiteral("cmd.a")));
        QVERIFY(cmds.m_cmds.contains(QStringLiteral("cmd.b")));
        QVERIFY(svcs.m_svcs.contains(QString::fromLatin1(IFoo::kInterfaceId)));
        QVERIFY(events.m_subs.contains(sub));

        ctx.rollback();
        QVERIFY(cmds.m_cmds.isEmpty());
        QVERIFY(svcs.m_svcs.isEmpty());
        QVERIFY(events.m_subs.isEmpty());
    }

    // H2 关键:id 冲突的失败注册不记入账本,回滚不误删他插件的同 id 命令。
    void idCollisionNotRecordedNoClobber() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events;
        // 前一插件已注册 shared.cmd(捕获其 this 的回调)。
        QVERIFY(cmds.registerCommand(cmd("shared.cmd")));
        FakeContext parent(&cmds, &svcs, &events);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.other"));

        QVERIFY(ctx.commands()->registerCommand(cmd("mine.cmd")));    // 成功→记
        QVERIFY(!ctx.commands()->registerCommand(cmd("shared.cmd"))); // 冲突→不记

        ctx.rollback();
        QVERIFY(!cmds.m_cmds.contains(QStringLiteral("mine.cmd")));   // 本插件项撤销
        QVERIFY(cmds.m_cmds.contains(QStringLiteral("shared.cmd")));  // 他插件命令存活
    }

    // 显式注销同步账本:之后他插件占用同 id,本 ctx 回滚不得误注销。
    void explicitUnregisterUpdatesLedger() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events;
        FakeContext parent(&cmds, &svcs, &events);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.test"));

        QVERIFY(ctx.commands()->registerCommand(cmd("cmd.a")));
        QVERIFY(ctx.commands()->unregisterCommand(QStringLiteral("cmd.a")));
        QVERIFY(cmds.m_cmds.isEmpty());

        QVERIFY(cmds.registerCommand(cmd("cmd.a")));   // 他插件占用同 id
        ctx.rollback();
        QVERIFY(cmds.m_cmds.contains(QStringLiteral("cmd.a")));  // 未被本 ctx 误注销
    }

    // 复审 Re-3:注销「移除前抛」→资源残留→rollback 报不完整(false),供
    // PluginManager 据此改走泄漏隔离(不 destroy)而非制造悬空回调 UAF。
    void rollbackReportsIncompleteWhenUnregisterThrows() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events;
        FakeContext parent(&cmds, &svcs, &events);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.test"));
        QVERIFY(ctx.commands()->registerCommand(cmd("cmd.a")));

        cmds.throwBeforeRemove = true;
        QVERIFY(!ctx.rollback());                                // 有一项注销抛出→不完整
        QVERIFY(cmds.m_cmds.contains(QStringLiteral("cmd.a")));  // 资源残留(未移除)
    }

    // 对照:全部干净撤销时返回完整(true)。
    void rollbackReportsCompleteOnCleanUnregister() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events;
        FakeContext parent(&cmds, &svcs, &events);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.test"));
        QVERIFY(ctx.commands()->registerCommand(cmd("cmd.a")));
        IFoo marker;
        ctx.services()->registerService<IFoo>(&marker);

        QVERIFY(ctx.rollback());          // 全部干净撤销→完整
        QVERIFY(cmds.m_cmds.isEmpty());
        QVERIFY(svcs.m_svcs.isEmpty());
    }

    // 复审五轮 4-1:seal 后拒绝新增注册(register/service/subscribe 一律 no-op),但
    // unregister 家族仍可用——teardown 时防 shutdown 注册新资源绕过回滚,同时不妨碍
    // 插件 shutdown 正常注销自身已注册项。
    void sealBlocksNewRegistrationButAllowsUnregister() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events;
        FakeContext parent(&cmds, &svcs, &events);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.test"));
        QVERIFY(ctx.commands()->registerCommand(cmd("early.cmd")));   // seal 前:成功
        IFoo marker;
        IBar barMarker;
        ctx.services()->registerService<IFoo>(&marker);

        ctx.seal();

        // seal 后:register 家族一律拒绝、未写真实注册表。
        QVERIFY(!ctx.commands()->registerCommand(cmd("late.cmd")));
        QVERIFY(!cmds.m_cmds.contains(QStringLiteral("late.cmd")));
        ctx.services()->registerService<IBar>(&barMarker);
        QVERIFY(!svcs.m_svcs.contains(QString::fromLatin1(IBar::kInterfaceId)));
        QCOMPARE(ctx.eventBus()->subscribe(QStringLiteral("t"), [](const QVariantMap&) {}),
                 jp::IEventBus::SubscriptionId{0});

        // unregister 仍可用:插件 shutdown 能注销自身早注册项。
        QVERIFY(ctx.commands()->unregisterCommand(QStringLiteral("early.cmd")));
        QVERIFY(!cmds.m_cmds.contains(QStringLiteral("early.cmd")));
        ctx.services()->unregisterService<IFoo>();
        QVERIFY(!svcs.m_svcs.contains(QString::fromLatin1(IFoo::kInterfaceId)));
    }

    // 复审六轮(高):imageSources() 经守卫代理——registerSource 一律封禁(无 unregister
    // API 无法回滚,且会绕过 seal),读方法透传只读安全。
    void imageSourcesBlocksRegisterButPassesReads() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events; FakeImageSources img;
        FakeContext parent(&cmds, &svcs, &events, &img);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.test"));

        ctx.imageSources()->registerSource(nullptr);   // 封禁:不得到达真实注册表
        QCOMPARE(img.m_registered, 0);

        // 读方法透传。
        QCOMPARE(ctx.imageSources()->sourceNames(), (QStringList{QStringLiteral("FakeSource")}));
        QCOMPARE(ctx.imageSources()->supportedExtensions(), (QStringList{QStringLiteral("fake")}));
    }

    // 审查片1 P1:命令变更监听器不转发给父注册表——否则捕获插件 this 的监听器
    // 无法随 rollback 撤销,插件析构后触发即 UAF。
    void doesNotForwardCommandChangeListeners() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events;
        FakeContext parent(&cmds, &svcs, &events);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.test"));
        ctx.commands()->onCommandRegistered([](const jp::Command&) {});
        ctx.commands()->onCommandUnregistered([](const QString&) {});
        QCOMPARE(cmds.m_listeners, 0);   // 未转发到父注册表(拒绝该 API)
    }

    // 透传:未包装的访问器直达父上下文(此处父返回 null,验证不崩、直通)。
    void passesThroughUnwrappedAccessors() {
        FakeCommands cmds; FakeServices svcs; FakeEvents events;
        FakeContext parent(&cmds, &svcs, &events);
        ScopedPluginContext ctx(&parent, QStringLiteral("com.test"));
        QCOMPARE(ctx.document(), nullptr);
        QCOMPARE(ctx.navigator(), nullptr);
        // 包装访问器返回代理(非父的原始注册表)。imageSources 亦经守卫代理(封禁
        // registerSource,复审六轮),故非空即便父为 null。
        QVERIFY(ctx.commands() != &cmds);
        QVERIFY(ctx.services() != &svcs);
        QVERIFY(ctx.eventBus() != &events);
        QVERIFY(ctx.imageSources() != nullptr);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(ScopedPluginContext, ScopedPluginContextTest)
#include "ScopedPluginContextTest.moc"
