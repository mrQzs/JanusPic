#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

using namespace janus;

namespace {
void touch(const QDir& dir, const QString& name) {
    QFile f(dir.absoluteFilePath(name));
    f.open(QIODevice::WriteOnly);
    f.write("x");
    f.close();
}
core::IDirectoryNavigator* navFor(core::CoreContext& ctx) { return ctx.navigator(); }
}  // namespace

class DirectoryNavigatorTest : public QObject {
    Q_OBJECT
private slots:
    void scansSortsAndPages();
    void wrapsAroundBothWays();
    void locatesSeedFile();
    void emptyFolderReturnsFalse();
};

void DirectoryNavigatorTest::scansSortsAndPages() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, "img10.png"); touch(dir, "img2.png"); touch(dir, "img1.png");
    touch(dir, "notes.txt");   // 非图片，应被过滤

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    base::Logger& log = base::Logger::instance();
    core::CoreContext ctx(&log, &cfg);
    ctx.registerBuiltinImageSources();

    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("img1.png")));
    QCOMPARE(nav->count(), 3);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("img1.png"));
    QCOMPARE(QFileInfo(nav->next()).fileName(),        QStringLiteral("img2.png"));
    QCOMPARE(QFileInfo(nav->next()).fileName(),        QStringLiteral("img10.png"));
}

void DirectoryNavigatorTest::wrapsAroundBothWays() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "a.png"); touch(dir, "b.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("a.png")));
    QCOMPARE(QFileInfo(nav->previous()).fileName(), QStringLiteral("b.png")); // 环绕到末
    QCOMPARE(QFileInfo(nav->next()).fileName(),     QStringLiteral("a.png")); // 环绕回首
}

void DirectoryNavigatorTest::locatesSeedFile() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "a.png"); touch(dir, "b.png"); touch(dir, "c.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("b.png")));
    QCOMPARE(nav->index(), 1);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("b.png"));
}

void DirectoryNavigatorTest::emptyFolderReturnsFalse() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "readme.txt");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(!nav->setCurrent(dir.absoluteFilePath("readme.txt")));
    QCOMPARE(nav->count(), 0);
    QCOMPARE(nav->index(), -1);
    QVERIFY(nav->next().isEmpty());
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    DirectoryNavigatorTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "DirectoryNavigatorTest.moc"
