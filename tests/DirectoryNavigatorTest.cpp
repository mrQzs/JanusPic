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
void writeBytes(const QDir& dir, const QString& name, int bytes) {
    QFile f(dir.absoluteFilePath(name));
    f.open(QIODevice::WriteOnly);
    f.write(QByteArray(bytes, 'x'));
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
    void sortsBySizeAndKeepsCurrent();
    void filtersByFileName();
    void filtersByWildcard();
    void filtersByRegex();
    void invalidRegexMatchesNothing();
    void emptyPatternAndCaseInsensitive();
    void refreshKeepsSortAndFilter();
    void refreshTracksCurrentAndRescans();
    void refreshCanRecoverFromEmptyDirectory();
    // T9.1:排序键预取(Entry 结构)——防回归锁(设计 T9 §5)
    void mtimeSortTiesFallBackToName();
    void refreshUpdatesCachedSortKeys();
};

// T9.1:同 mtime 并列按名序(QCollator 数字感知)——键预取改造后
// 并列语义不得漂移。同一瞬间 touch 的文件 mtime 相同(粒度内)。
void DirectoryNavigatorTest::mtimeSortTiesFallBackToName() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, QStringLiteral("b10.png"));
    touch(dir, QStringLiteral("b2.png"));
    touch(dir, QStringLiteral("a.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTies"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    nav->setSortMode(QStringLiteral("mtime"), false);
    QVERIFY(nav->setCurrent(dir.absolutePath()));

    // mtime 全同(同瞬 touch)→ 名序:a < b2 < b10(数字感知)。
    // 若底层 mtime 粒度导致不全同,序列仍须稳定可解释——断言名序仅在
    // 全同时成立,故先验证同 mtime 前提,不同则跳过(环境粒度差异)。
    const QFileInfo fa(dir.absoluteFilePath(QStringLiteral("a.png")));
    const QFileInfo fb(dir.absoluteFilePath(QStringLiteral("b10.png")));
    if (fa.lastModified() != fb.lastModified())
        QSKIP("文件系统 mtime 粒度使三文件不同戳,本用例前提不成立");
    const QStringList names = [&] {
        QStringList out;
        for (const QString& p : nav->entries()) out << QFileInfo(p).fileName();
        return out;
    }();
    QCOMPARE(names, (QStringList{QStringLiteral("a.png"), QStringLiteral("b2.png"),
                                 QStringLiteral("b10.png")}));
}

// T9.1:refresh 后排序键更新——键随条目重取(防「缓存键陈旧,改写
// 文件后 size 排序位置不变」的回归)。
void DirectoryNavigatorTest::refreshUpdatesCachedSortKeys() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeBytes(dir, QStringLiteral("small.png"), 10);
    writeBytes(dir, QStringLiteral("big.png"), 1000);

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavKeys"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    nav->setSortMode(QStringLiteral("size"), false);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath(QStringLiteral("small.png"))));
    QCOMPARE(QFileInfo(nav->entries().first()).fileName(), QStringLiteral("small.png"));

    writeBytes(dir, QStringLiteral("small.png"), 5000);   // 反转大小关系
    QVERIFY(nav->refresh());
    QCOMPARE(QFileInfo(nav->entries().first()).fileName(), QStringLiteral("big.png"));
    QCOMPARE(QFileInfo(nav->entries().last()).fileName(), QStringLiteral("small.png"));
}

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

void DirectoryNavigatorTest::sortsBySizeAndKeepsCurrent() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeBytes(dir, "small.png", 1);
    writeBytes(dir, "large.png", 10);
    writeBytes(dir, "middle.png", 5);

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavSortSize"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(nav->setCurrent(dir.absoluteFilePath("middle.png")));
    nav->setSortMode(QStringLiteral("size"), true);

    QStringList names;
    for (const QString& p : nav->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("large.png"),
                                 QStringLiteral("middle.png"),
                                 QStringLiteral("small.png")}));
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("middle.png"));
    QCOMPARE(nav->index(), 1);
}

void DirectoryNavigatorTest::filtersByFileName() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, "cat-01.png");
    touch(dir, "cat-02.png");
    touch(dir, "dog-01.png");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavFilter"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(nav->setCurrent(dir.absoluteFilePath("dog-01.png")));
    nav->setNameFilter(QStringLiteral("cat"));

    QCOMPARE(nav->count(), 2);
    QCOMPARE(nav->unfilteredCount(), 3);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("cat-01.png"));
    QStringList names;
    for (const QString& p : nav->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("cat-01.png"),
                                 QStringLiteral("cat-02.png")}));

    nav->setNameFilter({});
    QCOMPARE(nav->count(), 3);
}

void DirectoryNavigatorTest::filtersByWildcard() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, "IMG_0001.png");
    touch(dir, "IMG_0002.png");
    touch(dir, "scan_0001.png");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavWildcard"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(nav->setCurrent(dir.absoluteFilePath("scan_0001.png")));
    using Mode = core::IDirectoryNavigator::NameFilterMode;
    // 通配符按整文件名匹配，大小写不敏感
    nav->setNameFilter(QStringLiteral("img_*.png"), Mode::Wildcard);
    QCOMPARE(nav->nameFilterMode(), Mode::Wildcard);
    QCOMPARE(nav->count(), 2);
    QCOMPARE(nav->unfilteredCount(), 3);
    QStringList names;
    for (const QString& p : nav->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("IMG_0001.png"),
                                 QStringLiteral("IMG_0002.png")}));

    // 整名匹配语义：裸 "img" 不应匹配（无 *）
    nav->setNameFilter(QStringLiteral("img"), Mode::Wildcard);
    QCOMPARE(nav->count(), 0);
}

void DirectoryNavigatorTest::filtersByRegex() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, "cat-01.png");
    touch(dir, "cat-02.png");
    touch(dir, "dog-10.png");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavRegex"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(nav->setCurrent(dir.absoluteFilePath("dog-10.png")));
    using Mode = core::IDirectoryNavigator::NameFilterMode;
    // 正则为部分匹配（搜索语义）
    nav->setNameFilter(QStringLiteral("0[12]"), Mode::Regex);
    QCOMPARE(nav->count(), 2);
    QStringList names;
    for (const QString& p : nav->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("cat-01.png"),
                                 QStringLiteral("cat-02.png")}));

    // 切回子串模式时同样的串应按字面量匹配（此处无匹配）
    nav->setNameFilter(QStringLiteral("0[12]"), Mode::Substring);
    QCOMPARE(nav->count(), 0);
}

void DirectoryNavigatorTest::invalidRegexMatchesNothing() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, "a.png");
    touch(dir, "b.png");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavBadRegex"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(nav->setCurrent(dir.absoluteFilePath("a.png")));
    using Mode = core::IDirectoryNavigator::NameFilterMode;
    nav->setNameFilter(QStringLiteral("(["), Mode::Regex);   // 非法正则
    QCOMPARE(nav->count(), 0);
    QCOMPARE(nav->unfilteredCount(), 2);

    nav->setNameFilter({}, Mode::Substring);   // 清空恢复
    QCOMPARE(nav->count(), 2);
}

void DirectoryNavigatorTest::emptyPatternAndCaseInsensitive() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, "Cat.png");
    touch(dir, "dog.png");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavEmptyCase"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(nav->setCurrent(dir.absoluteFilePath("dog.png")));
    using Mode = core::IDirectoryNavigator::NameFilterMode;

    // 空模式在任意模式下都表示"不过滤"
    nav->setNameFilter(QString(), Mode::Wildcard);
    QCOMPARE(nav->count(), 2);
    nav->setNameFilter(QStringLiteral("   "), Mode::Regex);   // 仅空白，trim 后为空
    QCOMPARE(nav->count(), 2);

    // 正则大小写不敏感：小写 pattern 命中大写文件名
    nav->setNameFilter(QStringLiteral("^cat"), Mode::Regex);
    QCOMPARE(nav->count(), 1);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("Cat.png"));

    // 通配符同样大小写不敏感
    nav->setNameFilter(QStringLiteral("CAT.*"), Mode::Wildcard);
    QCOMPARE(nav->count(), 1);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("Cat.png"));
}

void DirectoryNavigatorTest::refreshKeepsSortAndFilter() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeBytes(dir, "keep-small.png", 1);
    writeBytes(dir, "keep-large.png", 10);
    writeBytes(dir, "other.png", 100);

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavRefreshFiltered"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(nav->setCurrent(dir.absoluteFilePath("keep-small.png")));
    nav->setSortMode(QStringLiteral("size"), true);
    nav->setNameFilter(QStringLiteral("keep"));
    QCOMPARE(nav->count(), 2);

    writeBytes(dir, "keep-middle.png", 5);
    QVERIFY(nav->refresh());

    QStringList names;
    for (const QString& p : nav->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("keep-large.png"),
                                 QStringLiteral("keep-middle.png"),
                                 QStringLiteral("keep-small.png")}));
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("keep-small.png"));
}

void DirectoryNavigatorTest::refreshTracksCurrentAndRescans() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "a.png"); touch(dir, "b.png"); touch(dir, "c.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavRefresh"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(nav->setCurrent(dir.absoluteFilePath("a.png")));
    QCOMPARE(nav->count(), 3);

    // 1) 删除非当前文件 b.png → refresh 应保留当前在 a.png、列表收缩
    QVERIFY(QFile::remove(dir.absoluteFilePath("b.png")));
    QVERIFY(nav->refresh());
    QCOMPARE(nav->count(), 2);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("a.png"));
    QCOMPARE(nav->index(), 0);

    // 2) 新增文件 d.png → refresh 应纳入有序列表
    touch(dir, "d.png");
    QVERIFY(nav->refresh());
    QCOMPARE(nav->count(), 3);
    QStringList names;
    for (const QString& p : nav->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("a.png"),
                                 QStringLiteral("c.png"),
                                 QStringLiteral("d.png")}));

    // 3) 删除当前 a.png → refresh 应返回 false 且 index 落在原位置（仍指向第 0 项 c.png）
    QVERIFY(QFile::remove(dir.absoluteFilePath("a.png")));
    QVERIFY(!nav->refresh());
    QCOMPARE(nav->count(), 2);
    QCOMPARE(nav->index(), 0);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("c.png"));

    // 4) 全删 → refresh 返回 false、count 0、index -1
    QVERIFY(QFile::remove(dir.absoluteFilePath("c.png")));
    QVERIFY(QFile::remove(dir.absoluteFilePath("d.png")));
    QVERIFY(!nav->refresh());
    QCOMPARE(nav->count(), 0);
    QCOMPARE(nav->index(), -1);
}

void DirectoryNavigatorTest::refreshCanRecoverFromEmptyDirectory() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavRefreshEmpty"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);

    QVERIFY(!nav->setCurrent(dir.path()));
    QCOMPARE(nav->count(), 0);
    QCOMPARE(nav->index(), -1);

    touch(dir, "late.png");
    QVERIFY(!nav->refresh());   // 原 currentPath 不存在，但目录快照应恢复
    QCOMPARE(nav->count(), 1);
    QCOMPARE(nav->index(), 0);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("late.png"));
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    DirectoryNavigatorTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "DirectoryNavigatorTest.moc"
