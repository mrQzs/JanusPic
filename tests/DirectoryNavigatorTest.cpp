#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"   // topics::kDirectoryScanCompleted
#include "janus/core/IImageSource.h"       // 桩 registry 基类
#include "DirectoryNavigator.h"            // T9.2:直测具体类(执行器注入)
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <functional>
#include <utility>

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
// T9.2:既有同步用例适配——setCurrent 异步契约下等待后台扫描完成再断言
// 全量视图(真实池,本地小目录毫秒级;QTRY 泵事件循环处理 queued 回投)。
void waitScanDone(core::IDirectoryNavigator* nav) {
    QTRY_VERIFY_WITH_TIMEOUT(!nav->isScanning(), 5000);
}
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
    // T9.2:扫描后台化(注入执行器确定时序,设计 §5 ①-⑨)
    void asyncSeedVisibleThenFullList();           // ①合法seed单条→完成全量
    void missingSeedFallsBackAfterScan();          // ②非法seed空视图→完成回退首图
    void staleScanDroppedOnRapidSetCurrent();      // ③连开A→B按序放行A回投丢弃
    void syncRefreshDrainsInFlightScan();          // ④⑨refresh作废在飞+同步排水
    void sortModeDuringScanAppliesOnCompletion();  // ⑤扫描中切排序完成后生效
    void directorySeedScanCompletedPayload();      // ⑧目录seed事件payload
    // S-SETTINGS 片2 复核修正(低3):空结果区分「真空目录」与「目录失效」。
    void scanReportsInaccessibleDirectory();
    // S-SETTINGS 七轮确认:reset 清上下文+代际作废在飞扫描(不发布)。
    void resetClearsContextAndDropsInFlightScan();
};

namespace {
// T9.2:持任务执行器——测试按序放行,代际/排水矩阵不赌 sleep 时序
// (设计门一审中5)。任务在测试线程直跑(回投仍 queued,qWait 泵)。
struct HeldExecutor {
    QList<std::function<void()>> held;
    core::DirectoryNavigator::ScanExecutor executor() {
        return [this](std::function<void()> task) { held << std::move(task); };
    }
    void releaseAll() {
        const auto tasks = std::exchange(held, {});
        for (const auto& t : tasks) t();
    }
};

// 自构 harness(DocumentSession 直测同构):桩 registry 只供扩展名,
// 具体类源编入本目标,不经 CoreContext(dll 私有类不导出)。
class ExtStubRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override { return nullptr; }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {}; }
};

struct AsyncNavHarness {
    ExtStubRegistry   registry;
    plugin::EventBus  bus;
    core::DirectoryNavigator nav{&registry, &bus};
    HeldExecutor      exec;
    int               completed = 0;
    QVariantMap       lastPayload;
    AsyncNavHarness() {
        nav.setScanExecutorForTest(exec.executor());
        bus.subscribe(QString::fromUtf8(core::topics::kDirectoryScanCompleted),
                      [this](const QVariantMap& p) { lastPayload = p; ++completed; });
    }
};
}  // namespace

// ① 合法 seed:同步单条可看(isScanning),放行后完成事件+全量+定位保持。
void DirectoryNavigatorTest::asyncSeedVisibleThenFullList() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, QStringLiteral("a.png"));
    touch(dir, QStringLiteral("b.png"));
    touch(dir, QStringLiteral("c.png"));

    AsyncNavHarness h;
    auto* nav = &h.nav;
    QVERIFY(nav->setCurrent(dir.absoluteFilePath(QStringLiteral("b.png"))));
    QVERIFY(nav->isScanning());
    QCOMPARE(nav->count(), 1);   // seed 单条视图
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("b.png"));

    h.exec.releaseAll();
    QTRY_COMPARE_WITH_TIMEOUT(h.completed, 1, 5000);   // queued 回投泵到
    QVERIFY(!nav->isScanning());
    QCOMPARE(nav->count(), 3);                        // 全量
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("b.png"));
}

// ② 非法 seed(不存在):同步空视图不入 entries,完成后回退首图(旧契约
//    异步达成)。
void DirectoryNavigatorTest::missingSeedFallsBackAfterScan() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, QStringLiteral("a.png"));

    AsyncNavHarness h;
    auto* nav = &h.nav;
    QVERIFY(nav->setCurrent(dir.absoluteFilePath(QStringLiteral("gone.png"))));
    QCOMPARE(nav->count(), 0);           // 不存在的 seed 不入视图
    QVERIFY(nav->currentPath().isEmpty());

    h.exec.releaseAll();
    QTRY_COMPARE_WITH_TIMEOUT(nav->count(), 1, 5000);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("a.png"));
}

// ③ 连开 A→B(A 任务被持,B 后放行,再放 A):A 回投代际不符丢弃,
//    终态 B 目录。
void DirectoryNavigatorTest::staleScanDroppedOnRapidSetCurrent() {
    QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
    QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
    QDir dirA(tmpA.path()); touch(dirA, QStringLiteral("a1.png"));
    QDir dirB(tmpB.path()); touch(dirB, QStringLiteral("b1.png"));
    touch(dirB, QStringLiteral("b2.png"));

    AsyncNavHarness h;
    auto* nav = &h.nav;
    QVERIFY(nav->setCurrent(dirA.absoluteFilePath(QStringLiteral("a1.png"))));
    QVERIFY(nav->setCurrent(dirB.absoluteFilePath(QStringLiteral("b1.png"))));
    QCOMPARE(h.exec.held.size(), 2);
    h.exec.releaseAll();   // A 任务开跑即代际早退;B 正常回投
    QTRY_VERIFY_WITH_TIMEOUT(!nav->isScanning(), 5000);
    QCOMPARE(nav->count(), 2);   // B 目录全量(A 若未丢弃会是 1)
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("b1.png"));
}

// ④⑨ 扫描中同步 refresh():立即最新真值、在飞作废、scanCompleted 已
//     同步发布(排水 pending 消费方);迟到回投不覆盖。
void DirectoryNavigatorTest::syncRefreshDrainsInFlightScan() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, QStringLiteral("a.png"));
    touch(dir, QStringLiteral("b.png"));

    AsyncNavHarness h;
    auto* nav = &h.nav;
    QVERIFY(nav->setCurrent(dir.absoluteFilePath(QStringLiteral("a.png"))));
    QVERIFY(nav->isScanning());
    QCOMPARE(h.completed, 0);

    QVERIFY(nav->refresh());             // 同步达成全量真值
    QCOMPARE(nav->count(), 2);
    QVERIFY(!nav->isScanning());
    QCOMPARE(h.completed, 1);            // 排水事件已同步发布

    h.exec.releaseAll();                 // 被作废的扫描此刻才跑:开跑即早退
    QTest::qWait(50);
    QCOMPARE(nav->count(), 2);           // 无覆盖无二次事件
    QCOMPARE(h.completed, 1);
}

// ⑤ 扫描中 setSortMode:作用于单条视图立即生效,完成后全量按新模式。
void DirectoryNavigatorTest::sortModeDuringScanAppliesOnCompletion() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeBytes(dir, QStringLiteral("big.png"), 1000);
    writeBytes(dir, QStringLiteral("small.png"), 10);

    AsyncNavHarness h;
    auto* nav = &h.nav;
    QVERIFY(nav->setCurrent(dir.absoluteFilePath(QStringLiteral("big.png"))));
    nav->setSortMode(QStringLiteral("size"), false);   // 扫描中切模式
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!nav->isScanning(), 5000);
    QCOMPARE(QFileInfo(nav->entries().first()).fileName(), QStringLiteral("small.png"));
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("big.png"));
}

// ⑧ 目录 seed:同步空视图受理,完成事件带 seedWasDirectory=true 且定位
//    首图(MainWindow 据此开首图,设计门二审高1)。
void DirectoryNavigatorTest::directorySeedScanCompletedPayload() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, QStringLiteral("z.png"));
    touch(dir, QStringLiteral("a.png"));

    AsyncNavHarness h;
    auto* nav = &h.nav;
    QVERIFY(nav->setCurrent(dir.absolutePath()));
    QCOMPARE(nav->count(), 0);
    QVERIFY(nav->isScanning());

    h.exec.releaseAll();
    QTRY_COMPARE_WITH_TIMEOUT(h.completed, 1, 5000);
    QVERIFY(h.lastPayload.value(QStringLiteral("seedWasDirectory")).toBool());
    QCOMPARE(nav->count(), 2);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("a.png"));
}

// T9.1:同 mtime 并列按名序(QCollator 数字感知)——键预取改造后
// 并列语义不得漂移。显式设置夹具时间，不依赖连续创建碰巧落在同一毫秒。
void DirectoryNavigatorTest::mtimeSortTiesFallBackToName() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, QStringLiteral("b10.png"));
    touch(dir, QStringLiteral("b2.png"));
    touch(dir, QStringLiteral("a.png"));
    const auto modified = QDateTime::fromMSecsSinceEpoch(1609459200000LL, Qt::UTC);
    for (const auto& name : {QStringLiteral("b10.png"), QStringLiteral("b2.png"),
                              QStringLiteral("a.png")}) {
        QFile file(dir.absoluteFilePath(name));
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(modified, QFileDevice::FileModificationTime));
        file.close();
        QCOMPARE(QFileInfo(file.fileName()).lastModified(), modified);
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTies"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    nav->setSortMode(QStringLiteral("mtime"), false);
    QVERIFY(nav->setCurrent(dir.absolutePath()));
    waitScanDone(nav);

    // 三个实际文件时间相同，必须按自然名序 a < b2 < b10 返回。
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    // T9.2 契约:非图片 seed 受理扫描(返回 true),完成后仍无可显示项
    // ——「无图」由完成态判定(旧同步 false 语义的异步等价)。
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("readme.txt")));
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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
    waitScanDone(nav);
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

    // T9.2 契约:空目录 seed 受理扫描(返回 true),完成后无可显示项。
    QVERIFY(nav->setCurrent(dir.path()));
    waitScanDone(nav);
    QCOMPARE(nav->count(), 0);
    QCOMPARE(nav->index(), -1);

    touch(dir, "late.png");
    QVERIFY(!nav->refresh());   // 原 currentPath 不存在，但目录快照应恢复
    QCOMPARE(nav->count(), 1);
    QCOMPARE(nav->index(), 0);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("late.png"));
}

// 片2 复核修正(低3):目录在 setCurrent 校验后被删除 → 扫描空结果携带
// dirAccessible=false;真空目录对照为 true(消费端据此分流空态/错误态)。
void DirectoryNavigatorTest::scanReportsInaccessibleDirectory() {
    QTemporaryDir root; QVERIFY(root.isValid());
    const QString doomed = QDir(root.path()).absoluteFilePath(
        QStringLiteral("doomed"));
    QVERIFY(QDir().mkpath(doomed));
    touch(QDir(doomed), QStringLiteral("a.png"));

    AsyncNavHarness h;
    QVERIFY(h.nav.setCurrent(doomed));   // 目录 seed → 异步扫描(持任务未放行)
    QVERIFY(h.nav.isScanning());
    QVERIFY(QDir(doomed).removeRecursively());   // 起跑前目录被删,确定性竞态
    h.exec.releaseAll();
    QTRY_COMPARE_WITH_TIMEOUT(h.completed, 1, 5000);
    QCOMPARE(h.lastPayload.value(QStringLiteral("dirAccessible"), true).toBool(),
             false);
    QCOMPARE(h.nav.count(), 0);

    QTemporaryDir empty; QVERIFY(empty.isValid());   // 真空目录对照
    AsyncNavHarness h2;
    QVERIFY(h2.nav.setCurrent(empty.path()));
    h2.exec.releaseAll();
    QTRY_COMPARE_WITH_TIMEOUT(h2.completed, 1, 5000);
    QCOMPARE(h2.lastPayload.value(QStringLiteral("dirAccessible"), false).toBool(),
             true);
}

// 七轮确认(S-SETTINGS):seed 复验失败且无档可回时调 reset()——上下文全清
// (方向键无图可开),在飞扫描代际作废、完成事件不发布。
void DirectoryNavigatorTest::resetClearsContextAndDropsInFlightScan() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, QStringLiteral("a.png"));
    touch(dir, QStringLiteral("b.png"));

    AsyncNavHarness h;
    QVERIFY(h.nav.setCurrent(dir.absolutePath()));   // 目录 seed → 扫描在飞
    QVERIFY(h.nav.isScanning());
    h.nav.reset();
    QVERIFY(!h.nav.isScanning());
    QCOMPARE(h.nav.count(), 0);
    QCOMPARE(h.nav.index(), -1);
    QVERIFY(h.nav.currentPath().isEmpty());
    QVERIFY(h.nav.next().isEmpty());                 // 无隐藏上下文可翻页
    h.exec.releaseAll();                             // 放行被弃养的扫描任务
    QTest::qWait(80);
    QCOMPARE(h.completed, 0);                        // 完成事件不发布
    QCOMPARE(h.nav.count(), 0);                      // 结果亦不落地

    // reset 后可正常重新 seed(代际继续单调,新扫描不受影响)。
    QVERIFY(h.nav.setCurrent(dir.absoluteFilePath(QStringLiteral("a.png"))));
    h.exec.releaseAll();
    QTRY_COMPARE_WITH_TIMEOUT(h.completed, 1, 5000);
    QCOMPARE(h.nav.count(), 2);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(DirectoryNavigator) {
    QCoreApplication app(argc, argv);
    DirectoryNavigatorTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "DirectoryNavigatorTest.moc"
