#include "janus/base/CrashHandler.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <memory>

using namespace janus;

namespace {

int dumpCount(const QString& directory) {
    return QDir(directory).entryList({QStringLiteral("*.dmp")}, QDir::Files).size();
}

}  // namespace

class CrashHandlerTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void defaultDirectoryIsStable();
    void rejectsFilePathAsDumpDirectory();
    void installCreatesRequestedDirectory();
    void writesDiagnosticMinidumpWhenAvailable();

private:
    std::unique_ptr<QTemporaryDir> m_dumpRoot;
    QString                       m_dumpDir;
};

void CrashHandlerTest::initTestCase() {
    m_dumpRoot = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dumpRoot->isValid());
    m_dumpDir = QDir(m_dumpRoot->path()).absoluteFilePath(QStringLiteral("dumps"));
}

void CrashHandlerTest::defaultDirectoryIsStable() {
    const QString path = base::defaultCrashDumpDirectory();
    QVERIFY(!path.isEmpty());
    QVERIFY(QDir::fromNativeSeparators(path).endsWith(QStringLiteral("/crashes")));
}

void CrashHandlerTest::rejectsFilePathAsDumpDirectory() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString filePath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("not-a-dir"));
    QFile file(filePath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("x");
    file.close();

    const base::CrashHandlerStatus status = base::installCrashHandler(filePath);
    QVERIFY(!status.installed);
    QVERIFY(status.message.contains(QStringLiteral("failed to create")));
}

void CrashHandlerTest::installCreatesRequestedDirectory() {
    const base::CrashHandlerStatus status = base::installCrashHandler(m_dumpDir);
    QCOMPARE(QDir::cleanPath(status.dumpDirectory), QDir::cleanPath(m_dumpDir));
    QVERIFY(QDir(m_dumpDir).exists());
    QCOMPARE(status.installed, status.available);
    QCOMPARE(base::isCrashHandlerInstalled(), status.available);
}

void CrashHandlerTest::writesDiagnosticMinidumpWhenAvailable() {
    if (!base::isCrashHandlerInstalled()) {
        QSKIP("Breakpad is unavailable in this build configuration.");
    }

    const QString dumpDir = base::installCrashHandler(m_dumpDir).dumpDirectory;
    const int before = dumpCount(m_dumpDir);
    QVERIFY(base::writeDiagnosticMinidump());
    QVERIFY(dumpCount(dumpDir) > before);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(CrashHandler) {
    QCoreApplication app(argc, argv);
    CrashHandlerTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "CrashHandlerTest.moc"
