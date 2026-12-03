#include "janus/base/ConfigStore.h"
#include "janus/base/NetworkProxyPolicy.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QtTest>

#include <optional>
#include <vector>

namespace {

class MemoryConfigStore final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& defaultValue) const override {
        return m_values.value(key, defaultValue);
    }
    void set(const QString& key, const QVariant& value) override {
        m_values.insert(key, value);
    }
    void remove(const QString& key) override {
        m_values.remove(key);
    }
    void sync() override {}

private:
    QHash<QString, QVariant> m_values;
};

class EnvVarRestorer final {
public:
    explicit EnvVarRestorer(std::initializer_list<const char*> names) {
        for (const char* name : names) {
            Saved entry;
            entry.name = name;
            if (qEnvironmentVariableIsSet(name)) {
                entry.value = qgetenv(name);
            }
            m_saved.push_back(entry);
            qunsetenv(name);
        }
    }

    ~EnvVarRestorer() {
        for (const Saved& entry : m_saved) {
            if (entry.value.has_value()) {
                qputenv(entry.name, *entry.value);
            } else {
                qunsetenv(entry.name);
            }
        }
    }

private:
    struct Saved {
        const char* name = nullptr;
        std::optional<QByteArray> value;
    };
    std::vector<Saved> m_saved;
};

}  // namespace

class NetworkProxyPolicyTest : public QObject {
    Q_OBJECT

private slots:
    void defaultsToNoProxy() {
        EnvVarRestorer envGuard({"JANUS_PROXY", "HTTPS_PROXY", "https_proxy",
                                 "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"});
        QNetworkAccessManager nam;
        nam.setProxy(QNetworkProxy::DefaultProxy);

        const auto res = janus::base::applyNetworkProxy(nam);
        QVERIFY(res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Direct);
        QVERIFY(res.error.isEmpty());
        QCOMPARE(nam.proxy().type(), QNetworkProxy::NoProxy);
    }

    void explicitDirectAndSystemModes() {
        QNetworkAccessManager nam;
        auto res = janus::base::applyNetworkProxy(
            nam, janus::base::ProxyConfig{janus::base::ProxyMode::System, {}});
        QVERIFY(res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::System);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::DefaultProxy);

        res = janus::base::applyNetworkProxy(
            nam, janus::base::ProxyConfig{janus::base::ProxyMode::Direct, {}});
        QVERIFY(res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Direct);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::NoProxy);
    }

    void manualHttpAndSocks5WithAuth() {
        QNetworkAccessManager nam;
        auto res = janus::base::applyNetworkProxy(
            nam,
            janus::base::ProxyConfig{janus::base::ProxyMode::Manual,
                                     QStringLiteral("  http://alice:s3cr3t@127.0.0.1:8080/  ")});
        QVERIFY(res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Manual);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::HttpProxy);
        QCOMPARE(nam.proxy().hostName(), QStringLiteral("127.0.0.1"));
        QCOMPARE(nam.proxy().port(), quint16(8080));
        QCOMPARE(nam.proxy().user(), QStringLiteral("alice"));
        QCOMPARE(nam.proxy().password(), QStringLiteral("s3cr3t"));

        res = janus::base::applyNetworkProxy(
            nam,
            janus::base::ProxyConfig{janus::base::ProxyMode::Manual,
                                     QStringLiteral("socks5://10.0.0.2:1080")});
        QVERIFY(res.ok);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::Socks5Proxy);
        QCOMPARE(nam.proxy().hostName(), QStringLiteral("10.0.0.2"));
        QCOMPARE(nam.proxy().port(), quint16(1080));

        res = janus::base::applyNetworkProxy(
            nam,
            janus::base::ProxyConfig{janus::base::ProxyMode::Manual,
                                     QStringLiteral("SOCKS5H://proxy.internal:1081")});
        QVERIFY(res.ok);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::Socks5Proxy);
        QCOMPARE(nam.proxy().hostName(), QStringLiteral("proxy.internal"));
        QCOMPARE(nam.proxy().port(), quint16(1081));
    }

    void envModeReadsEnvironmentOrDefaultsDirect() {
        EnvVarRestorer envGuard({"HTTPS_PROXY", "https_proxy",
                                 "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"});
        QNetworkAccessManager nam;
        nam.setProxy(QNetworkProxy::DefaultProxy);

        auto res = janus::base::applyNetworkProxy(
            nam, janus::base::ProxyConfig{janus::base::ProxyMode::Env, {}});
        QVERIFY(res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Direct);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::NoProxy);

        qputenv("HTTPS_PROXY", "http://127.0.0.1:3128");
        res = janus::base::applyNetworkProxy(
            nam, janus::base::ProxyConfig{janus::base::ProxyMode::Env, {}});
        QVERIFY(res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Env);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::HttpProxy);
        QCOMPARE(nam.proxy().hostName(), QStringLiteral("127.0.0.1"));
        QCOMPARE(nam.proxy().port(), quint16(3128));
    }

    void configStoreLiveUpdatesAndScopedBinding() {
        EnvVarRestorer envGuard({"JANUS_PROXY"});
        MemoryConfigStore cfg;
        QNetworkAccessManager nam;

        QCOMPARE(janus::base::defaultNetworkProxyConfigStore(), nullptr);
        {
            janus::base::ScopedNetworkProxyConfig guard(&cfg);
            QCOMPARE(janus::base::defaultNetworkProxyConfigStore(), &cfg);

            cfg.set(QStringLiteral("network/proxyMode"), QStringLiteral("manual"));
            cfg.set(QStringLiteral("network/proxyUrl"), QStringLiteral("http://127.0.0.1:8888"));
            auto res = janus::base::applyNetworkProxy(nam);
            QVERIFY(res.ok);
            QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Manual);
            QCOMPARE(nam.proxy().type(), QNetworkProxy::HttpProxy);
            QCOMPARE(nam.proxy().port(), quint16(8888));

            cfg.set(QStringLiteral("network/proxyMode"), QStringLiteral("system"));
            res = janus::base::applyNetworkProxy(nam);
            QVERIFY(res.ok);
            QCOMPARE(res.effectiveMode, janus::base::ProxyMode::System);
            QCOMPARE(nam.proxy().type(), QNetworkProxy::DefaultProxy);

            cfg.set(QStringLiteral("network/proxyMode"), QStringLiteral("none"));
            res = janus::base::applyNetworkProxy(nam);
            QVERIFY(res.ok);
            QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Direct);
            QCOMPARE(nam.proxy().type(), QNetworkProxy::NoProxy);
        }
        QCOMPARE(janus::base::defaultNetworkProxyConfigStore(), nullptr);
    }

    void invalidManualUrlsFailSafeToNoProxy() {
        const QStringList invalidUrls = {
            QStringLiteral(""),
            QStringLiteral("   "),
            QStringLiteral("ftp://127.0.0.1:21"),
            QStringLiteral("https://127.0.0.1:8443"),
            QStringLiteral("http://:8080"),
            QStringLiteral("http://127.0.0.1"),
            QStringLiteral("http://127.0.0.1:0"),
            QStringLiteral("http://127.0.0.1:70000"),
            QStringLiteral("http://127.0.0.1:8080/path"),
            QStringLiteral("http://127.0.0.1:8080?k=v"),
            QStringLiteral("not a url"),
        };

        for (const QString& bad : invalidUrls) {
            QString err;
            QVERIFY2(!janus::base::validateProxyUrl(bad, &err), qPrintable(bad));
            QVERIFY(!err.isEmpty());

            QNetworkAccessManager nam;
            nam.setProxy(QNetworkProxy::DefaultProxy);
            const auto res = janus::base::applyNetworkProxy(
                nam, janus::base::ProxyConfig{janus::base::ProxyMode::Manual, bad});
            QVERIFY2(!res.ok, qPrintable(bad));
            QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Direct);
            QVERIFY(!res.error.isEmpty());
            QCOMPARE(nam.proxy().type(), QNetworkProxy::NoProxy);
        }
    }

    void invalidConfigModeAndEnvFailSafeToNoProxy() {
        EnvVarRestorer envGuard({"JANUS_PROXY", "HTTPS_PROXY", "https_proxy",
                                 "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"});
        MemoryConfigStore cfg;
        cfg.set(QStringLiteral("network/proxyMode"), QStringLiteral("bogus-mode"));

        QNetworkAccessManager nam;
        nam.setProxy(QNetworkProxy::DefaultProxy);
        auto res = janus::base::applyNetworkProxy(nam, &cfg);
        QVERIFY(!res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Direct);
        QVERIFY(!res.error.isEmpty());
        QCOMPARE(nam.proxy().type(), QNetworkProxy::NoProxy);

        qputenv("JANUS_PROXY", "ftp://bad-proxy:21");
        nam.setProxy(QNetworkProxy::DefaultProxy);
        res = janus::base::applyNetworkProxy(nam);
        QVERIFY(!res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Direct);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::NoProxy);

        qputenv("HTTPS_PROXY", "http://missing-port");
        nam.setProxy(QNetworkProxy::DefaultProxy);
        res = janus::base::applyNetworkProxy(
            nam, janus::base::ProxyConfig{janus::base::ProxyMode::Env, {}});
        QVERIFY(!res.ok);
        QCOMPARE(res.effectiveMode, janus::base::ProxyMode::Direct);
        QCOMPARE(nam.proxy().type(), QNetworkProxy::NoProxy);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(NetworkProxyPolicy, NetworkProxyPolicyTest)
#include "NetworkProxyPolicyTest.moc"
