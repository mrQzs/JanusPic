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

struct StagedSeamlessUpdate {
    enum class Kind { None, SilentInstaller, PortableDirectorySwap };

    Kind kind = Kind::None;
    QString version;
    QString payloadPath;        // Verified setup.exe OR extracted staged_portable directory
    QString targetAppDir;       // Target installation / portable root directory
    QByteArray expectedSha256;  // Installer SHA-256 OR staged JanusPic.exe SHA-256
    qint64 expectedSize = 0;    // Installer byte size OR staged JanusPic.exe byte size
    bool relaunchAfter = false;

    bool isValid() const noexcept {
        return kind != Kind::None && !payloadPath.isEmpty() && !targetAppDir.isEmpty();
    }
};

// Streams an advertised installer or portable archive to a private temporary
// directory, verifies exact length, SHA-256, and Authenticode / PE version
// identity off the GUI thread, and supports zero-wizard silent upgrade for
// both installed and portable deployments.
class UpdateInstaller final : public QObject {
    Q_OBJECT
public:
    using SignatureVerifier =
        std::function<bool(const QString& path, QString* error)>;
    using ProcessLauncher = std::function<bool(const QString& path)>;
    using PortableSwapLauncher =
        std::function<bool(const StagedSeamlessUpdate& plan, qint64 waitPid)>;

    explicit UpdateInstaller(QObject* parent = nullptr);
    ~UpdateInstaller() override;

    void download(const UpdateRelease& release);
    // Downloads and stages the optimal silent-upgrade artifact for appDir
    // (portable .zip directory swap for portable builds; silent setup.exe for installed builds).
    void stageForAppDirectory(const UpdateRelease& release, const QString& appDir);

    // Revalidates the downloaded artifact on a worker (second hash + identity check),
    // then starts silent zero-wizard installation or portable directory swap.
    void launchInstallerAsync(const QString& path,
                              bool relaunchAfter = true,
                              const QString& targetAppDir = {});
    void cancel();
    bool isBusy() const {
        return m_reply != nullptr || m_verificationWatcher != nullptr;
    }

    const StagedSeamlessUpdate& stagedPlan() const noexcept { return m_stagedPlan; }

    static bool isInstalledDeployment(const QString& appDir);
    static bool isTargetDirectoryWritable(const QString& appDir);
    static bool hasUsableSeamlessArtifact(const UpdateRelease& release,
                                          const QString& appDir);
    static QStringList buildSilentInstallerArguments(const QString& targetAppDir = {},
                                                     bool relaunchAfter = false);

    static QString officialPublisher();
    static bool verifyAuthenticode(const QString& path, QString* error = nullptr);
    static bool verifyInstallerIdentity(const QString& path,
                                        const QString& expectedVersion,
                                        QString* error = nullptr);
    static bool verifyPortableExecutableVersion(const QString& exePath,
                                                const QString& expectedVersion,
                                                QString* error = nullptr);
    static bool launchInstaller(const QString& path,
                                QString* error = nullptr,
                                bool relaunchAfter = false,
                                const QString& targetAppDir = {});

    // Executes an armed exit-time seamless update plan (silent installer or
    // detached atomic portable swap waiting on waitPid).
    static bool executeSeamlessExitPlan(
        const StagedSeamlessUpdate& plan,
        qint64 waitPid,
        QString* error = nullptr,
        const SignatureVerifier& signatureVerifierOverride = {},
        const PortableSwapLauncher& swapLauncherOverride = {});

    // Runs the real transactional portable directory swap script synchronously
    // (waitPid = 0) for offline verification and unit testing.
    static bool applyPortableDirectorySwapSync(const QString& stagedDir,
                                               const QString& targetAppDir,
                                               QString* error = nullptr);

    void setSignatureVerifierForTest(SignatureVerifier verifier);
    void setPortableVerifierForTest(SignatureVerifier verifier) {
        m_portableVerifier = std::move(verifier);
    }
    void setProcessLauncherForTest(ProcessLauncher launcher) {
        m_processLauncher = std::move(launcher);
    }
    void setPortableSwapLauncherForTest(PortableSwapLauncher launcher) {
        m_portableSwapLauncher = std::move(launcher);
    }
    void setAllowLocalFilesForTest(bool allow) { m_allowLocalFiles = allow; }

signals:
    void progress(qint64 received, qint64 total);
    void ready(const QString& installerPath);
    void stagedReady(const janus::ui::StagedSeamlessUpdate& plan);
    void launched();
    void failed(const QString& error);

private:
    void startArtifactDownload(const UpdateRelease& release,
                               bool usePortableZip,
                               const QString& targetAppDir);
    void failAndReset(const QString& error);
    void resetTransfer(bool removePartial);
    void consumeReplyData();

    QNetworkAccessManager* m_nam = nullptr;
    QNetworkReply* m_reply = nullptr;
    QFutureWatcherBase* m_verificationWatcher = nullptr;
    std::unique_ptr<QFile> m_file;
    std::unique_ptr<QCryptographicHash> m_hash;
    UpdateRelease m_release;
    UpdateArtifact m_activeArtifact;
    bool m_downloadingPortableZip = false;
    QString m_targetAppDir;
    StagedSeamlessUpdate m_stagedPlan;
    QString m_partialPath;
    QString m_targetPath;
    QString m_failureReason;
    qint64 m_received = 0;
    bool m_cancelled = false;
    bool m_allowLocalFiles = false;
    SignatureVerifier m_signatureVerifier;
    SignatureVerifier m_portableVerifier;
    ProcessLauncher m_processLauncher;
    PortableSwapLauncher m_portableSwapLauncher;
};

}  // namespace janus::ui

Q_DECLARE_METATYPE(janus::ui::StagedSeamlessUpdate)
