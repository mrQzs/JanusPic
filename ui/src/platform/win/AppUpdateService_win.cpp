#include "UiShellBackend.h"

#include <QDir>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QVersionNumber>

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

#include <vector>

namespace janus::ui::platform {
namespace {

class Win32AppUpdateService final : public janus::spi::IAppUpdateService {
public:
    bool supportsInAppSignatureVerification() const noexcept override { return true; }

    UpdateVerifyResult verifyPackageSignature(std::string_view packagePath,
                                              std::string_view expectedPublisher) override {
        UpdateVerifyResult res;
        const QString path = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));

        WINTRUST_FILE_INFO fileInfo{};
        fileInfo.cbStruct = sizeof(fileInfo);
        fileInfo.pcwszFilePath = reinterpret_cast<LPCWSTR>(path.utf16());

        WINTRUST_DATA trustData{};
        trustData.cbStruct = sizeof(trustData);
        trustData.dwUIChoice = WTD_UI_NONE;
        trustData.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
        trustData.dwUnionChoice = WTD_CHOICE_FILE;
        trustData.pFile = &fileInfo;
        trustData.dwStateAction = WTD_STATEACTION_VERIFY;
        trustData.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
        GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
        const LONG status = WinVerifyTrust(nullptr, &policy, &trustData);
        trustData.dwStateAction = WTD_STATEACTION_CLOSE;
        WinVerifyTrust(nullptr, &policy, &trustData);
        if (status != ERROR_SUCCESS) {
            res.status = UpdateVerifyResult::Status::TrustFailed;
            res.trustErrorCode = uint32_t(status);
            return res;
        }

        HCERTSTORE store = nullptr;
        HCRYPTMSG message = nullptr;
        DWORD encoding = 0, contentType = 0, formatType = 0;
        const bool queried = CryptQueryObject(
            CERT_QUERY_OBJECT_FILE,
            reinterpret_cast<const void*>(path.utf16()),
            CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED,
            CERT_QUERY_FORMAT_FLAG_BINARY, 0, &encoding, &contentType, &formatType,
            &store, &message, nullptr);
        QString publisher;
        if (queried && message && store) {
            DWORD bytes = 0;
            if (CryptMsgGetParam(message, CMSG_SIGNER_INFO_PARAM, 0, nullptr, &bytes)
                && bytes > 0) {
                std::vector<BYTE> storage(bytes);
                if (CryptMsgGetParam(message, CMSG_SIGNER_INFO_PARAM, 0,
                                     storage.data(), &bytes)) {
                    const auto* signer = reinterpret_cast<const CMSG_SIGNER_INFO*>(
                        storage.data());
                    CERT_INFO certInfo{};
                    certInfo.Issuer = signer->Issuer;
                    certInfo.SerialNumber = signer->SerialNumber;
                    PCCERT_CONTEXT cert = CertFindCertificateInStore(
                        store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0,
                        CERT_FIND_SUBJECT_CERT, &certInfo, nullptr);
                    if (cert) {
                        const DWORD chars = CertGetNameStringW(
                            cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr,
                            nullptr, 0);
                        if (chars > 1) {
                            std::vector<wchar_t> name(chars);
                            CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE,
                                               0, nullptr, name.data(), chars);
                            publisher = QString::fromWCharArray(name.data()).trimmed();
                        }
                        CertFreeCertificateContext(cert);
                    }
                }
            }
        }
        if (message) CryptMsgClose(message);
        if (store) CertCloseStore(store, 0);

        const QByteArray pubUtf8 = publisher.toUtf8();
        res.actualPublisher.assign(pubUtf8.constData(), size_t(pubUtf8.size()));
        const QString expected = QString::fromUtf8(expectedPublisher.data(),
                                                   qsizetype(expectedPublisher.size()));
        if (publisher.isEmpty() || publisher.compare(expected, Qt::CaseInsensitive) != 0) {
            res.status = UpdateVerifyResult::Status::PublisherMismatch;
            return res;
        }
        res.status = UpdateVerifyResult::Status::Ok;
        return res;
    }

    UpdateVerifyResult verifyPackageVersion(std::string_view packagePath,
                                            std::string_view expectedVersion) override {
        UpdateVerifyResult res;
        const QString path = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));
        const QString expectedStr = QString::fromUtf8(expectedVersion.data(),
                                                      qsizetype(expectedVersion.size()));

        DWORD ignored = 0;
        const DWORD bytes = GetFileVersionInfoSizeW(
            reinterpret_cast<LPCWSTR>(path.utf16()), &ignored);
        if (bytes == 0) {
            res.status = UpdateVerifyResult::Status::VersionReadFailed;
            return res;
        }
        std::vector<BYTE> versionData(bytes);
        if (!GetFileVersionInfoW(reinterpret_cast<LPCWSTR>(path.utf16()), 0,
                                 bytes, versionData.data())) {
            res.status = UpdateVerifyResult::Status::VersionReadFailed;
            return res;
        }
        VS_FIXEDFILEINFO* fixed = nullptr;
        UINT fixedBytes = 0;
        if (!VerQueryValueW(versionData.data(), L"\\",
                            reinterpret_cast<void**>(&fixed), &fixedBytes)
            || !fixed || fixedBytes < sizeof(VS_FIXEDFILEINFO)
            || fixed->dwSignature != VS_FFI_SIGNATURE) {
            res.status = UpdateVerifyResult::Status::VersionReadFailed;
            return res;
        }

        const QString actualText = QStringLiteral("%1.%2.%3.%4")
            .arg(HIWORD(fixed->dwFileVersionMS))
            .arg(LOWORD(fixed->dwFileVersionMS))
            .arg(HIWORD(fixed->dwFileVersionLS))
            .arg(LOWORD(fixed->dwFileVersionLS));
        const QByteArray verUtf8 = actualText.toUtf8();
        res.actualVersion.assign(verUtf8.constData(), size_t(verUtf8.size()));

        qsizetype expectedConsumed = 0;
        qsizetype actualConsumed = 0;
        const QVersionNumber expected =
            QVersionNumber::fromString(expectedStr, &expectedConsumed);
        const QVersionNumber actual =
            QVersionNumber::fromString(actualText, &actualConsumed);
        if (expected.isNull() || expectedConsumed != expectedStr.size()
            || actual.isNull() || actualConsumed != actualText.size()
            || QVersionNumber::compare(expected.normalized(), actual.normalized()) != 0) {
            res.status = UpdateVerifyResult::Status::VersionMismatch;
            return res;
        }
        res.status = UpdateVerifyResult::Status::Ok;
        return res;
    }

    bool launchInstaller(std::string_view packagePath,
                         const std::vector<std::string>& args) override {
        const QString path = QString::fromUtf8(packagePath.data(), qsizetype(packagePath.size()));
        QStringList qArgs;
        qArgs.reserve(qsizetype(args.size()));
        for (const std::string& a : args) {
            qArgs.push_back(QString::fromUtf8(a.data(), qsizetype(a.size())));
        }
        return QProcess::startDetached(QDir::toNativeSeparators(path), qArgs);
    }
};

}  // namespace

std::shared_ptr<janus::spi::IAppUpdateService> createDefaultAppUpdateService() {
    return std::make_shared<Win32AppUpdateService>();
}

}  // namespace janus::ui::platform
