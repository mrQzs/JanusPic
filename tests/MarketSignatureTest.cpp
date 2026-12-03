#include "MarketSignature.h"
#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace janus::plugin::market;

class MarketSignatureTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void verifiesActualCryptoAndExclusiveRootChain();
    void rejectsTamperedContent();
    void rejectsTamperedSignature();
    void rejectsWrongPin();
    void rejectsWrongPublisher();
    void rejectsExpiredSigner();
    void rejectsMissingCodeSigningEku();
    void rejectsMultipleSigners();
    void rejectsSha1Digest();
    void rejectsUntrustedRoot();
    void rejectsInvalidSizes();
    void productionDoesNotTrustFixtureCertificate();

private:
    QByteArray read(const QString& name) const {
        QFile file(QDir(m_temp.path()).filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    }
    MarketSignatureTestPolicy policy(const QString& certificate = QStringLiteral("valid")) const {
        const QByteArray der = read(certificate + QStringLiteral(".cer"));
        return {QStringLiteral("JanusPic Market Fixture"),
                QCryptographicHash::hash(der, QCryptographicHash::Sha256).toHex(), {der}};
    }
    QString verify(const QString& signature, const MarketSignatureTestPolicy& trust) const {
        return verifyMarketSignatureForTest(m_content, read(signature + QStringLiteral(".p7s")), trust);
    }
    QTemporaryDir m_temp;
    QByteArray m_content;
};

void MarketSignatureTest::initTestCase() {
#ifndef Q_OS_WIN
    QSKIP("Official CMS verification uses Windows CryptoAPI.");
#else
    QVERIFY(m_temp.isValid());
    const QString script = QFINDTESTDATA("fixtures/market/generate-signature-fixtures.ps1");
    QVERIFY(!script.isEmpty());
    QString shell = QStandardPaths::findExecutable(QStringLiteral("pwsh"));
    if (shell.isEmpty()) shell = QStandardPaths::findExecutable(QStringLiteral("powershell"));
    QVERIFY2(!shell.isEmpty(), "PowerShell is required to generate ephemeral CMS test certificates");
    QProcess generator;
    generator.start(shell, {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
        QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"),
        script, QStringLiteral("-OutputDir"), m_temp.path()});
    QVERIFY(generator.waitForStarted(10000));
    if (!generator.waitForFinished(30000)) {
        generator.kill();
        generator.waitForFinished(5000);
        QFAIL("CMS fixture generation exceeded 30 seconds");
    }
    const QByteArray diagnostics = generator.readAllStandardError() + generator.readAllStandardOutput();
    QVERIFY2(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0,
             diagnostics.constData());
    m_content = read(QStringLiteral("content.json"));
    QVERIFY(!m_content.isEmpty());
    for (const QString& name : {QStringLiteral("valid"), QStringLiteral("other"),
                               QStringLiteral("expired"), QStringLiteral("no-eku")}) {
        QVERIFY(!read(name + QStringLiteral(".cer")).isEmpty());
        QVERIFY(!read(name + QStringLiteral(".p7s")).isEmpty());
    }
#endif
}

void MarketSignatureTest::verifiesActualCryptoAndExclusiveRootChain() {
    const QString error = verify(QStringLiteral("valid"), policy());
    QVERIFY2(error.isEmpty(), qPrintable(error));
}
void MarketSignatureTest::rejectsTamperedContent() {
    QByteArray changed = m_content;
    changed[changed.size() / 2] ^= 1;
    const QString error = verifyMarketSignatureForTest(changed, read(QStringLiteral("valid.p7s")), policy());
    QVERIFY2(error.contains(QStringLiteral("cryptographic")), qPrintable(error));
}
void MarketSignatureTest::rejectsTamperedSignature() {
    QByteArray changed = read(QStringLiteral("valid.p7s"));
    changed[changed.size() - 1] ^= 1;
    QVERIFY(!verifyMarketSignatureForTest(m_content, changed, policy()).isEmpty());
}
void MarketSignatureTest::rejectsWrongPin() {
    auto trust = policy();
    trust.leafSha256 = QByteArray(64, '0');
    const QString error = verify(QStringLiteral("valid"), trust);
    QVERIFY2(error.contains(QStringLiteral("trusted application certificate")), qPrintable(error));
}
void MarketSignatureTest::rejectsWrongPublisher() {
    auto trust = policy();
    trust.publisher = QStringLiteral("Another publisher");
    const QString error = verify(QStringLiteral("valid"), trust);
    QVERIFY2(error.contains(QStringLiteral("publisher")), qPrintable(error));
}
void MarketSignatureTest::rejectsExpiredSigner() {
    const QString error = verify(QStringLiteral("expired"), policy(QStringLiteral("expired")));
    QVERIFY2(error.contains(QStringLiteral("not currently valid")), qPrintable(error));
}
void MarketSignatureTest::rejectsMissingCodeSigningEku() {
    const QString error = verify(QStringLiteral("no-eku"), policy(QStringLiteral("no-eku")));
    QVERIFY2(error.contains(QStringLiteral("code-signing EKU")), qPrintable(error));
}
void MarketSignatureTest::rejectsMultipleSigners() {
    const QString error = verify(QStringLiteral("multiple"), policy());
    QVERIFY2(error.contains(QStringLiteral("exactly one signer")), qPrintable(error));
}
void MarketSignatureTest::rejectsSha1Digest() {
    const QString error = verify(QStringLiteral("sha1"), policy());
    QVERIFY2(error.contains(QStringLiteral("SHA-256")), qPrintable(error));
}
void MarketSignatureTest::rejectsUntrustedRoot() {
    auto trust = policy();
    trust.exclusiveRootsDer = {read(QStringLiteral("other.cer"))};
    const QString error = verify(QStringLiteral("valid"), trust);
    QVERIFY2(error.contains(QStringLiteral("chain")), qPrintable(error));
}
void MarketSignatureTest::rejectsInvalidSizes() {
    const auto trust = policy();
    const QByteArray valid = read(QStringLiteral("valid.p7s"));
    QVERIFY(!verifyMarketSignatureForTest({}, valid, trust).isEmpty());
    QVERIFY(!verifyMarketSignatureForTest(m_content, {}, trust).isEmpty());
    QVERIFY(!verifyMarketSignatureForTest(m_content, QByteArray(1024 * 1024 + 1, 'x'), trust).isEmpty());
    QVERIFY(!verifyMarketSignatureForTest(QByteArray(64 * 1024 * 1024 + 1, 'x'), valid, trust).isEmpty());
}
void MarketSignatureTest::productionDoesNotTrustFixtureCertificate() {
    // An unsigned test executable has no production trust. Even if the test
    // executable is release-signed, the ephemeral fixture has a different pin.
    QVERIFY(!verifyOfficialMarketSignature(m_content, read(QStringLiteral("valid.p7s"))).isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(MarketSignature, MarketSignatureTest)
#include "MarketSignatureTest.moc"
