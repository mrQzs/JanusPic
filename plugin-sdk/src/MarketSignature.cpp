#include "MarketSignature.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <vector>
#include <cstring>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#endif

#ifndef JANUS_UPDATE_PUBLISHER
#define JANUS_UPDATE_PUBLISHER "JanusPic"
#endif

namespace janus::plugin::market {
namespace {
constexpr qsizetype kMaxSignedBytes = 64 * 1024 * 1024;
constexpr qsizetype kMaxSignatureBytes = 1024 * 1024;

struct ApplicationTrust {
    QString error;
    QString publisher;
    QByteArray pin;
};

#ifdef Q_OS_WIN
QString winError(const char* operation, DWORD code = GetLastError()) {
    return QStringLiteral("%1 (0x%2)").arg(QString::fromLatin1(operation))
        .arg(quint32(code), 8, 16, QLatin1Char('0'));
}
struct CertOwner {
    PCCERT_CONTEXT value = nullptr;
    ~CertOwner() { if (value) CertFreeCertificateContext(value); }
};
struct StoreOwner {
    HCERTSTORE value = nullptr;
    ~StoreOwner() { if (value) CertCloseStore(value, 0); }
};
struct MessageOwner {
    HCRYPTMSG value = nullptr;
    ~MessageOwner() { if (value) CryptMsgClose(value); }
};
struct EngineOwner {
    HCERTCHAINENGINE value = nullptr;
    ~EngineOwner() { if (value) CertFreeCertificateChainEngine(value); }
};
struct ChainOwner {
    PCCERT_CHAIN_CONTEXT value = nullptr;
    ~ChainOwner() { if (value) CertFreeCertificateChain(value); }
};

QByteArray certificatePin(PCCERT_CONTEXT cert) {
    return QCryptographicHash::hash(QByteArrayView(
        reinterpret_cast<const char*>(cert->pbCertEncoded), cert->cbCertEncoded),
        QCryptographicHash::Sha256).toHex();
}

QString certificatePublisher(PCCERT_CONTEXT cert) {
    const DWORD size = CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, nullptr, 0);
    if (size <= 1 || size > 4096) return {};
    std::vector<wchar_t> buffer(size);
    if (CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr,
                           buffer.data(), size) != size) return {};
    return QString::fromWCharArray(buffer.data()).trimmed();
}

bool hasCodeSigningEku(PCCERT_CONTEXT cert) {
    // Absence of an EKU means unrestricted usage in some Windows APIs. This
    // protocol deliberately requires an explicit code-signing extension.
    if (!CertFindExtension(szOID_ENHANCED_KEY_USAGE,
                           cert->pCertInfo->cExtension, cert->pCertInfo->rgExtension)) return false;
    DWORD size = 0;
    if (!CertGetEnhancedKeyUsage(cert, CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG, nullptr, &size)
        || size < sizeof(CERT_ENHKEY_USAGE) || size > 65536) return false;
    std::vector<BYTE> bytes(size);
    auto* usage = reinterpret_cast<PCERT_ENHKEY_USAGE>(bytes.data());
    if (!CertGetEnhancedKeyUsage(cert, CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG, usage, &size)) return false;
    for (DWORD i = 0; i < usage->cUsageIdentifier; ++i)
        if (std::strcmp(usage->rgpszUsageIdentifier[i], szOID_PKIX_KP_CODE_SIGNING) == 0) return true;
    return false;
}

ApplicationTrust applicationTrust() {
    ApplicationTrust result;
    result.publisher = QString::fromUtf8(JANUS_UPDATE_PUBLISHER).trimmed();
    if (result.publisher.isEmpty()) {
        result.error = QStringLiteral("Official plugin publisher is not configured");
        return result;
    }
    const QString path = QCoreApplication::applicationFilePath();
    if (path.isEmpty()) {
        result.error = QStringLiteral("Cannot locate the signed application");
        return result;
    }
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = reinterpret_cast<LPCWSTR>(path.utf16());
    WINTRUST_DATA trust{};
    trust.cbStruct = sizeof(trust);
    trust.dwUIChoice = WTD_UI_NONE;
    trust.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    trust.dwUnionChoice = WTD_CHOICE_FILE;
    trust.pFile = &file;
    trust.dwStateAction = WTD_STATEACTION_VERIFY;
    trust.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG verified = WinVerifyTrust(nullptr, &policy, &trust);
    if (verified != ERROR_SUCCESS) {
        result.error = winError("Official plugin installation requires a trusted signed application", DWORD(verified));
    } else {
        // Read the signer selected by the successful trust provider, rather
        // than independently choosing an unverified embedded certificate.
        const HMODULE module = GetModuleHandleW(L"wintrust.dll");
        using ProviderFn = CRYPT_PROVIDER_DATA* (WINAPI*)(HANDLE);
        using SignerFn = CRYPT_PROVIDER_SGNR* (WINAPI*)(CRYPT_PROVIDER_DATA*, DWORD, BOOL, DWORD);
        const auto providerFn = module ? reinterpret_cast<ProviderFn>(
            GetProcAddress(module, "WTHelperProvDataFromStateData")) : nullptr;
        const auto signerFn = module ? reinterpret_cast<SignerFn>(
            GetProcAddress(module, "WTHelperGetProvSignerFromChain")) : nullptr;
        auto* provider = providerFn ? providerFn(trust.hWVTStateData) : nullptr;
        auto* signer = provider && signerFn ? signerFn(provider, 0, FALSE, 0) : nullptr;
        PCCERT_CONTEXT cert = signer && signer->csCertChain > 0
            ? signer->pasCertChain[0].pCert : nullptr;
        if (!cert || !hasCodeSigningEku(cert))
            result.error = QStringLiteral("Application signer is not a code-signing certificate");
        else if (certificatePublisher(cert) != result.publisher)
            result.error = QStringLiteral("Application publisher does not match the official plugin publisher");
        else result.pin = certificatePin(cert);
    }
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &trust);
    return result;
}

QString verifyCms(const QByteArray& bytes, const QByteArray& cms,
                  const QString& publisher, const QByteArray& pin, HCERTCHAINENGINE engine) {
    if (bytes.isEmpty() || bytes.size() > kMaxSignedBytes
        || cms.isEmpty() || cms.size() > kMaxSignatureBytes)
        return QStringLiteral("Signed plugin content or signature has an invalid size");
    if (publisher.isEmpty() || pin.size() != 64)
        return QStringLiteral("Plugin signature trust policy is incomplete");
    CRYPT_DATA_BLOB blob{};
    blob.cbData = DWORD(cms.size());
    blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(cms.constData()));
    StoreOwner store;
    MessageOwner message;
    if (!CryptQueryObject(CERT_QUERY_OBJECT_BLOB, &blob, CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED,
                          CERT_QUERY_FORMAT_FLAG_BINARY, 0, nullptr, nullptr, nullptr,
                          &store.value, &message.value, nullptr))
        return winError("Cannot decode the plugin CMS signature");
    DWORD signers = 0;
    DWORD size = sizeof(signers);
    if (!CryptMsgGetParam(message.value, CMSG_SIGNER_COUNT_PARAM, 0, &signers, &size) || signers != 1)
        return QStringLiteral("Plugin CMS signature must contain exactly one signer");
    size = 0;
    if (!CryptMsgGetParam(message.value, CMSG_SIGNER_INFO_PARAM, 0, nullptr, &size)
        || size < sizeof(CMSG_SIGNER_INFO) || size > DWORD(kMaxSignatureBytes))
        return QStringLiteral("Invalid plugin CMS signer information");
    std::vector<BYTE> signerBytes(size);
    if (!CryptMsgGetParam(message.value, CMSG_SIGNER_INFO_PARAM, 0, signerBytes.data(), &size))
        return winError("Cannot read plugin CMS signer information");
    const auto* signer = reinterpret_cast<const CMSG_SIGNER_INFO*>(signerBytes.data());
    if (!signer->HashAlgorithm.pszObjId
        || std::strcmp(signer->HashAlgorithm.pszObjId, szOID_NIST_sha256) != 0)
        return QStringLiteral("Plugin CMS signature must use SHA-256");

    CRYPT_VERIFY_MESSAGE_PARA verify{};
    verify.cbSize = sizeof(verify);
    verify.dwMsgAndCertEncodingType = X509_ASN_ENCODING | PKCS_7_ASN_ENCODING;
    const BYTE* content = reinterpret_cast<const BYTE*>(bytes.constData());
    DWORD contentSize = DWORD(bytes.size());
    CertOwner certificate;
    if (!CryptVerifyDetachedMessageSignature(&verify, 0,
            reinterpret_cast<const BYTE*>(cms.constData()), DWORD(cms.size()),
            1, &content, &contentSize, &certificate.value))
        return winError("Plugin CMS cryptographic signature verification failed");
    if (!certificate.value)
        return QStringLiteral("Plugin CMS signature does not include its signer certificate");
    if (certificatePin(certificate.value) != pin.toLower())
        return QStringLiteral("Plugin signer does not match the trusted application certificate");
    if (certificatePublisher(certificate.value) != publisher)
        return QStringLiteral("Plugin signer publisher does not match the trusted publisher");
    if (!hasCodeSigningEku(certificate.value))
        return QStringLiteral("Plugin signer requires an explicit code-signing EKU");
    if (CertVerifyTimeValidity(nullptr, certificate.value->pCertInfo) != 0)
        return QStringLiteral("Plugin signer certificate is not currently valid");

    LPSTR usages[] = {const_cast<LPSTR>(szOID_PKIX_KP_CODE_SIGNING)};
    CERT_CHAIN_PARA parameters{};
    parameters.cbSize = sizeof(parameters);
    parameters.RequestedUsage.dwType = USAGE_MATCH_TYPE_AND;
    parameters.RequestedUsage.Usage.cUsageIdentifier = 1;
    parameters.RequestedUsage.Usage.rgpszUsageIdentifier = usages;
    ChainOwner chain;
    // Application verification populates normal Windows revocation caches.
    // CMS checks use those caches only, supporting offline import without
    // silently ignoring unavailable or revoked certificate status.
    const DWORD flags = CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL
        | CERT_CHAIN_REVOCATION_CHECK_CACHE_ONLY | CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
    if (!CertGetCertificateChain(engine, certificate.value, nullptr, store.value,
                                  &parameters, flags, nullptr, &chain.value))
        return winError("Cannot build the plugin signer certificate chain");
    CERT_CHAIN_POLICY_PARA chainPolicy{};
    chainPolicy.cbSize = sizeof(chainPolicy);
    CERT_CHAIN_POLICY_STATUS status{};
    status.cbSize = sizeof(status);
    if (!CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_AUTHENTICODE,
            chain.value, &chainPolicy, &status))
        return winError("Cannot evaluate plugin code-signing certificate policy");
    if (status.dwError || chain.value->TrustStatus.dwErrorStatus)
        return winError("Plugin signer certificate chain is not trusted",
                        status.dwError ? status.dwError : chain.value->TrustStatus.dwErrorStatus);
    return {};
}
#endif

const ApplicationTrust& officialTrust() {
#ifdef Q_OS_WIN
    static const ApplicationTrust trust = applicationTrust();
#else
    static const ApplicationTrust trust{QStringLiteral("Official plugin signature verification requires Windows"), {}, {}};
#endif
    return trust;
}
} // namespace

QString officialMarketTrustError() { return officialTrust().error; }

QString verifyOfficialMarketSignature(const QByteArray& bytes, const QByteArray& cms) {
    const auto& trust = officialTrust();
    if (!trust.error.isEmpty()) return trust.error;
#ifdef Q_OS_WIN
    return verifyCms(bytes, cms, trust.publisher, trust.pin, nullptr);
#else
    Q_UNUSED(bytes);
    Q_UNUSED(cms);
    return QStringLiteral("Official plugin signature verification requires Windows");
#endif
}

QString verifyMarketSignatureForTest(const QByteArray& bytes, const QByteArray& cms,
                                     const MarketSignatureTestPolicy& policy) {
#ifdef Q_OS_WIN
    if (policy.exclusiveRootsDer.isEmpty() || policy.exclusiveRootsDer.size() > 8)
        return QStringLiteral("Tests require explicit in-memory certificate roots");
    StoreOwner roots;
    roots.value = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, nullptr);
    if (!roots.value) return winError("Cannot create test certificate memory store");
    for (const QByteArray& der : policy.exclusiveRootsDer) {
        if (der.isEmpty() || der.size() > 65536
            || !CertAddEncodedCertificateToStore(roots.value, X509_ASN_ENCODING,
                reinterpret_cast<const BYTE*>(der.constData()), DWORD(der.size()),
                CERT_STORE_ADD_ALWAYS, nullptr))
            return QStringLiteral("Invalid test certificate root");
    }
    CERT_CHAIN_ENGINE_CONFIG config{};
    config.cbSize = sizeof(config);
    config.hExclusiveRoot = roots.value;
    config.dwFlags = CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL;
    EngineOwner engine;
    if (!CertCreateCertificateChainEngine(&config, &engine.value))
        return winError("Cannot create test certificate chain engine");
    return verifyCms(bytes, cms, policy.publisher, policy.leafSha256, engine.value);
#else
    Q_UNUSED(bytes);
    Q_UNUSED(cms);
    Q_UNUSED(policy);
    return QStringLiteral("Official plugin signature verification requires Windows");
#endif
}
} // namespace janus::plugin::market
