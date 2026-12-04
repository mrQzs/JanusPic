#pragma once

#include "janus/plugin/janus_plugin_export.h"
#include "janus/spi/InfraPlatformSpi.h"
#include <QByteArray>
#include <QList>
#include <QString>
#include <memory>

namespace janus::plugin::market {

// Empty error means success. Production trust is derived only from the
// Authenticode-verified running application (Windows) or pinned CMS trust
// root/SPKI (POSIX), never from downloaded metadata.
JANUS_PLUGIN_API QString verifyOfficialMarketSignature(const QByteArray& bytes,
                                                       const QByteArray& cms);
JANUS_PLUGIN_API QString officialMarketTrustError();
JANUS_PLUGIN_API std::unique_ptr<janus::spi::ISignatureVerifier> createOfficialSignatureVerifier();

// Private SDK test seam. No app setting, environment variable, or UI action
// uses this policy. Roots exist only in a temporary CryptoAPI memory store.
struct MarketSignatureTestPolicy {
    QString publisher;
    QByteArray leafSha256; // Lowercase hexadecimal SHA-256 of DER certificate.
    QList<QByteArray> exclusiveRootsDer;
};
JANUS_PLUGIN_API QString verifyMarketSignatureForTest(
    const QByteArray& bytes, const QByteArray& cms, const MarketSignatureTestPolicy& policy);

} // namespace janus::plugin::market
