#include <QCoreApplication>
#include "UpdateInstaller.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>
#include <QVersionNumber>
#include <QtConcurrent>
//
//
//
//
//
//
//
//
//
//
//
#include "janus/base/NetworkProxyPolicy.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"

#include <vector>

#ifndef JANUS_UPDATE_PUBLISHER
#define JANUS_UPDATE_PUBLISHER "JanusPic"
#endif

namespace janus::ui {

namespace {

struct VerificationResult {
    bool trusted = false;
    QString error;
};

QString versionFromInstallerName(const QString& path, QString* error) {
    if (!QFileInfo(path).isFile()) {
        if (error) *error = qtTrId("安装器文件不存在");
        return {};
    }
    static const QRegularExpression kInstallerName(
        QStringLiteral("^JanusPic-([0-9]+(?:\\.[0-9]+){1,3})-windows-x64-setup\\.exe$"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = kInstallerName.match(QFileInfo(path).fileName());
    if (!match.hasMatch()) {
        if (error) *error = qtTrId("安装器文件名缺少可信版本信息");
        return {};
    }
    return match.captured(1);
}

bool artifactBytesMatch(const QString& path, const UpdateArtifact& artifact,
                        QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() != artifact.size) {
        if (error) *error = qtTrId("安装器下载不完整");
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray chunk;
    chunk.resize(1 << 20);
    while (!file.atEnd()) {
        const qint64 read = file.read(chunk.data(), chunk.size());
        if (read <= 0) {
            if (error) *error = qtTrId("安装器下载不完整");
            return false;
        }
        hash.addData(QByteArrayView(chunk.constData(), read));
    }
    if (hash.result().toHex().toLower() != artifact.sha256Hex.toLower()) {
        if (error) *error = qtTrId("安装器 SHA-256 校验失败");
        return false;
    }
    return true;
}

bool startInstallerProcess(const QString& path) {
    const auto svc = janus::ui::platform::resolveShellService<janus::spi::IAppUpdateService>(
        &janus::ui::UiShellRegistry::appUpdateService, &janus::ui::UiShellRegistry::setAppUpdateService, &janus::ui::platform::createDefaultAppUpdateService);
    const QByteArray pathUtf8 = path.toUtf8();
    return svc && svc->launchInstaller(std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())), {"/SP-", "/CLOSEAPPLICATIONS"});
}
}  // namespace

UpdateInstaller::UpdateInstaller(QObject* parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)) {
    janus::base::applyNetworkProxy(*m_nam);
}

UpdateInstaller::~UpdateInstaller() {
    if (m_reply) m_reply->abort();
    resetTransfer(true);
}

QString UpdateInstaller::officialPublisher() {
    return QString::fromUtf8(JANUS_UPDATE_PUBLISHER).trimmed();
}

void UpdateInstaller::setSignatureVerifierForTest(SignatureVerifier verifier) {
    m_signatureVerifier = std::move(verifier);
}

void UpdateInstaller::download(const UpdateRelease& release) {
    if (isBusy()) {
        emit failed(qtTrId("已有更新正在下载"));
        return;
    }
    if (!release.installer.isUsable()
        || release.installer.size > UpdateChecker::kMaxArtifactBytes) {
        emit failed(qtTrId("更新清单中的安装器信息无效"));
        return;
    }
    const bool local = release.installer.url.isLocalFile();
    if ((!local && release.installer.url.scheme().compare(
                       QLatin1String("https"), Qt::CaseInsensitive) != 0)
        || (local && !m_allowLocalFiles)) {
        emit failed(qtTrId("安装器下载地址必须使用 HTTPS"));
        return;
    }

    static const QRegularExpression kSafeVersion(
        QStringLiteral("^[0-9]+(?:\\.[0-9]+){1,3}$"));
    if (!kSafeVersion.match(release.version).hasMatch()) {
        emit failed(qtTrId("更新版本号无效"));
        return;
    }

    const QString root = QDir(QStandardPaths::writableLocation(
                                  QStandardPaths::TempLocation))
                             .absoluteFilePath(
                                 QStringLiteral("JanusPic/updates/%1")
                                     .arg(release.version));
    if (!QDir().mkpath(root)) {
        emit failed(qtTrId("无法创建更新临时目录"));
        return;
    }
    m_targetPath = QDir(root).absoluteFilePath(
        QStringLiteral("JanusPic-%1-windows-x64-setup.exe")
            .arg(release.version));
    m_partialPath = m_targetPath + QLatin1Char('.')
                  + QUuid::createUuid().toString(QUuid::Id128)
                  + QStringLiteral(".part");
    m_file = std::make_unique<QFile>(m_partialPath);
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        failAndReset(qtTrId("无法创建安装器临时文件：%1")
                         .arg(m_file->errorString()));
        return;
    }

    m_release = release;
    m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    m_received = 0;
    m_cancelled = false;
    m_failureReason.clear();

    QNetworkRequest request(release.installer.url);
    request.setTransferTimeout(60000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("JanusPic/%1 updater")
                          .arg(QCoreApplication::applicationVersion()));
    janus::base::applyNetworkProxy(*m_nam);
    m_reply = m_nam->get(request);
    m_reply->setReadBufferSize(1 << 20);

    connect(m_reply, &QNetworkReply::downloadProgress, this,
            [this](qint64 received, qint64) {
        emit progress(received, m_release.installer.size);
    });
    connect(m_reply, &QNetworkReply::readyRead, this,
            [this] { consumeReplyData(); });
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        if (!m_reply) return;
        QNetworkReply* completed = m_reply;
        consumeReplyData(); // finished can carry a final unread chunk.
        const auto networkError = completed->error();
        const QString networkMessage = completed->errorString();
        completed->deleteLater();
        m_reply = nullptr;

        if (m_cancelled) {
            failAndReset(qtTrId("更新下载已取消"));
            return;
        }
        if (!m_failureReason.isEmpty()) {
            failAndReset(m_failureReason);
            return;
        }
        if (networkError != QNetworkReply::NoError) {
            failAndReset(networkMessage);
            return;
        }
        if (!m_file || !m_file->flush() || m_received != m_release.installer.size) {
            failAndReset(qtTrId("安装器下载不完整"));
            return;
        }
        m_file->close();
        if (!m_hash
            || m_hash->result().toHex().toLower()
                    != m_release.installer.sha256Hex.toLower()) {
            failAndReset(qtTrId("安装器 SHA-256 校验失败"));
            return;
        }

        m_file.reset();
        m_hash.reset();
        const QString partialPath = m_partialPath;
        const QString expectedVersion = m_release.version;
        const SignatureVerifier verifier = m_signatureVerifier;
        auto* watcher = new QFutureWatcher<VerificationResult>(this);
        m_verificationWatcher = watcher;
        connect(watcher, &QFutureWatcher<VerificationResult>::finished, this,
                [this, watcher] {
            VerificationResult result;
            try {
                result = watcher->future().takeResult();
            } catch (...) {
                result.error = qtTrId("安装器签名校验异常");
            }
            if (m_verificationWatcher == watcher)
                m_verificationWatcher = nullptr;
            watcher->deleteLater();
            if (m_cancelled) {
                failAndReset(qtTrId("更新下载已取消"));
                return;
            }
            if (!result.trusted) {
                failAndReset(result.error.isEmpty()
                                 ? qtTrId("安装器数字签名无效")
                                 : result.error);
                return;
            }
            QFile::remove(m_targetPath);
            if (!QFile::rename(m_partialPath, m_targetPath)) {
                failAndReset(qtTrId("无法完成安装器下载"));
                return;
            }
            m_partialPath.clear();
            emit progress(m_received, m_release.installer.size);
            emit ready(m_targetPath);
        });
        watcher->setFuture(QtConcurrent::run(
            [partialPath, expectedVersion, verifier] {
                janus::base::HeavyWorkPermit permit;
                VerificationResult result;
                try {
                    result.trusted = verifier
                        ? verifier(partialPath, &result.error)
                        : UpdateInstaller::verifyInstallerIdentity(
                              partialPath, expectedVersion, &result.error);
                } catch (...) {
                    result.error = qtTrId("安装器签名校验异常");
                }
                return result;
            }));
    });
}

void UpdateInstaller::launchInstallerAsync(const QString& path) {
    if (isBusy()) {
        emit failed(qtTrId("已有更新正在处理"));
        return;
    }
    if (path != m_targetPath || !m_release.installer.isUsable()) {
        emit failed(qtTrId("安装器文件不存在"));
        return;
    }
    QString nameError;
    const QString nameVersion = versionFromInstallerName(path, &nameError);
    if (nameVersion.isEmpty() || nameVersion != m_release.version) {
        emit failed(nameError.isEmpty()
                        ? qtTrId("安装器版本不匹配")
                        : nameError);
        return;
    }

    m_cancelled = false;
    const UpdateRelease release = m_release;
    const SignatureVerifier verifier = m_signatureVerifier;
    auto* watcher = new QFutureWatcher<VerificationResult>(this);
    m_verificationWatcher = watcher;
    connect(watcher, &QFutureWatcher<VerificationResult>::finished, this,
            [this, watcher, path] {
        VerificationResult result;
        try {
            result = watcher->future().takeResult();
        } catch (...) {
            result.error = qtTrId("安装器签名校验异常");
        }
        if (m_verificationWatcher == watcher)
            m_verificationWatcher = nullptr;
        watcher->deleteLater();
        if (m_cancelled) {
            QFile::remove(path);
            m_targetPath.clear();
            failAndReset(qtTrId("更新下载已取消"));
            return;
        }
        if (!result.trusted) {
            QFile::remove(path);
            m_targetPath.clear();
            failAndReset(result.error.isEmpty()
                             ? qtTrId("安装器数字签名无效")
                             : result.error);
            return;
        }

        bool started = false;
        try {
            started = m_processLauncher
                ? m_processLauncher(path) : startInstallerProcess(path);
        } catch (...) {
            started = false;
        }
        if (!started) {
            failAndReset(qtTrId("无法启动安装器"));
            return;
        }
        m_targetPath.clear();
        emit launched();
    });
    watcher->setFuture(QtConcurrent::run([path, release, verifier] {
        janus::base::HeavyWorkPermit permit;
        VerificationResult result;
        try {
            if (!artifactBytesMatch(path, release.installer, &result.error))
                return result;
            result.trusted = verifier
                ? verifier(path, &result.error)
                : UpdateInstaller::verifyInstallerIdentity(
                      path, release.version, &result.error);
        } catch (...) {
            result.error = qtTrId("安装器签名校验异常");
        }
        return result;
    }));
}

void UpdateInstaller::consumeReplyData() {
    if (!m_reply || !m_file || !m_hash || !m_failureReason.isEmpty()) return;
    const QByteArray chunk = m_reply->readAll();
    if (chunk.isEmpty()) return;
    if (chunk.size() > m_release.installer.size - m_received
        || chunk.size() > UpdateChecker::kMaxArtifactBytes - m_received) {
        m_failureReason = qtTrId("安装器大小超过清单声明");
        m_reply->abort();
        return;
    }
    if (m_file->write(chunk) != chunk.size()) {
        m_failureReason = qtTrId("写入安装器失败：%1")
                              .arg(m_file->errorString());
        m_reply->abort();
        return;
    }
    m_hash->addData(chunk);
    m_received += chunk.size();
}

void UpdateInstaller::cancel() {
    if (!isBusy()) return;
    m_cancelled = true;
    if (m_reply) m_reply->abort();
}

void UpdateInstaller::failAndReset(const QString& error) {
    resetTransfer(true);
    emit failed(error);
}

void UpdateInstaller::resetTransfer(bool removePartial) {
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    if (m_verificationWatcher) {
        m_verificationWatcher->disconnect(this);
        m_verificationWatcher->deleteLater();
        m_verificationWatcher = nullptr;
    }
    if (m_file) m_file->close();
    m_file.reset();
    m_hash.reset();
    if (removePartial && !m_partialPath.isEmpty()) QFile::remove(m_partialPath);
    m_partialPath.clear();
    m_failureReason.clear();
    m_received = 0;
    m_cancelled = false;
}

bool UpdateInstaller::launchInstaller(const QString& path, QString* error) {
    const QString expectedVersion = versionFromInstallerName(path, error);
    if (expectedVersion.isEmpty()) return false;
    // Revalidate signer and signed version resource immediately before
    // execution. This both narrows the temporary-file replacement window and
    // prevents a valid, older JanusPic installer being substituted for a
    // forged manifest version.
    QString trustError;
    if (!verifyInstallerIdentity(path, expectedVersion, &trustError)) {
        if (error) *error = trustError;
        return false;
    }
    const bool ok = startInstallerProcess(path);
    if (!ok && error) *error = qtTrId("无法启动安装器");
    return ok;
}

bool UpdateInstaller::verifyInstallerIdentity(const QString& path,
                                               const QString& expectedVersion,
                                               QString* error) {
    if (!verifyAuthenticode(path, error)) return false;
    const auto svc = platform::resolveShellService<janus::spi::IAppUpdateService>(
        &UiShellRegistry::appUpdateService, &UiShellRegistry::setAppUpdateService, &platform::createDefaultAppUpdateService);
    const QByteArray pathUtf8 = path.toUtf8();
    const QByteArray verUtf8 = expectedVersion.toUtf8();
    const auto res = svc ? svc->verifyPackageVersion(std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())), std::string_view(verUtf8.constData(), size_t(verUtf8.size())))
                         : janus::spi::IAppUpdateService::UpdateVerifyResult{};
    if (!svc || !svc->supportsInAppSignatureVerification()) return false;
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::VersionReadFailed) {
        if (error) *error = qtTrId("无法读取安装器版本信息");
        //
        //
        //
        //
        //
        if (false) *error = qtTrId("无法读取安装器版本信息");
        //
        //
        //
        //
        //
        //
        //
        //
        if (false) *error = qtTrId("无法读取安装器版本信息");
        return false;
    }
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::VersionMismatch) {
        const QString actualText = QString::fromUtf8(res.actualVersion.data(), qsizetype(res.actualVersion.size()));
        if (error)
            *error = qtTrId("安装器版本不匹配：应为“%1”，实际为“%2”")
                         .arg(expectedVersion, actualText);
        return false;
    }
    return res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::Ok;
}

bool UpdateInstaller::verifyAuthenticode(const QString& path, QString* error) {
    const auto svc = platform::resolveShellService<janus::spi::IAppUpdateService>(
        &UiShellRegistry::appUpdateService, &UiShellRegistry::setAppUpdateService, &platform::createDefaultAppUpdateService);
    if (!svc || !svc->supportsInAppSignatureVerification()) {
        if (error) *error = qtTrId("当前平台不支持 Authenticode 校验");
        return false;
    }
    const QByteArray pathUtf8 = path.toUtf8();
    const QString expected = officialPublisher();
    const QByteArray pubUtf8 = expected.toUtf8();
    const auto res = svc->verifyPackageSignature(
        std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())),
        std::string_view(pubUtf8.constData(), size_t(pubUtf8.size())));
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::TrustFailed) {
        if (error)
            *error = qtTrId("安装器 Authenticode 校验失败（错误 0x%1）")
                         .arg(quint32(res.trustErrorCode), 8, 16, QLatin1Char('0'));
        return false;
    }
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::PublisherMismatch) {
        const QString publisher =
            QString::fromUtf8(res.actualPublisher.data(), qsizetype(res.actualPublisher.size()));
        if (error)
            *error = qtTrId("安装器发布者不匹配：应为“%1”，实际为“%2”")
                         .arg(expected, publisher.isEmpty()
                                            ? qtTrId("未知") : publisher);
        return false;
    }
    return res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::Ok;
}

}  // namespace janus::ui
