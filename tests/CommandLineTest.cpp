#include "CommandLine.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using janus::app::CommandLineOptions;
using janus::app::parseCommandLine;

class CommandLineTest : public QObject {
    Q_OBJECT
private slots:
    void parsesModesSortLanguageAndUnicodePaths() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QString name = QStringLiteral("图 片.jpg");
        QFile file(QDir(dir.path()).absoluteFilePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly)); file.close();
        const QString secondName = QStringLiteral("second image.png");
        QFile second(QDir(dir.path()).absoluteFilePath(secondName));
        QVERIFY(second.open(QIODevice::WriteOnly)); second.close();
        const CommandLineOptions options = parseCommandLine(
            {QStringLiteral("JanusPic"), QStringLiteral("--slideshow"),
             QStringLiteral("--sort=date"), QStringLiteral("--descending"),
             QStringLiteral("--language=en-US"), name, secondName}, dir.path());
        QCOMPARE(options.result, CommandLineOptions::Result::Run);
        QVERIFY(options.slideshow);
        QVERIFY(options.descending);
        QCOMPARE(options.sortMode, QStringLiteral("mtime"));
        QCOMPARE(options.language, QStringLiteral("en_US"));
        const QStringList expectedPaths{
            QDir::cleanPath(file.fileName()),
            QDir::cleanPath(second.fileName())};
        QCOMPARE(options.paths, expectedPaths);

        const CommandLineOptions hans = parseCommandLine(
            {QStringLiteral("JanusPic"), QStringLiteral("--language=zh-Hans")});
        QCOMPARE(hans.result, CommandLineOptions::Result::Run);
        QCOMPARE(hans.language, QStringLiteral("zh_CN"));
    }

    void tracksMissingTargetsWithoutMisreadingOptionsAsPaths() {
        const CommandLineOptions options = parseCommandLine(
            {QStringLiteral("JanusPic"), QStringLiteral("--tray-start"),
             QStringLiteral("missing.jpg")});
        QCOMPARE(options.result, CommandLineOptions::Result::Run);
        QVERIFY(options.trayStart);
        QVERIFY(options.paths.isEmpty());
        QCOMPARE(options.missingPaths, QStringList{QStringLiteral("missing.jpg")});
    }

    void rejectsInvalidValuesAndConflictingModes() {
        QCOMPARE(parseCommandLine({QStringLiteral("app"),
                                   QStringLiteral("--sort=random")}).result,
                 CommandLineOptions::Result::Error);
        QCOMPARE(parseCommandLine({QStringLiteral("app"),
                                   QStringLiteral("--language=fr")}).result,
                 CommandLineOptions::Result::Error);
        QCOMPARE(parseCommandLine({QStringLiteral("app"),
                                   QStringLiteral("--slideshow"),
                                   QStringLiteral("--fullscreen")}).result,
                 CommandLineOptions::Result::Error);
    }

    void helpAndVersionDoNotExitTheProcess() {
        const auto help = parseCommandLine(
            {QStringLiteral("app"), QStringLiteral("--help")});
        QCOMPARE(help.result, CommandLineOptions::Result::Help);
        QVERIFY(help.message.contains(QStringLiteral("--slideshow")));
        const auto version = parseCommandLine(
            {QStringLiteral("app"), QStringLiteral("--version")});
        QCOMPARE(version.result, CommandLineOptions::Result::Version);
        QVERIFY(!version.message.isEmpty());
    }

    void quitOptionParsedAndRejectsConflictingModes() {
        const auto quit = parseCommandLine(
            {QStringLiteral("app"), QStringLiteral("--quit")});
        QCOMPARE(quit.result, CommandLineOptions::Result::Run);
        QVERIFY(quit.quit);

        for (const QString& conflict : {QStringLiteral("--tray-start"),
                                        QStringLiteral("--new-instance"),
                                        QStringLiteral("--slideshow"),
                                        QStringLiteral("--fullscreen"),
                                        QStringLiteral("--browse")}) {
            const auto bad = parseCommandLine(
                {QStringLiteral("app"), QStringLiteral("--quit"), conflict});
            QCOMPARE(bad.result, CommandLineOptions::Result::Error);
            QVERIFY(bad.message.contains(QStringLiteral("--quit")));
        }
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(CommandLine, CommandLineTest)
#include "CommandLineTest.moc"
