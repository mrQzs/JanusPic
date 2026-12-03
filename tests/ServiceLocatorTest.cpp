#include "ScopedPluginContext.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>

#include <atomic>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

struct AlphaService {
    static constexpr const char* kInterfaceId = "janus.test.AlphaService";
    int paddingA = 11;
    virtual ~AlphaService() = default;
    virtual int alphaValue() const = 0;
};

struct BetaService {
    static constexpr const char* kInterfaceId = "janus.test.BetaService";
    int paddingB = 22;
    virtual ~BetaService() = default;
    virtual int betaValue() const = 0;
};

struct MultiImpl final : AlphaService, BetaService {
    int alphaValue() const override { return 101 + paddingA; }
    int betaValue() const override { return 202 + paddingB; }
};

struct AltMultiImpl final : AlphaService, BetaService {
    int alphaValue() const override { return 303 + paddingA; }
    int betaValue() const override { return 404 + paddingB; }
};

struct AltAlphaService final : AlphaService {
    int alphaValue() const override { return 999; }
};

struct ShadowAlphaService {
    static constexpr const char* kInterfaceId = "janus.test.ShadowAlphaService";
    int paddingA = 11;
    virtual ~ShadowAlphaService() = default;
    virtual int alphaValue() const { return 555 + paddingA; }
};

class ThrowingServiceLocator final : public janus::plugin::IServiceLocator {
public:
    QString throwOnIface;

    template <typename Iface>
    void unregisterService() {
        janus::plugin::IServiceLocator::unregisterService<Iface>();
    }

protected:
    void registerServiceVoid(const QString& iface, void* svc) override {
        IServiceLocator::forwardRegisterService(&m_inner, iface, svc);
    }
    void* getServiceVoid(const QString& iface) const override {
        return IServiceLocator::forwardGetService(&m_inner, iface);
    }
    void unregisterService(const QString& iface) override {
        if (!throwOnIface.isEmpty() && iface == throwOnIface)
            throw std::runtime_error("simulated unregister failure");
        IServiceLocator::forwardUnregisterService(&m_inner, iface);
    }

private:
    janus::plugin::ServiceLocator m_inner;
};

struct TraitOnlyService {
    int tag = 77;
};

struct FakeHostContext final : janus::core::ICoreContext {
    explicit FakeHostContext(janus::plugin::IServiceLocator* services) : m_services(services) {}
    janus::core::IDocumentSession*     document()     const noexcept override { return nullptr; }
    janus::core::IImageSourceRegistry* imageSources() const noexcept override { return nullptr; }
    janus::plugin::IServiceLocator*    services()     const noexcept override { return m_services; }
    janus::plugin::IEventBus*          eventBus()     const noexcept override { return nullptr; }
    janus::plugin::ICommandRegistry*   commands()     const noexcept override { return nullptr; }
    janus::base::ILogger*              logger()       const noexcept override { return nullptr; }
    janus::base::IConfigStore*         config()       const noexcept override { return nullptr; }
    janus::core::IDirectoryNavigator*  navigator()    const noexcept override { return nullptr; }

private:
    janus::plugin::IServiceLocator* m_services;
};

template <typename Locator, typename = void>
struct CanCallProtectedRegisterVoid : std::false_type {};

template <typename Locator>
struct CanCallProtectedRegisterVoid<
    Locator,
    std::void_t<decltype(std::declval<Locator*>()->registerServiceVoid(QString{}, nullptr))>>
    : std::true_type {};

template <typename Locator, typename = void>
struct CanCallProtectedGetVoid : std::false_type {};

template <typename Locator>
struct CanCallProtectedGetVoid<
    Locator,
    std::void_t<decltype(std::declval<const Locator*>()->getServiceVoid(QString{}))>>
    : std::true_type {};

template <typename Locator, typename = void>
struct CanCallProtectedUnregisterString : std::false_type {};

template <typename Locator>
struct CanCallProtectedUnregisterString<
    Locator,
    std::void_t<decltype(std::declval<Locator*>()->unregisterService(QString{}))>>
    : std::true_type {};

template <typename Locator, typename Arg, typename = void>
struct CanDeduceRegisterService : std::false_type {};

template <typename Locator, typename Arg>
struct CanDeduceRegisterService<
    Locator, Arg,
    std::void_t<decltype(std::declval<Locator*>()->registerService(std::declval<Arg*>()))>>
    : std::true_type {};

}  // namespace

template <>
struct janus::plugin::ServiceInterfaceKey<TraitOnlyService> {
    static constexpr const char* value = "janus.test.TraitOnlyService";
};

static_assert(!CanCallProtectedRegisterVoid<janus::plugin::IServiceLocator>::value,
              "registerServiceVoid must be protected on IServiceLocator");
static_assert(!CanCallProtectedGetVoid<janus::plugin::IServiceLocator>::value,
              "getServiceVoid must be protected on IServiceLocator");
static_assert(!CanCallProtectedUnregisterString<janus::plugin::IServiceLocator>::value,
              "unregisterService(QString) must be protected on IServiceLocator");
static_assert(!CanCallProtectedRegisterVoid<janus::plugin::ServiceLocator>::value,
              "registerServiceVoid must be protected on ServiceLocator");
static_assert(!CanCallProtectedGetVoid<janus::plugin::ServiceLocator>::value,
              "getServiceVoid must be protected on ServiceLocator");
static_assert(!CanCallProtectedUnregisterString<janus::plugin::ServiceLocator>::value,
              "unregisterService(QString) must be protected on ServiceLocator");
static_assert(!CanDeduceRegisterService<janus::plugin::IServiceLocator, MultiImpl>::value,
              "registerService must require explicit <Iface> to prevent subclass deduction");

class ServiceLocatorTest : public QObject {
    Q_OBJECT

private slots:
    void registerGetUnregisterWithInterfaceId() {
        janus::plugin::ServiceLocator locator;
        MultiImpl impl;
        QCOMPARE(locator.get<AlphaService>(), nullptr);

        locator.registerService<AlphaService>(&impl);
        QCOMPARE(locator.get<AlphaService>(), static_cast<AlphaService*>(&impl));
        QCOMPARE(locator.get<AlphaService>()->alphaValue(), 112);

        locator.unregisterService<AlphaService>();
        QCOMPARE(locator.get<AlphaService>(), nullptr);
    }

    void supportsServiceInterfaceKeySpecialization() {
        janus::plugin::ServiceLocator locator;
        TraitOnlyService svc{99};

        locator.registerService<TraitOnlyService>(&svc);
        QCOMPARE(locator.get<TraitOnlyService>(), &svc);
        QCOMPARE(locator.get<TraitOnlyService>()->tag, 99);

        locator.unregisterService<TraitOnlyService>();
        QCOMPARE(locator.get<TraitOnlyService>(), nullptr);
    }

    void overwriteAndNullptrSemantics() {
        janus::plugin::ServiceLocator locator;
        TraitOnlyService first{1};
        TraitOnlyService second{2};

        locator.registerService<TraitOnlyService>(&first);
        QCOMPARE(locator.get<TraitOnlyService>(), &first);

        locator.registerService<TraitOnlyService>(&second);
        QCOMPARE(locator.get<TraitOnlyService>(), &second);

        locator.registerService<TraitOnlyService>(nullptr);
        QCOMPARE(locator.get<TraitOnlyService>(), nullptr);
    }

    void preservesMultipleInheritanceSubobjectPointers() {
        janus::plugin::ServiceLocator locator;
        MultiImpl impl;

        locator.registerService<AlphaService>(&impl);
        locator.registerService<BetaService>(&impl);

        AlphaService* alpha = locator.get<AlphaService>();
        BetaService* beta = locator.get<BetaService>();
        QVERIFY(alpha != nullptr);
        QVERIFY(beta != nullptr);
        QCOMPARE(alpha, static_cast<AlphaService*>(&impl));
        QCOMPARE(beta, static_cast<BetaService*>(&impl));
        QVERIFY(reinterpret_cast<const void*>(alpha) != reinterpret_cast<const void*>(beta));
        QCOMPARE(alpha->alphaValue(), 112);
        QCOMPARE(beta->betaValue(), 224);
    }

    void scopedPluginContextForwardingAndRollback() {
        janus::plugin::ServiceLocator real;
        FakeHostContext host(&real);
        janus::core::ScopedPluginContext scoped(&host, QStringLiteral("com.janus.test"));
        MultiImpl impl;

        scoped.services()->registerService<AlphaService>(&impl);
        scoped.services()->registerService<BetaService>(&impl);
        QCOMPARE(real.get<AlphaService>(), static_cast<AlphaService*>(&impl));
        QCOMPARE(scoped.services()->get<BetaService>(), static_cast<BetaService*>(&impl));

        QVERIFY(scoped.rollback());
        QCOMPARE(real.get<AlphaService>(), nullptr);
        QCOMPARE(real.get<BetaService>(), nullptr);
    }

    void unregisteredAndMissingServiceAreNoOps() {
        janus::plugin::ServiceLocator locator;
        QCOMPARE(locator.get<AlphaService>(), nullptr);
        QCOMPARE(locator.get<TraitOnlyService>(), nullptr);

        MultiImpl impl;
        locator.registerService<AlphaService>(&impl);
        QCOMPARE(locator.get<BetaService>(), nullptr);

        locator.unregisterService<BetaService>();
        locator.unregisterService<TraitOnlyService>();

        QCOMPARE(locator.get<AlphaService>(), static_cast<AlphaService*>(&impl));
        QCOMPARE(locator.get<AlphaService>()->alphaValue(), 112);
        QCOMPARE(locator.get<BetaService>(), nullptr);
        QCOMPARE(locator.get<TraitOnlyService>(), nullptr);
    }

    void unregisterIsolationAndReregister() {
        janus::plugin::ServiceLocator locator;
        MultiImpl impl;
        AltAlphaService altAlpha;

        locator.registerService<AlphaService>(&impl);
        locator.registerService<BetaService>(&impl);
        locator.unregisterService<AlphaService>();

        QCOMPARE(locator.get<AlphaService>(), nullptr);
        QCOMPARE(locator.get<BetaService>(), static_cast<BetaService*>(&impl));
        QCOMPARE(locator.get<BetaService>()->betaValue(), 224);

        locator.registerService<AlphaService>(&altAlpha);
        QCOMPARE(locator.get<AlphaService>(), static_cast<AlphaService*>(&altAlpha));
        QCOMPARE(locator.get<AlphaService>()->alphaValue(), 999);
        QCOMPARE(locator.get<BetaService>(), static_cast<BetaService*>(&impl));
    }

    void distinctInterfaceIdsDoNotCollide() {
        janus::plugin::ServiceLocator locator;
        MultiImpl alphaImpl;
        ShadowAlphaService shadowImpl;

        locator.registerService<AlphaService>(&alphaImpl);
        QCOMPARE(locator.get<ShadowAlphaService>(), nullptr);

        locator.registerService<ShadowAlphaService>(&shadowImpl);
        QCOMPARE(locator.get<AlphaService>(), static_cast<AlphaService*>(&alphaImpl));
        QCOMPARE(locator.get<ShadowAlphaService>(), &shadowImpl);
        QCOMPARE(locator.get<AlphaService>()->alphaValue(), 112);
        QCOMPARE(locator.get<ShadowAlphaService>()->alphaValue(), 566);

        locator.unregisterService<AlphaService>();
        QCOMPARE(locator.get<AlphaService>(), nullptr);
        QCOMPARE(locator.get<ShadowAlphaService>(), &shadowImpl);
    }

    void nullParentAndNullServiceSafety() {
        MultiImpl impl;
        janus::core::ScopedPluginContext nullParent(nullptr, QStringLiteral("com.janus.nullParent"));
        QVERIFY(nullParent.services() != nullptr);
        nullParent.services()->registerService<AlphaService>(&impl);
        QCOMPARE(nullParent.services()->get<AlphaService>(), nullptr);
        nullParent.services()->unregisterService<AlphaService>();
        nullParent.seal();
        QVERIFY(nullParent.rollback());

        FakeHostContext nullServicesHost(nullptr);
        janus::core::ScopedPluginContext nullServices(&nullServicesHost, QStringLiteral("com.janus.nullServices"));
        nullServices.services()->registerService<AlphaService>(&impl);
        QCOMPARE(nullServices.services()->get<AlphaService>(), nullptr);
        nullServices.services()->unregisterService<AlphaService>();
        nullServices.seal();
        QVERIFY(nullServices.rollback());

        janus::plugin::ServiceLocator real;
        FakeHostContext host(&real);
        janus::core::ScopedPluginContext scoped(&host, QStringLiteral("com.janus.nullClear"));
        scoped.services()->registerService<AlphaService>(&impl);
        QCOMPARE(real.get<AlphaService>(), static_cast<AlphaService*>(&impl));
        scoped.services()->registerService<AlphaService>(nullptr);
        QCOMPARE(real.get<AlphaService>(), nullptr);
        QCOMPARE(scoped.services()->get<AlphaService>(), nullptr);
        QVERIFY(scoped.rollback());
        QCOMPARE(real.get<AlphaService>(), nullptr);
    }

    void scopedContextSealExplicitUnregisterAndThrowingRollback() {
        MultiImpl impl1;
        AltMultiImpl impl2;

        // 1. seal() blocks late registerService while allowing unregisterService.
        {
            janus::plugin::ServiceLocator real;
            FakeHostContext host(&real);
            janus::core::ScopedPluginContext scoped(&host, QStringLiteral("com.janus.seal"));

            scoped.services()->registerService<AlphaService>(&impl1);
            scoped.seal();
            scoped.services()->registerService<BetaService>(&impl1);
            QCOMPARE(real.get<BetaService>(), nullptr);
            QCOMPARE(scoped.services()->get<BetaService>(), nullptr);

            scoped.services()->unregisterService<AlphaService>();
            QCOMPARE(real.get<AlphaService>(), nullptr);
            QVERIFY(scoped.rollback());
        }

        // 2. Explicit unregisterService prevents clobbering another owner's later registration on rollback.
        {
            janus::plugin::ServiceLocator real;
            FakeHostContext host(&real);
            janus::core::ScopedPluginContext scoped(&host, QStringLiteral("com.janus.explicit"));

            scoped.services()->registerService<AlphaService>(&impl1);
            scoped.services()->unregisterService<AlphaService>();
            QCOMPARE(real.get<AlphaService>(), nullptr);

            real.registerService<AlphaService>(&impl2);
            QVERIFY(scoped.rollback());
            QCOMPARE(real.get<AlphaService>(), static_cast<AlphaService*>(&impl2));
            QCOMPARE(real.get<AlphaService>()->alphaValue(), 314);
        }

        // 3. Throwing unregisterService during rollback isolates exception, unregisters earlier services,
        //    returns false, retains the failed key, and succeeds on retry rollback.
        {
            ThrowingServiceLocator throwing;
            FakeHostContext host(&throwing);
            janus::core::ScopedPluginContext scoped(&host, QStringLiteral("com.janus.throwing"));

            scoped.services()->registerService<AlphaService>(&impl1);
            scoped.services()->registerService<BetaService>(&impl1);
            throwing.throwOnIface = QString::fromLatin1(BetaService::kInterfaceId);

            QVERIFY(!scoped.rollback());
            QCOMPARE(throwing.get<AlphaService>(), nullptr);
            QCOMPARE(throwing.get<BetaService>(), static_cast<BetaService*>(&impl1));

            throwing.throwOnIface.clear();
            QVERIFY(scoped.rollback());
            QCOMPARE(throwing.get<BetaService>(), nullptr);
        }
    }

    void concurrentRegisterGetUnregisterSafety() {
        janus::plugin::ServiceLocator locator;
        MultiImpl impl1;
        AltMultiImpl impl2;

        constexpr int kThreads = 6;
        constexpr int kIterations = 2000;
        std::atomic<int> ready{0};
        std::atomic<bool> start{false};
        std::atomic<bool> badValue{false};

        std::vector<std::thread> threads;
        threads.reserve(kThreads);

        auto waitStart = [&]() {
            ready.fetch_add(1, std::memory_order_release);
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
        };

        for (int w = 0; w < 2; ++w) {
            threads.emplace_back([&, w]() {
                waitStart();
                for (int i = 0; i < kIterations; ++i) {
                    switch ((i + w) % 4) {
                    case 0:
                        locator.registerService<AlphaService>(&impl1);
                        break;
                    case 1:
                        locator.registerService<AlphaService>(&impl2);
                        break;
                    case 2:
                        locator.unregisterService<AlphaService>();
                        break;
                    case 3:
                        locator.registerService<AlphaService>(nullptr);
                        break;
                    }
                }
            });
            threads.emplace_back([&, w]() {
                waitStart();
                for (int i = 0; i < kIterations; ++i) {
                    switch ((i + w) % 4) {
                    case 0:
                        locator.registerService<BetaService>(&impl1);
                        break;
                    case 1:
                        locator.registerService<BetaService>(&impl2);
                        break;
                    case 2:
                        locator.unregisterService<BetaService>();
                        break;
                    case 3:
                        locator.registerService<BetaService>(nullptr);
                        break;
                    }
                }
            });
        }

        for (int r = 0; r < 2; ++r) {
            threads.emplace_back([&]() {
                waitStart();
                for (int i = 0; i < kIterations; ++i) {
                    if (AlphaService* a = locator.get<AlphaService>()) {
                        if (a == static_cast<AlphaService*>(&impl1)) {
                            if (a->alphaValue() != 112) badValue.store(true, std::memory_order_relaxed);
                        } else if (a == static_cast<AlphaService*>(&impl2)) {
                            if (a->alphaValue() != 314) badValue.store(true, std::memory_order_relaxed);
                        } else {
                            badValue.store(true, std::memory_order_relaxed);
                        }
                    }
                    if (BetaService* b = locator.get<BetaService>()) {
                        if (b == static_cast<BetaService*>(&impl1)) {
                            if (b->betaValue() != 224) badValue.store(true, std::memory_order_relaxed);
                        } else if (b == static_cast<BetaService*>(&impl2)) {
                            if (b->betaValue() != 426) badValue.store(true, std::memory_order_relaxed);
                        } else {
                            badValue.store(true, std::memory_order_relaxed);
                        }
                    }
                }
            });
        }

        while (ready.load(std::memory_order_acquire) < kThreads) {
            std::this_thread::yield();
        }
        start.store(true, std::memory_order_release);

        for (auto& t : threads) t.join();
        QVERIFY(!badValue.load(std::memory_order_acquire));

        locator.unregisterService<AlphaService>();
        locator.unregisterService<BetaService>();
        QCOMPARE(locator.get<AlphaService>(), nullptr);
        QCOMPARE(locator.get<BetaService>(), nullptr);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(ServiceLocator, ServiceLocatorTest)
#include "ServiceLocatorTest.moc"
