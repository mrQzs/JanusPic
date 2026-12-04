#include "MarketSignature.h"

#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace janus::plugin::market;

namespace {

QString findOpenSslExecutable() {
    const QString envBin = qEnvironmentVariable("JANUS_OPENSSL_BIN");
    if (!envBin.isEmpty() && QFileInfo::exists(envBin)) return envBin;
    const QString home = QDir::homePath();
    const QStringList candidates = {
        home + QStringLiteral("/janus-deps/bin/openssl"),
        home + QStringLiteral("/homebrew/opt/openssl@3/bin/openssl"),
        QStringLiteral("/opt/homebrew/opt/openssl@3/bin/openssl"),
        QStringLiteral("/usr/local/opt/openssl@3/bin/openssl"),
    };
    for (const QString& cand : candidates) {
        if (QFileInfo::exists(cand)) return cand;
    }
    return QStandardPaths::findExecutable(QStringLiteral("openssl"));
}

bool runOpenSsl(const QString& bin, const QStringList& args, QString* diag = nullptr) {
    QProcess proc;
    proc.start(bin, args);
    if (!proc.waitForFinished(30000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (diag) {
            *diag = QString::fromUtf8(proc.readAllStandardError() + proc.readAllStandardOutput());
        }
        return false;
    }
    return true;
}

bool writeTextFile(const QString& path, const QByteArray& data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(data) == data.size();
}

QByteArray readBytes(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}

}  // namespace

class MarketSignaturePosixTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
#ifdef Q_OS_WIN
        QSKIP("MarketSignaturePosix exercises the non-Windows OpenSSL CMS verifier.");
#else
        m_openssl = findOpenSslExecutable();
        if (m_openssl.isEmpty())
            QSKIP("OpenSSL CLI not available to generate ephemeral CMS test fixtures");
        QVERIFY(m_temp.isValid());
        const QDir dir(m_temp.path());
        QVERIFY(dir.mkpath(QStringLiteral("_ca/newcerts")));
        QVERIFY(writeTextFile(dir.filePath(QStringLiteral("_ca/index.txt")), ""));
        QVERIFY(writeTextFile(dir.filePath(QStringLiteral("_ca/serial")), "1000\n"));

        const QByteArray caCnf =
            "[ req ]\n"
            "default_bits = 2048\n"
            "prompt = no\n"
            "default_md = sha256\n"
            "distinguished_name = ca_dn\n"
            "x509_extensions = v3_ca\n"
            "[ ca_dn ]\n"
            "CN = JanusPic Posix Test Root\n"
            "[ v3_ca ]\n"
            "basicConstraints = critical, CA:TRUE\n"
            "keyUsage = critical, keyCertSign, cRLSign\n"
            "subjectKeyIdentifier = hash\n";
        QVERIFY(writeTextFile(dir.filePath(QStringLiteral("ca.cnf")), caCnf));

        QString diag;
        QVERIFY2(runOpenSsl(m_openssl, {
            QStringLiteral("req"), QStringLiteral("-x509"),
            QStringLiteral("-newkey"), QStringLiteral("rsa:2048"), QStringLiteral("-nodes"),
            QStringLiteral("-keyout"), dir.filePath(QStringLiteral("ca_key.pem")),
            QStringLiteral("-out"), dir.filePath(QStringLiteral("ca_cert.pem")),
            QStringLiteral("-days"), QStringLiteral("30"),
            QStringLiteral("-config"), dir.filePath(QStringLiteral("ca.cnf"))
        }, &diag), qPrintable(diag));
        QVERIFY2(runOpenSsl(m_openssl, {
            QStringLiteral("x509"), QStringLiteral("-in"), dir.filePath(QStringLiteral("ca_cert.pem")),
            QStringLiteral("-outform"), QStringLiteral("DER"),
            QStringLiteral("-out"), dir.filePath(QStringLiteral("ca_cert.der"))
        }, &diag), qPrintable(diag));

        QVERIFY2(runOpenSsl(m_openssl, {
            QStringLiteral("req"), QStringLiteral("-x509"),
            QStringLiteral("-newkey"), QStringLiteral("rsa:2048"), QStringLiteral("-nodes"),
            QStringLiteral("-keyout"), dir.filePath(QStringLiteral("other_key.pem")),
            QStringLiteral("-out"), dir.filePath(QStringLiteral("other_cert.pem")),
            QStringLiteral("-days"), QStringLiteral("30"),
            QStringLiteral("-config"), dir.filePath(QStringLiteral("ca.cnf"))
        }, &diag), qPrintable(diag));
        QVERIFY2(runOpenSsl(m_openssl, {
            QStringLiteral("x509"), QStringLiteral("-in"), dir.filePath(QStringLiteral("other_cert.pem")),
            QStringLiteral("-outform"), QStringLiteral("DER"),
            QStringLiteral("-out"), dir.filePath(QStringLiteral("other_cert.der"))
        }, &diag), qPrintable(diag));

        auto mintSigner = [&](const QString& name, bool expired, bool includeEku) {
            const QByteArray cnf = QStringLiteral(
                "[ ca ]\n"
                "default_ca = CA_default\n"
                "[ CA_default ]\n"
                "dir = %1/_ca\n"
                "certs = $dir\n"
                "new_certs_dir = $dir/newcerts\n"
                "database = $dir/index.txt\n"
                "serial = $dir/serial\n"
                "private_key = %1/ca_key.pem\n"
                "certificate = %1/ca_cert.pem\n"
                "default_md = sha256\n"
                "default_days = 30\n"
                "policy = policy_loose\n"
                "unique_subject = no\n"
                "copy_extensions = none\n"
                "[ policy_loose ]\n"
                "commonName = supplied\n"
                "[ req ]\n"
                "default_bits = 2048\n"
                "prompt = no\n"
                "default_md = sha256\n"
                "distinguished_name = req_dn\n"
                "[ req_dn ]\n"
                "CN = JanusPic Market Fixture\n"
                "[ v3_signer ]\n"
                "basicConstraints = critical, CA:FALSE\n"
                "keyUsage = critical, digitalSignature\n"
                "subjectKeyIdentifier = hash\n"
                "authorityKeyIdentifier = keyid:always,issuer\n%2")
                .arg(dir.absolutePath(),
                     includeEku ? QStringLiteral("extendedKeyUsage = codeSigning\n") : QString())
                .toUtf8();
            const QString cnfPath = dir.filePath(name + QStringLiteral(".cnf"));
            QVERIFY(writeTextFile(cnfPath, cnf));
            QVERIFY2(runOpenSsl(m_openssl, {
                QStringLiteral("req"), QStringLiteral("-new"),
                QStringLiteral("-newkey"), QStringLiteral("rsa:2048"), QStringLiteral("-nodes"),
                QStringLiteral("-keyout"), dir.filePath(name + QStringLiteral("_key.pem")),
                QStringLiteral("-out"), dir.filePath(name + QStringLiteral(".csr")),
                QStringLiteral("-config"), cnfPath
            }, &diag), qPrintable(diag));
            QStringList caArgs = {
                QStringLiteral("ca"), QStringLiteral("-batch"),
                QStringLiteral("-config"), cnfPath,
                QStringLiteral("-extensions"), QStringLiteral("v3_signer"),
                QStringLiteral("-in"), dir.filePath(name + QStringLiteral(".csr")),
                QStringLiteral("-out"), dir.filePath(name + QStringLiteral(".pem"))
            };
            if (expired) {
                caArgs << QStringLiteral("-startdate") << QStringLiteral("20200101000000Z")
                       << QStringLiteral("-enddate") << QStringLiteral("20200102000000Z");
            }
            QVERIFY2(runOpenSsl(m_openssl, caArgs, &diag), qPrintable(diag));
            QVERIFY2(runOpenSsl(m_openssl, {
                QStringLiteral("x509"), QStringLiteral("-in"), dir.filePath(name + QStringLiteral(".pem")),
                QStringLiteral("-outform"), QStringLiteral("DER"),
                QStringLiteral("-out"), dir.filePath(name + QStringLiteral(".der"))
            }, &diag), qPrintable(diag));
        };

        mintSigner(QStringLiteral("valid"), false, true);
        mintSigner(QStringLiteral("valid2"), false, true);
        mintSigner(QStringLiteral("expired"), true, true);
        mintSigner(QStringLiteral("no-eku"), false, false);

        m_content = QByteArray("{\"schema\":1,\"plugin\":\"posix-cms-test\"}\n");
        const QString contentPath = dir.filePath(QStringLiteral("content.json"));
        QVERIFY(writeTextFile(contentPath, m_content));

        auto signCms = [&](const QString& signerName, const QString& outName, const QString& md) {
            QVERIFY2(runOpenSsl(m_openssl, {
                QStringLiteral("cms"), QStringLiteral("-sign"), QStringLiteral("-binary"),
                QStringLiteral("-in"), contentPath,
                QStringLiteral("-signer"), dir.filePath(signerName + QStringLiteral(".pem")),
                QStringLiteral("-inkey"), dir.filePath(signerName + QStringLiteral("_key.pem")),
                QStringLiteral("-certfile"), dir.filePath(QStringLiteral("ca_cert.pem")),
                QStringLiteral("-outform"), QStringLiteral("DER"),
                QStringLiteral("-md"), md,
                QStringLiteral("-out"), dir.filePath(outName + QStringLiteral(".p7s"))
            }, &diag), qPrintable(diag));
        };

        signCms(QStringLiteral("valid"), QStringLiteral("valid"), QStringLiteral("sha256"));
        signCms(QStringLiteral("expired"), QStringLiteral("expired"), QStringLiteral("sha256"));
        signCms(QStringLiteral("no-eku"), QStringLiteral("no-eku"), QStringLiteral("sha256"));
        signCms(QStringLiteral("valid"), QStringLiteral("sha1"), QStringLiteral("sha1"));

        // Multi-signer CMS via -signer ... -signer ...
        QVERIFY2(runOpenSsl(m_openssl, {
            QStringLiteral("cms"), QStringLiteral("-sign"), QStringLiteral("-binary"),
            QStringLiteral("-in"), contentPath,
            QStringLiteral("-signer"), dir.filePath(QStringLiteral("valid.pem")),
            QStringLiteral("-inkey"), dir.filePath(QStringLiteral("valid_key.pem")),
            QStringLiteral("-signer"), dir.filePath(QStringLiteral("valid2.pem")),
            QStringLiteral("-inkey"), dir.filePath(QStringLiteral("valid2_key.pem")),
            QStringLiteral("-outform"), QStringLiteral("DER"),
            QStringLiteral("-md"), QStringLiteral("sha256"),
            QStringLiteral("-out"), dir.filePath(QStringLiteral("multiple.p7s"))
        }, &diag), qPrintable(diag));
#endif
    }

    void verifiesValidSignatureWithExclusiveRoot() {
        const QString err = verifyMarketSignatureForTest(m_content, sig(QStringLiteral("valid")), policy());
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void rejectsTamperedContent() {
        QByteArray bad = m_content;
        bad[bad.size() / 2] ^= 0x01;
        const QString err = verifyMarketSignatureForTest(bad, sig(QStringLiteral("valid")), policy());
        QVERIFY2(err.contains(QStringLiteral("cryptographic")), qPrintable(err));
    }

    void rejectsTamperedSignature() {
        QByteArray bad = sig(QStringLiteral("valid"));
        bad[bad.size() - 1] ^= 0x01;
        QVERIFY(!verifyMarketSignatureForTest(m_content, bad, policy()).isEmpty());
    }

    void rejectsWrongLeafPinAndPublisher() {
        auto wrongPin = policy();
        wrongPin.leafSha256 = QByteArray(64, '0');
        QVERIFY2(verifyMarketSignatureForTest(m_content, sig(QStringLiteral("valid")), wrongPin)
                     .contains(QStringLiteral("trusted application certificate")),
                 "wrong pin must be rejected");

        auto wrongPub = policy();
        wrongPub.publisher = QStringLiteral("Untrusted Publisher");
        QVERIFY2(verifyMarketSignatureForTest(m_content, sig(QStringLiteral("valid")), wrongPub)
                     .contains(QStringLiteral("publisher")),
                 "wrong publisher must be rejected");
    }

    void rejectsExpiredMissingEkuMultiSignerAndSha1() {
        QVERIFY2(verifyMarketSignatureForTest(m_content, sig(QStringLiteral("expired")),
                                              policy(QStringLiteral("expired")))
                     .contains(QStringLiteral("not currently valid")),
                 "expired signer must be rejected");
        QVERIFY2(verifyMarketSignatureForTest(m_content, sig(QStringLiteral("no-eku")),
                                              policy(QStringLiteral("no-eku")))
                     .contains(QStringLiteral("code-signing EKU")),
                 "missing EKU must be rejected");
        QVERIFY2(verifyMarketSignatureForTest(m_content, sig(QStringLiteral("multiple")), policy())
                     .contains(QStringLiteral("exactly one signer")),
                 "multiple signers must be rejected");
        QVERIFY2(verifyMarketSignatureForTest(m_content, sig(QStringLiteral("sha1")), policy())
                     .contains(QStringLiteral("SHA-256")),
                 "SHA-1 digest must be rejected");
    }

    void rejectsUntrustedRootAndInvalidSizes() {
        auto untrusted = policy();
        untrusted.exclusiveRootsDer = {readBytes(QDir(m_temp.path()).filePath(QStringLiteral("other_cert.der")))};
        const QString rootErr = verifyMarketSignatureForTest(m_content, sig(QStringLiteral("valid")), untrusted);
        QVERIFY2(rootErr.contains(QStringLiteral("chain")), qPrintable(rootErr));

        const QByteArray validSig = sig(QStringLiteral("valid"));
        QVERIFY(!verifyMarketSignatureForTest({}, validSig, policy()).isEmpty());
        QVERIFY(!verifyMarketSignatureForTest(m_content, {}, policy()).isEmpty());
        QVERIFY(!verifyMarketSignatureForTest(m_content, QByteArray(1024 * 1024 + 1, 'x'), policy()).isEmpty());
    }

    void officialVerifierDoesNotTrustFixtureCertificate() {
        const QString err = verifyOfficialMarketSignature(m_content, sig(QStringLiteral("valid")));
        QVERIFY(!err.isEmpty());

        auto spi = createOfficialSignatureVerifier();
        QVERIFY(spi != nullptr);
        std::string signer, spiErr;
        const bool ok = spi->verifyDetachedPackage(
            QDir(m_temp.path()).filePath(QStringLiteral("content.json")).toUtf8().toStdString(),
            QDir(m_temp.path()).filePath(QStringLiteral("valid.p7s")).toUtf8().toStdString(),
            signer, spiErr);
        QVERIFY(!ok);
        QVERIFY(!spiErr.empty());
    }

private:
    QByteArray sig(const QString& name) const {
        return readBytes(QDir(m_temp.path()).filePath(name + QStringLiteral(".p7s")));
    }

    MarketSignatureTestPolicy policy(const QString& signerName = QStringLiteral("valid")) const {
        const QDir dir(m_temp.path());
        const QByteArray leafDer = readBytes(dir.filePath(signerName + QStringLiteral(".der")));
        const QByteArray caDer = readBytes(dir.filePath(QStringLiteral("ca_cert.der")));
        return {QStringLiteral("JanusPic Market Fixture"),
                QCryptographicHash::hash(leafDer, QCryptographicHash::Sha256).toHex(),
                {caDer}};
    }

    QTemporaryDir m_temp;
    QString m_openssl;
    QByteArray m_content;
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(MarketSignaturePosix, MarketSignaturePosixTest)
#include "MarketSignaturePosixTest.moc"
