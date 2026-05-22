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
    void directorySeedStartsAtFirst();
    void singleFileSelfWraps();
    void caseInsensitiveSeedMatch();
    void missingSeedFallsBackToFirst();
    void exposesEntriesInOrder();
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

void DirectoryNavigatorTest::directorySeedStartsAtFirst() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "b.png"); touch(dir, "a.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.path()));   // 以目录为 seed
    QCOMPARE(nav->index(), 0);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("a.png"));
}

void DirectoryNavigatorTest::singleFileSelfWraps() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "only.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("only.png")));
    QCOMPARE(nav->count(), 1);
    QCOMPARE(QFileInfo(nav->next()).fileName(),     QStringLiteral("only.png")); // 自环
    QCOMPARE(QFileInfo(nav->previous()).fileName(), QStringLiteral("only.png")); // 自环
}

void DirectoryNavigatorTest::caseInsensitiveSeedMatch() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "a.png"); touch(dir, "Photo.PNG");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    // seed 用不同大小写，应定位到磁盘上的 Photo.PNG（而非回退首张 a.png）
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("photo.png")));
    QCOMPARE(QFileInfo(nav->currentPath()).fileName().toLower(), QStringLiteral("photo.png"));
}

void DirectoryNavigatorTest::missingSeedFallsBackToFirst() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "a.png"); touch(dir, "b.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    // seed 文件不存在但目录有图片：返回 true 并回退到首张（这是约定行为，故锁定之）
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("gone.png")));
    QCOMPARE(nav->index(), 0);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("a.png"));
}

void DirectoryNavigatorTest::exposesEntriesInOrder() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "img10.png"); touch(dir, "img2.png"); touch(dir, "img1.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("img1.png")));
    QStringList names;
    for (const QString& p : nav->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("img1.png"),
                                 QStringLiteral("img2.png"),
                                 QStringLiteral("img10.png")}));
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    DirectoryNavigatorTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "DirectoryNavigatorTest.moc"
