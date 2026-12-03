#include "janus/base/NetworkProxyPolicy.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QUrl>

#include <atomic>

namespace janus::base {
namespace {

std::atomic<const IConfigStore*> g_defaultConfigStore{nullptr};

bool parseProxyUrl(const QString& urlText, QNetworkProxy* proxyOut, QString* errorOut) {
    const QString trimmed = urlText.trimmed();
    if (trimmed.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Proxy URL must not be empty.");
        return false;
    }

    const QUrl url(trimmed, QUrl::StrictMode);
    if (!url.isValid() || url.isRelative()) {
        if (errorOut) *errorOut = QStringLiteral("Invalid proxy URL: %1").arg(trimmed);
        return false;
    }

    const QString scheme = url.scheme().toLower();
    QNetworkProxy::ProxyType proxyType = QNetworkProxy::NoProxy;
    if (scheme == QLatin1String("http")) {
        proxyType = QNetworkProxy::HttpProxy;
    } else if (scheme == QLatin1String("socks5") || scheme == QLatin1String("socks5h")) {
        proxyType = QNetworkProxy::Socks5Proxy;
    } else {
        if (errorOut) {
            *errorOut = QStringLiteral("Unsupported proxy scheme '%1' (expected http, socks5, or socks5h).")
                            .arg(url.scheme());
        }
        return false;
    }

    const QString host = url.host().trimmed();
    if (host.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Proxy URL is missing a host: %1").arg(trimmed);
        return false;
    }

    const int port = url.port(-1);
    if (port < 1 || port > 65535) {
        if (errorOut) {
            *errorOut = QStringLiteral("Proxy URL must specify a port in 1..65535: %1").arg(trimmed);
        }
        return false;
    }

    if ((!url.path().isEmpty() && url.path() != QLatin1String("/"))
        || url.hasQuery() || url.hasFragment()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Proxy URL must not include a path, query, or fragment: %1")
                            .arg(trimmed);
        }
        return false;
    }

    if (proxyOut) {
        *proxyOut = QNetworkProxy(proxyType, host, static_cast<quint16>(port),
                                  url.userName(), url.password());
    }
    return true;
}

QString firstEnvProxyValue() {
    static constexpr const char* kEnvNames[] = {
        "HTTPS_PROXY", "https_proxy",
        "HTTP_PROXY",  "http_proxy",
        "ALL_PROXY",   "all_proxy",
    };
    for (const char* name : kEnvNames) {
        const QString value = qEnvironmentVariable(name).trimmed();
        if (!value.isEmpty()) return value;
    }
    return {};
}

ProxyApplyResult failSafeDirect(QNetworkAccessManager& nam, const QString& reason) {
    Logger::instance().warn(QStringLiteral("janus.network"), reason);
    nam.setProxy(QNetworkProxy::NoProxy);
    return ProxyApplyResult{false, ProxyMode::Direct, reason};
}

}  // namespace

bool validateProxyUrl(const QString& urlText, QString* errorOut) {
    return parseProxyUrl(urlText, nullptr, errorOut);
}

ProxyApplyResult applyNetworkProxy(QNetworkAccessManager& nam, const ProxyConfig& config) {
    switch (config.mode) {
    case ProxyMode::Direct:
        nam.setProxy(QNetworkProxy::NoProxy);
        return ProxyApplyResult{true, ProxyMode::Direct, {}};
    case ProxyMode::System:
        nam.setProxy(QNetworkProxy::DefaultProxy);
        return ProxyApplyResult{true, ProxyMode::System, {}};
    case ProxyMode::Manual: {
        QNetworkProxy proxy;
        QString error;
        if (!parseProxyUrl(config.url, &proxy, &error)) {
            return failSafeDirect(nam, error);
        }
        nam.setProxy(proxy);
        return ProxyApplyResult{true, ProxyMode::Manual, {}};
    }
    case ProxyMode::Env: {
        const QString envUrl = firstEnvProxyValue();
        if (envUrl.isEmpty()) {
            nam.setProxy(QNetworkProxy::NoProxy);
            return ProxyApplyResult{true, ProxyMode::Direct, {}};
        }
        QNetworkProxy proxy;
        QString error;
        if (!parseProxyUrl(envUrl, &proxy, &error)) {
            return failSafeDirect(nam, error);
        }
        nam.setProxy(proxy);
        return ProxyApplyResult{true, ProxyMode::Env, {}};
    }
    }
    return failSafeDirect(nam, QStringLiteral("Unknown network proxy mode."));
}

ProxyApplyResult applyNetworkProxy(QNetworkAccessManager& nam, const IConfigStore* config) {
    const IConfigStore* store = config ? config : defaultNetworkProxyConfigStore();
    if (store) {
        const QString modeStr =
            store->get(QStringLiteral("network/proxyMode")).toString().trimmed().toLower();
        if (!modeStr.isEmpty()) {
            if (modeStr == QLatin1String("none") || modeStr == QLatin1String("direct")) {
                return applyNetworkProxy(nam, ProxyConfig{ProxyMode::Direct, {}});
            }
            if (modeStr == QLatin1String("system")) {
                return applyNetworkProxy(nam, ProxyConfig{ProxyMode::System, {}});
            }
            if (modeStr == QLatin1String("env")) {
                return applyNetworkProxy(nam, ProxyConfig{ProxyMode::Env, {}});
            }
            if (modeStr == QLatin1String("manual")) {
                const QString url =
                    store->get(QStringLiteral("network/proxyUrl")).toString().trimmed();
                return applyNetworkProxy(nam, ProxyConfig{ProxyMode::Manual, url});
            }
            return failSafeDirect(
                nam,
                QStringLiteral("Invalid network/proxyMode '%1'; falling back to direct.")
                    .arg(modeStr));
        }
    }

    const QString envOverride = qEnvironmentVariable("JANUS_PROXY").trimmed();
    if (!envOverride.isEmpty()) {
        const QString lower = envOverride.toLower();
        if (lower == QLatin1String("none") || lower == QLatin1String("direct")) {
            return applyNetworkProxy(nam, ProxyConfig{ProxyMode::Direct, {}});
        }
        if (lower == QLatin1String("system")) {
            return applyNetworkProxy(nam, ProxyConfig{ProxyMode::System, {}});
        }
        if (lower == QLatin1String("env")) {
            return applyNetworkProxy(nam, ProxyConfig{ProxyMode::Env, {}});
        }
        return applyNetworkProxy(nam, ProxyConfig{ProxyMode::Manual, envOverride});
    }

    return applyNetworkProxy(nam, ProxyConfig{ProxyMode::Direct, {}});
}

void setDefaultNetworkProxyConfigStore(const IConfigStore* config) noexcept {
    g_defaultConfigStore.store(config, std::memory_order_release);
}

const IConfigStore* defaultNetworkProxyConfigStore() noexcept {
    return g_defaultConfigStore.load(std::memory_order_acquire);
}

ScopedNetworkProxyConfig::ScopedNetworkProxyConfig(const IConfigStore* config) noexcept
    : m_previous(g_defaultConfigStore.exchange(config, std::memory_order_acq_rel)) {}

ScopedNetworkProxyConfig::~ScopedNetworkProxyConfig() {
    g_defaultConfigStore.store(m_previous, std::memory_order_release);
}

}  // namespace janus::base
