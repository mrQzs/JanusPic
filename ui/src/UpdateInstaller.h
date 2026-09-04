#pragma once

#include "UpdateChecker.h"
#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <utility>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
class QCryptographicHash;
class QFutureWatcherBase;

namespace janus::ui {

// Streams an advertised installer to a private temporary directory, verifies
// its exact length and SHA-256, then requires a valid Windows Authenticode
// chain whose signer matches the publisher pinned into this build.
class UpdateInstaller final : public QObject {
    Q_OBJECT
public:
    using SignatureVerifier =
        std::function<bool(const QString& path, QString* error)>;
    using ProcessLauncher = std::function<bool(const QString& path)>;

    explicit UpdateInstaller(QObject* parent = nullptr);
    ~UpdateInstaller() override;

    void download(const UpdateRelease& release);
    // Revalidates the downloaded file on a worker (including a second hash and
    // Authenticode check), then starts it from the GUI thread.
    void launchInstallerAsync(const QString& path);
    void cancel();
    bool isBusy() const {
        return m_reply != nullptr || m_verificationWatcher != nullptr;
    }

    static QString officialPublisher();
    static bool verifyAuthenticode(const QString& path, QString* error = nullptr);
    static bool verifyInstallerIdentity(const QString& path,
                                        const QString& expectedVersion,
                                        QString* error = nullptr);
    static bool launchInstaller(const QString& path, QString* error = nullptr);

    void setSignatureVerifierForTest(SignatureVerifier verifier);
    void setProcessLauncherForTest(ProcessLauncher launcher) {
        m_processLauncher = std::move(launcher);
    }
    void setAllowLocalFilesForTest(bool allow) { m_allowLocalFiles = allow; }

signals:
    void progress(qint64 received, qint64 total);
    void ready(const QString& installerPath);
    void launched();
    void failed(const QString& error);

private:
    void failAndReset(const QString& error);
    void resetTransfer(bool removePartial);
    void consumeReplyData();

    QNetworkAccessManager* m_nam = nullptr;
    QNetworkReply* m_reply = nullptr;
    QFutureWatcherBase* m_verificationWatcher = nullptr;
    std::unique_ptr<QFile> m_file;
    std::unique_ptr<QCryptographicHash> m_hash;
    UpdateRelease m_release;
    QString m_partialPath;
    QString m_targetPath;
    QString m_failureReason;
    qint64 m_received = 0;
    bool m_cancelled = false;
    bool m_allowLocalFiles = false;
    SignatureVerifier m_signatureVerifier;
    ProcessLauncher m_processLauncher;
};

}  // namespace janus::ui
