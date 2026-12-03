#pragma once

#include "janus/base/janus_base_export.h"

#include <QString>

class QNetworkAccessManager;

namespace janus::base {

class IConfigStore;

enum class ProxyMode {
    Direct,
    System,
    Manual,
    Env,
};

struct JANUS_BASE_API ProxyConfig {
    ProxyMode mode = ProxyMode::Direct;
    QString url;
};

struct JANUS_BASE_API ProxyApplyResult {
    bool ok = true;
    ProxyMode effectiveMode = ProxyMode::Direct;
    QString error;
};

JANUS_BASE_API bool validateProxyUrl(const QString& urlText, QString* errorOut = nullptr);

JANUS_BASE_API ProxyApplyResult applyNetworkProxy(QNetworkAccessManager& nam,
                                                  const IConfigStore* config = nullptr);

JANUS_BASE_API ProxyApplyResult applyNetworkProxy(QNetworkAccessManager& nam,
                                                  const ProxyConfig& config);

JANUS_BASE_API void setDefaultNetworkProxyConfigStore(const IConfigStore* config) noexcept;
JANUS_BASE_API const IConfigStore* defaultNetworkProxyConfigStore() noexcept;

class JANUS_BASE_API ScopedNetworkProxyConfig final {
public:
    explicit ScopedNetworkProxyConfig(const IConfigStore* config) noexcept;
    ~ScopedNetworkProxyConfig();

    ScopedNetworkProxyConfig(const ScopedNetworkProxyConfig&) = delete;
    ScopedNetworkProxyConfig& operator=(const ScopedNetworkProxyConfig&) = delete;

private:
    const IConfigStore* m_previous = nullptr;
};

}  // namespace janus::base
