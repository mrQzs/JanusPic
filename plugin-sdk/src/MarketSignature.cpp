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
#elif defined(JANUS_HAS_OPENSSL)
#include <openssl/asn1.h>
#include <openssl/bio.h>
#include <openssl/cms.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/objects.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#endif

#include <QFile>
#include <QFileInfo>

#ifndef JANUS_UPDATE_PUBLISHER
#define JANUS_UPDATE_PUBLISHER "JanusPic"
#endif
#ifndef JANUS_MARKET_TRUSTED_LEAF_SHA256
#define JANUS_MARKET_TRUSTED_LEAF_SHA256 ""
#endif
#ifndef JANUS_MARKET_TRUSTED_SPKI_SHA256
#define JANUS_MARKET_TRUSTED_SPKI_SHA256 ""
#endif
#ifndef JANUS_MARKET_TRUSTED_ROOT_PEM
#define JANUS_MARKET_TRUSTED_ROOT_PEM ""
#endif

namespace janus::plugin::market {
namespace {
constexpr qsizetype kMaxSignedBytes = 64 * 1024 * 1024;
constexpr qsizetype kMaxSignatureBytes = 1024 * 1024;

struct ApplicationTrust {
    QString error;
    QString publisher;
    QByteArray pin;
    QByteArray spkiPin;
    QList<QByteArray> rootsPem;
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
#elif defined(JANUS_HAS_OPENSSL)
struct BioOwner {
    BIO* value = nullptr;
    ~BioOwner() { if (value) BIO_free(value); }
};
struct CmsOwner {
    CMS_ContentInfo* value = nullptr;
    ~CmsOwner() { if (value) CMS_ContentInfo_free(value); }
};
struct StoreOwner {
    X509_STORE* value = nullptr;
    ~StoreOwner() { if (value) X509_STORE_free(value); }
};
struct StoreCtxOwner {
    X509_STORE_CTX* value = nullptr;
    ~StoreCtxOwner() { if (value) X509_STORE_CTX_free(value); }
};
struct X509Owner {
    X509* value = nullptr;
    ~X509Owner() { if (value) X509_free(value); }
};

QString openSslError(const char* operation) {
    unsigned long code = ERR_get_error();
    while (ERR_peek_error() != 0) code = ERR_get_error();
    if (code == 0) return QString::fromLatin1(operation);
    char buf[256] = {};
    ERR_error_string_n(code, buf, sizeof(buf));
    return QStringLiteral("%1 (%2)").arg(QString::fromLatin1(operation), QString::fromLatin1(buf));
}

QByteArray certificateLeafSha256(X509* cert) {
    unsigned char* der = nullptr;
    const int len = i2d_X509(cert, &der);
    if (len <= 0 || !der) return {};
    const QByteArray digest = QCryptographicHash::hash(
        QByteArrayView(reinterpret_cast<const char*>(der), len), QCryptographicHash::Sha256).toHex();
    OPENSSL_free(der);
    return digest;
}

QByteArray certificateSpkiSha256(X509* cert) {
    X509_PUBKEY* pubkey = X509_get_X509_PUBKEY(cert);
    if (!pubkey) return {};
    unsigned char* der = nullptr;
    const int len = i2d_X509_PUBKEY(pubkey, &der);
    if (len <= 0 || !der) return {};
    const QByteArray digest = QCryptographicHash::hash(
        QByteArrayView(reinterpret_cast<const char*>(der), len), QCryptographicHash::Sha256).toHex();
    OPENSSL_free(der);
    return digest;
}

QString certificateCommonName(X509* cert) {
    X509_NAME* subject = X509_get_subject_name(cert);
    if (!subject) return {};
    const int idx = X509_NAME_get_index_by_NID(subject, NID_commonName, -1);
    if (idx < 0) return {};
    X509_NAME_ENTRY* entry = X509_NAME_get_entry(subject, idx);
    ASN1_STRING* data = entry ? X509_NAME_ENTRY_get_data(entry) : nullptr;
    if (!data) return {};
    unsigned char* utf8 = nullptr;
    const int len = ASN1_STRING_to_UTF8(&utf8, data);
    if (len <= 0 || !utf8) return {};
    const QString result = QString::fromUtf8(reinterpret_cast<const char*>(utf8), len).trimmed();
    OPENSSL_free(utf8);
    return result;
}

bool hasCodeSigningEku(X509* cert) {
    auto* eku = static_cast<EXTENDED_KEY_USAGE*>(
        X509_get_ext_d2i(cert, NID_ext_key_usage, nullptr, nullptr));
    if (!eku) return false;
    bool found = false;
    const int count = sk_ASN1_OBJECT_num(eku);
    for (int i = 0; i < count; ++i) {
        if (OBJ_obj2nid(sk_ASN1_OBJECT_value(eku, i)) == NID_code_sign) {
            found = true;
            break;
        }
    }
    EXTENDED_KEY_USAGE_free(eku);
    return found;
}

QString verifyCmsOpenSsl(const QByteArray& bytes, const QByteArray& cms,
                         const QString& publisher, const QByteArray& leafPin,
                         const QByteArray& spkiPin, X509_STORE* store) {
    if (bytes.isEmpty() || bytes.size() > kMaxSignedBytes
        || cms.isEmpty() || cms.size() > kMaxSignatureBytes)
        return QStringLiteral("Signed plugin content or signature has an invalid size");
    const bool hasLeafPin = leafPin.size() == 64;
    const bool hasSpkiPin = spkiPin.size() == 64;
    if (publisher.isEmpty() || (!hasLeafPin && !hasSpkiPin) || !store)
        return QStringLiteral("Plugin signature trust policy is incomplete");

    ERR_clear_error();
    BioOwner cmsBio{BIO_new_mem_buf(cms.constData(), int(cms.size()))};
    if (!cmsBio.value) return QStringLiteral("Cannot allocate CMS BIO");
    CmsOwner cmsInfo{d2i_CMS_bio(cmsBio.value, nullptr)};
    if (!cmsInfo.value) return openSslError("Cannot decode the plugin CMS signature");

    STACK_OF(CMS_SignerInfo)* signers = CMS_get0_SignerInfos(cmsInfo.value);
    if (!signers || sk_CMS_SignerInfo_num(signers) != 1)
        return QStringLiteral("Plugin CMS signature must contain exactly one signer");
    CMS_SignerInfo* si = sk_CMS_SignerInfo_value(signers, 0);
    X509_ALGOR* digestAlg = nullptr;
    CMS_SignerInfo_get0_algs(si, nullptr, nullptr, &digestAlg, nullptr);
    if (!digestAlg || !digestAlg->algorithm || OBJ_obj2nid(digestAlg->algorithm) != NID_sha256)
        return QStringLiteral("Plugin CMS signature must use SHA-256");

    BioOwner contentBio{BIO_new_mem_buf(bytes.constData(), int(bytes.size()))};
    if (!contentBio.value) return QStringLiteral("Cannot allocate content BIO");
    if (CMS_verify(cmsInfo.value, nullptr, nullptr, contentBio.value, nullptr,
                   CMS_DETACHED | CMS_BINARY | CMS_NO_SIGNER_CERT_VERIFY) != 1)
        return openSslError("Plugin CMS cryptographic signature verification failed");

    STACK_OF(X509)* signerCerts = CMS_get0_signers(cmsInfo.value);
    const int signerCertCount = signerCerts ? sk_X509_num(signerCerts) : 0;
    X509* leaf = signerCertCount == 1 ? sk_X509_value(signerCerts, 0) : nullptr;
    if (signerCerts) sk_X509_free(signerCerts);
    if (!leaf)
        return QStringLiteral("Plugin CMS signature does not include its signer certificate");

    if (hasLeafPin && certificateLeafSha256(leaf) != leafPin.toLower())
        return QStringLiteral("Plugin signer does not match the trusted application certificate");
    if (hasSpkiPin && certificateSpkiSha256(leaf) != spkiPin.toLower())
        return QStringLiteral("Plugin signer public key does not match the trusted pin");
    if (certificateCommonName(leaf) != publisher)
        return QStringLiteral("Plugin signer publisher does not match the trusted publisher");
    if (!hasCodeSigningEku(leaf))
        return QStringLiteral("Plugin signer requires an explicit code-signing EKU");

    const ASN1_TIME* notBefore = X509_get0_notBefore(leaf);
    const ASN1_TIME* notAfter = X509_get0_notAfter(leaf);
    if (!notBefore || !notAfter
        || X509_cmp_current_time(notBefore) >= 0
        || X509_cmp_current_time(notAfter) <= 0)
        return QStringLiteral("Plugin signer certificate is not currently valid");

    STACK_OF(X509)* untrusted = CMS_get1_certs(cmsInfo.value);
    StoreCtxOwner ctx{X509_STORE_CTX_new()};
    if (!ctx.value || X509_STORE_CTX_init(ctx.value, store, leaf, untrusted) != 1) {
        if (untrusted) sk_X509_pop_free(untrusted, X509_free);
        return openSslError("Cannot initialize plugin signer certificate chain verification");
    }
    X509_VERIFY_PARAM* param = X509_STORE_CTX_get0_param(ctx.value);
    X509_VERIFY_PARAM_set_purpose(param, X509_PURPOSE_ANY);
    X509_VERIFY_PARAM_set_flags(param, X509_V_FLAG_PARTIAL_CHAIN);
    const int ok = X509_verify_cert(ctx.value);
    const int verifyErr = ok == 1 ? X509_V_OK : X509_STORE_CTX_get_error(ctx.value);
    if (untrusted) sk_X509_pop_free(untrusted, X509_free);
    if (ok != 1) {
        return QStringLiteral("Plugin signer certificate chain is not trusted (%1)")
            .arg(QString::fromLatin1(X509_verify_cert_error_string(verifyErr)));
    }
    return {};
}

ApplicationTrust buildOpenSslApplicationTrust() {
    ApplicationTrust result;
    result.publisher = QString::fromUtf8(JANUS_UPDATE_PUBLISHER).trimmed();
    if (result.publisher.isEmpty()) {
        result.error = QStringLiteral("Official plugin publisher is not configured");
        return result;
    }
    result.pin = QByteArray(JANUS_MARKET_TRUSTED_LEAF_SHA256).trimmed().toLower();
    result.spkiPin = QByteArray(JANUS_MARKET_TRUSTED_SPKI_SHA256).trimmed().toLower();
    const QByteArray rootPem = QByteArray(JANUS_MARKET_TRUSTED_ROOT_PEM).trimmed();
    if ((result.pin.size() != 64 && result.spkiPin.size() != 64) || rootPem.isEmpty()) {
        result.error = QStringLiteral("Official plugin signing trust pin is not configured for this build");
        return result;
    }
    result.rootsPem.append(rootPem);
    return result;
}
#endif

#ifdef Q_OS_WIN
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
#elif defined(JANUS_HAS_OPENSSL)
    static const ApplicationTrust trust = buildOpenSslApplicationTrust();
#else
    static const ApplicationTrust trust{QStringLiteral("Official plugin signature verification requires OpenSSL or Windows CryptoAPI"), {}, {}, {}};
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
#elif defined(JANUS_HAS_OPENSSL)
    StoreOwner store{X509_STORE_new()};
    if (!store.value) return QStringLiteral("Cannot allocate OpenSSL trust store");
    for (const QByteArray& pem : trust.rootsPem) {
        BioOwner bio{BIO_new_mem_buf(pem.constData(), int(pem.size()))};
        if (!bio.value) continue;
        while (X509* cert = PEM_read_bio_X509(bio.value, nullptr, nullptr, nullptr)) {
            X509Owner owned{cert};
            X509_STORE_add_cert(store.value, owned.value);
        }
    }
    return verifyCmsOpenSsl(bytes, cms, trust.publisher, trust.pin, trust.spkiPin, store.value);
#else
    Q_UNUSED(bytes);
    Q_UNUSED(cms);
    return QStringLiteral("Official plugin signature verification requires OpenSSL or Windows CryptoAPI");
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
#elif defined(JANUS_HAS_OPENSSL)
    if (policy.exclusiveRootsDer.isEmpty() || policy.exclusiveRootsDer.size() > 8)
        return QStringLiteral("Tests require explicit in-memory certificate roots");
    StoreOwner store{X509_STORE_new()};
    if (!store.value) return QStringLiteral("Cannot create test OpenSSL certificate store");
    for (const QByteArray& der : policy.exclusiveRootsDer) {
        if (der.isEmpty() || der.size() > 65536)
            return QStringLiteral("Invalid test certificate root");
        const unsigned char* p = reinterpret_cast<const unsigned char*>(der.constData());
        X509Owner root{d2i_X509(nullptr, &p, long(der.size()))};
        if (!root.value || X509_STORE_add_cert(store.value, root.value) != 1)
            return QStringLiteral("Invalid test certificate root");
    }
    return verifyCmsOpenSsl(bytes, cms, policy.publisher, policy.leafSha256, {}, store.value);
#else
    Q_UNUSED(bytes);
    Q_UNUSED(cms);
    Q_UNUSED(policy);
    return QStringLiteral("Official plugin signature verification requires OpenSSL or Windows CryptoAPI");
#endif
}

namespace {
class OfficialCmsSignatureVerifier final : public janus::spi::ISignatureVerifier {
public:
    bool verifyDetachedPackage(std::string_view packagePath,
                               std::string_view sigPath,
                               std::string& outSigner,
                               std::string& outError) const override {
        outSigner.clear();
        outError.clear();
        const QString pkgPath = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));
        const QString p7sPath = QString::fromUtf8(sigPath.data(), qsizetype(sigPath.size()));
        const QFileInfo pkgInfo(pkgPath), sigInfo(p7sPath);
        if (!pkgInfo.isFile() || pkgInfo.size() <= 0 || pkgInfo.size() > kMaxSignedBytes) {
            outError = "Invalid package file size";
            return false;
        }
        if (!sigInfo.isFile() || sigInfo.size() <= 0 || sigInfo.size() > kMaxSignatureBytes) {
            outError = "Invalid signature file size";
            return false;
        }
        QFile pkgFile(pkgPath), sigFile(p7sPath);
        if (!pkgFile.open(QIODevice::ReadOnly) || !sigFile.open(QIODevice::ReadOnly)) {
            outError = "Cannot open package or signature file";
            return false;
        }
        const QByteArray pkgBytes = pkgFile.read(kMaxSignedBytes + 1);
        const QByteArray sigBytes = sigFile.read(kMaxSignatureBytes + 1);
        const QString err = verifyOfficialMarketSignature(pkgBytes, sigBytes);
        if (!err.isEmpty()) {
            outError = err.toUtf8().toStdString();
            return false;
        }
        outSigner = officialTrust().publisher.toUtf8().toStdString();
        return true;
    }
};
} // namespace

std::unique_ptr<janus::spi::ISignatureVerifier> createOfficialSignatureVerifier() {
    return std::make_unique<OfficialCmsSignatureVerifier>();
}
} // namespace janus::plugin::market
