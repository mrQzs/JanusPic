#include "BrowseModel.h"

#include "janus/core/CoreContext.h"
#include "janus/core/VideoThumbnailer.h"   // F27 片2:VideoMeta

#include <QBuffer>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>

#ifdef JANUS_TEST_HAS_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

using janus::core::ArchiveBrowseEntry;
using janus::ui::ArchiveTreeNode;
using janus::ui::BrowseModel;

// 在临时目录写真实小 PNG + 子目录，作为可复用夹具。
static void writePng(const QString& path, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::gray);
    QVERIFY2(img.save(path, "PNG"), qPrintable(path));
}

#ifdef JANUS_TEST_HAS_LIBARCHIVE
// F21 片3:zip fixture 现生成(先例 ArchiveExtractorTest)。
namespace {
struct ZipItem { QByteArray name; QByteArray data; };
}  // namespace
static bool writeZip(const QString& zipPath, const QVector<ZipItem>& items) {
    struct archive* a = archive_write_new();
    if (!a) return false;
    bool ok = archive_write_set_format_zip(a) == ARCHIVE_OK;
#ifdef Q_OS_WIN
    ok = ok && archive_write_open_filename_w(a, reinterpret_cast<const wchar_t*>(zipPath.utf16())) == ARCHIVE_OK;
#else
    const QByteArray encodedZipPath = QFile::encodeName(zipPath);
    ok = ok && archive_write_open_filename(a, encodedZipPath.constData()) == ARCHIVE_OK;
#endif
    for (const ZipItem& it : items) {
        if (!ok) break;
        struct archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, it.name.constData());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_entry_set_size(e, it.data.size());
        ok = ok && archive_write_header(a, e) == ARCHIVE_OK;
        if (ok && !it.data.isEmpty())
            ok = ok && archive_write_data(a, it.data.constData(), it.data.size())
                          == static_cast<la_ssize_t>(it.data.size());
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
    return ok;
}

static QVector<ZipItem> bigZipItems(int n) {
    QVector<ZipItem> items;
    for (int i = 0; i < n; ++i)
        items << ZipItem{QByteArray("bulk/img") + QByteArray::number(i) + ".jpg",
                         QByteArray(8192, 'x')};
    return items;
}

// 片3 复核低2:旧归档任务的完成屏障——会话析构→worker 退出→临时目录删除,
// 以 browse 父根差集清空为「旧任务确实收尾」的可观察信号(固定 qWait 在慢机
// 上不是屏障)。
static QString browseRoot() {
    return QDir(QDir::tempPath()).absoluteFilePath(
        QStringLiteral("JanusPic/browse"));
}
static QSet<QString> browseRootDirs() {
    QSet<QString> s;
    const QDir root(browseRoot());
    for (const QFileInfo& fi :
         root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        s.insert(fi.absoluteFilePath());
    return s;
}
#endif

#ifdef JANUS_TEST_HAS_LIBARCHIVE
#define REQUIRE_LIBARCHIVE()
#else
#define REQUIRE_LIBARCHIVE() QSKIP("libarchive not available in this build")
#endif

class BrowseModelTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;

private slots:
    // ---- F27 片2:视频条目/过滤双态/计数口径/元数据旁表 ----

    void videosClaimedAndCounted() {
        QTemporaryDir tmp;
        const QDir dir(tmp.path());
        writePng(dir.filePath("a.png"), 8, 8);
        writePng(dir.filePath("b.png"), 8, 8);
        { QFile f(dir.filePath("clip.mp4"));
          QVERIFY(f.open(QIODevice::WriteOnly)); f.write("xxxx"); }   // 扩展名认领,零解码
        QVERIFY(dir.mkdir("sub"));
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.totalImages(), 2);    // 口径:仅图片(二审 M5)
        QCOMPARE(m.totalVideos(), 1);
        QCOMPARE(m.totalFolders(), 1);
        bool found = false;
        for (int g = 0; g < m.groupCount(); ++g)
            for (int r = 0; r < m.itemCount(g); ++r) {
                const auto& e = m.entryAt(g, r);
                if (e.kind == BrowseModel::Kind::Video) {
                    found = true;
                    QCOMPARE(e.ext, QStringLiteral("MP4"));
                    QCOMPARE(e.bytes, qint64(4));
                    QVERIFY(!e.isFolder);
                }
            }
        QVERIFY(found);
    }

    void kindFilterViewMatrixFoldersAlwaysVisible() {
        QTemporaryDir tmp;
        const QDir dir(tmp.path());
        writePng(dir.filePath("a.png"), 8, 8);
        writePng(dir.filePath("b.png"), 8, 8);
        { QFile f(dir.filePath("clip.mp4"));
          QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        QVERIFY(dir.mkdir("sub"));
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        auto rows = [&m]() {
            int n = 0;
            for (int g = 0; g < m.groupCount(); ++g) n += m.itemCount(g);
            return n;
        };
        QCOMPARE(rows(), 4);   // All:2 图 + 1 视频 + 1 文件夹
        m.setKindFilter(BrowseModel::KindFilter::Videos);
        QCOMPARE(rows(), 2);   // 视频 + 文件夹(导航结构恒显,设计 T6)
        QCOMPARE(m.totalImages(), 2);   // 计数不随过滤
        m.setKindFilter(BrowseModel::KindFilter::Images);
        QCOMPARE(rows(), 3);   // 2 图 + 文件夹
        m.setKindFilter(BrowseModel::KindFilter::All);
        QCOMPARE(rows(), 4);
        QCOMPARE(m.kindFilter(), BrowseModel::KindFilter::All);
    }

    void totalBytesCountsImagesOnly() {
        QTemporaryDir tmp;
        const QDir dir(tmp.path());
        writePng(dir.filePath("a.png"), 8, 8);
        { QFile f(dir.filePath("big.mp4"));
          QVERIFY(f.open(QIODevice::WriteOnly)); f.write(QByteArray(1000, 'v')); }
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        const qint64 pngBytes = QFileInfo(dir.filePath("a.png")).size();
        QCOMPARE(m.totalBytes(), pngBytes);   // 口径不变:仅图片字节
    }

    void videoMetaSideTableSurvivesResetClearedOnSourceChange() {
        QTemporaryDir tmpA, tmpB;
        const QDir dirA(tmpA.path());
        writePng(dirA.filePath("a.png"), 8, 8);
        { QFile f(dirA.filePath("clip.mp4"));
          QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        writePng(QDir(tmpB.path()).filePath("other.png"), 8, 8);
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmpA.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        const QString clip = dirA.filePath("clip.mp4");

        QSignalSpy metaSpy(&m, &BrowseModel::entryMetaUpdated);
        janus::core::VideoMeta meta;
        meta.durationMs = 74000;
        meta.dimensions = QSize(1920, 1080);
        meta.valid = true;
        m.applyVideoMeta(clip, meta);
        QCOMPARE(metaSpy.count(), 1);
        QCOMPARE(m.videoMetaFor(clip).durationMs, qint64(74000));

        // 排序/搜索触发的 reset 不清旁表(二审高1 指定回归)。
        m.setSort(BrowseModel::SortMode::Name, false);
        QCOMPARE(m.videoMetaFor(clip).durationMs, qint64(74000));
        m.setSearch(QStringLiteral("cli"));
        QCOMPARE(m.videoMetaFor(clip).durationMs, qint64(74000));
        m.setSearch(QString());

        // 源切换:sourceChanged 发 + 旁表清。
        QSignalSpy srcSpy(&m, &BrowseModel::sourceChanged);
        m.setDirectory(tmpB.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QVERIFY(srcSpy.count() >= 1);
        QCOMPARE(m.videoMetaFor(clip).durationMs, qint64(-1));
    }

    void applyVideoMetaForeignPathDropped() {
        QTemporaryDir tmp;
        writePng(QDir(tmp.path()).filePath("a.png"), 8, 8);
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QSignalSpy spy(&m, &BrowseModel::entryMetaUpdated);
        janus::core::VideoMeta meta;
        meta.durationMs = 1000;
        meta.valid = true;
        m.applyVideoMeta(QStringLiteral("Z:/nope/ghost.mp4"), meta);
        QCOMPARE(spy.count(), 0);   // 异源回投丢弃(设计 T4)
        QCOMPARE(m.videoMetaFor(QStringLiteral("Z:/nope/ghost.mp4")).durationMs,
                 qint64(-1));
    }

    void archiveForcesEffectiveAllAndRestoresRequested() {
        REQUIRE_LIBARCHIVE();
#ifdef JANUS_TEST_HAS_LIBARCHIVE
        QTemporaryDir tmp;
        const QDir dir(tmp.path());
        writePng(dir.filePath("a.png"), 8, 8);
        { QFile f(dir.filePath("clip.mp4"));
          QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        const QString zip = dir.filePath("m.zip");
        QByteArray png;
        { QImage img(4, 4, QImage::Format_RGB32);
          img.fill(Qt::red);
          QBuffer b(&png); b.open(QIODevice::WriteOnly); img.save(&b, "PNG"); }
        QVERIFY(writeZip(zip, {ZipItem{"one.png", png}, ZipItem{"two.png", png}}));
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        m.setKindFilter(BrowseModel::KindFilter::Videos);

        m.enterArchive(zip);   // Videos 过滤下进包:归档图片必须全显(二审 M5)
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        int rows = 0;
        for (int g = 0; g < m.groupCount(); ++g) rows += m.itemCount(g);
        QCOMPARE(rows, 2);     // effective=All,不空视图
        QCOMPARE(m.kindFilter(), BrowseModel::KindFilter::Videos);   // requested 保留

        m.leaveArchive();      // 退出:requested 过滤如实恢复生效
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        rows = 0;
        for (int g = 0; g < m.groupCount(); ++g) rows += m.itemCount(g);
        QCOMPARE(rows, 2);     // 视频 + zip 条目(压缩包=导航结构恒显)
#endif
    }

    // 片2-4复核中2 回归:Error 态切过滤不得掩盖错误(setKindFilter 曾无
    // 条件重建+置 Empty/Ready,与 setSort/setSearch 守卫不一致)。
    void kindFilterSwitchInErrorKeepsErrorState() {
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(QStringLiteral("Z:/no/such/dir/browse-kind"));
        QTRY_COMPARE(m.state(), BrowseModel::State::Error);
        m.setKindFilter(BrowseModel::KindFilter::Videos);
        QCOMPARE(m.state(), BrowseModel::State::Error);   // 错误不被清成 Empty
        QCOMPARE(m.kindFilter(), BrowseModel::KindFilter::Videos);   // 请求态存
    }

    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"),
                                             QStringLiteral("BrowseModel"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
    }
    void cleanupTestCase() { delete m_ctx; delete m_cfg; }

    void scanListsFoldersAndImages() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir("sub1")); QVERIFY(d.mkdir("sub2"));
        writePng(d.filePath("a.png"), 40, 30);
        writePng(d.filePath("b.png"), 20, 20);
        QFile notes(d.filePath("notes.txt")); QVERIFY(notes.open(QIODevice::WriteOnly)); notes.write("x"); notes.close();

        BrowseModel m(m_ctx->imageSources());
        QSignalSpy spy(&m, &BrowseModel::reset);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QVERIFY(spy.count() >= 1);
        QCOMPARE(m.totalFolders(), 2);   // sub1, sub2
        QCOMPARE(m.totalImages(), 2);    // a.png, b.png — notes.txt excluded
    }

    void emptyFolderReportsEmpty() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Empty);
        QCOMPARE(m.totalFolders(), 0);
        QCOMPARE(m.totalImages(), 0);
    }

    void invalidDirReportsError() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());   // 存在的父目录下取一个未创建的子路径
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(QDir(tmp.path()).filePath("definitely-missing-subdir"));
        QTRY_COMPARE(m.state(), BrowseModel::State::Error);
    }

    void errorAfterSuccessClearsTotals() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        writePng(QDir(tmp.path()).filePath("only.png"), 12, 12);
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.totalImages(), 1);
        // 切到不存在目录 → Error，计数必须清零（不得保留上次扫描结果）
        m.setDirectory(QDir(tmp.path()).filePath("no-such-subdir"));
        QTRY_COMPARE(m.state(), BrowseModel::State::Error);
        QCOMPARE(m.totalImages(), 0);
        QCOMPARE(m.totalFolders(), 0);
    }

    void foldersAlwaysFirstAndNameSorted() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir("zeta")); QVERIFY(d.mkdir("alpha"));
        writePng(d.filePath("img.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setSort(BrowseModel::SortMode::Name, false);
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.groupTitle(0), QStringLiteral("文件夹"));
        // 文件夹恒按名称升序，与图片排序无关
        QCOMPARE(m.entryAt(0, 0).name, QStringLiteral("alpha"));
        QCOMPARE(m.entryAt(0, 1).name, QStringLiteral("zeta"));
    }

    void nameSortDescendingImages() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("a.png"), 10, 10);
        writePng(d.filePath("c.png"), 10, 10);
        writePng(d.filePath("b.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setSort(BrowseModel::SortMode::Name, true);   // 降序
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        const int g = m.groupCount() - 1;   // 最后一组为图像
        QCOMPARE(m.groupTitle(g), QStringLiteral("图像"));
        QCOMPARE(m.entryAt(g, 0).name, QStringLiteral("c.png"));
        QCOMPARE(m.entryAt(g, 2).name, QStringLiteral("a.png"));
    }

    void dateGroupingBuckets() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("today.png"), 10, 10);
        writePng(d.filePath("old.png"), 10, 10);
        const QDateTime now = QDateTime::currentDateTime();
        QFile f1(d.filePath("today.png")); QVERIFY(f1.open(QIODevice::ReadWrite));
        f1.setFileTime(now, QFileDevice::FileModificationTime); f1.close();
        QFile f2(d.filePath("old.png")); QVERIFY(f2.open(QIODevice::ReadWrite));
        f2.setFileTime(now.addDays(-30), QFileDevice::FileModificationTime); f2.close();
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Date);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        // 至少出现「今天」与「更早」两个日期分组
        QStringList titles;
        for (int g = 0; g < m.groupCount(); ++g) titles << m.groupTitle(g);
        QVERIFY(titles.contains(QStringLiteral("今天")));
        QVERIFY(titles.contains(QStringLiteral("更早")));
    }

    void searchFiltersByName() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("harbour.png"), 10, 10);
        writePng(d.filePath("forest.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        m.setSearch(QStringLiteral("har"));   // 子串，大小写不敏感
        int shown = 0;
        for (int g = 0; g < m.groupCount(); ++g) shown += m.itemCount(g);
        QCOMPARE(shown, 1);   // 仅 harbour.png
    }

    void numericNameSort() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("img2.png"), 10, 10);
        writePng(d.filePath("img10.png"), 10, 10);
        writePng(d.filePath("img1.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setSort(BrowseModel::SortMode::Name, false);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        const int g = m.groupCount() - 1;
        QCOMPARE(m.entryAt(g, 0).name, QStringLiteral("img1.png"));
        QCOMPARE(m.entryAt(g, 1).name, QStringLiteral("img2.png"));
        QCOMPARE(m.entryAt(g, 2).name, QStringLiteral("img10.png"));   // 数字感知：10 在 2 之后
    }

    void searchNoMatchGoesEmpty() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        writePng(QDir(tmp.path()).filePath("harbour.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        m.setSearch(QStringLiteral("zzz-no-match"));
        QCOMPARE(m.state(), BrowseModel::State::Empty);
        QCOMPARE(m.groupCount(), 0);
        m.setSearch(QString());   // 清空搜索 → 恢复 Ready
        QCOMPARE(m.state(), BrowseModel::State::Ready);
    }

    void rapidSwitchKeepsLastDirectory() {
        QTemporaryDir a, b; QVERIFY(a.isValid()); QVERIFY(b.isValid());
        writePng(QDir(a.path()).filePath("a.png"), 10, 10);
        writePng(QDir(b.path()).filePath("b1.png"), 10, 10);
        writePng(QDir(b.path()).filePath("b2.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(a.path());
        m.setDirectory(b.path());   // 立刻切到 b，作废 a 的扫描
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.currentDir(), b.path());
        QCOMPARE(m.totalImages(), 2);   // b 的两张；a 的过期结果被丢弃
    }

    // ---- F21 片3 · 归档模式(设计 §4.2) ----

    // 纯函数矩阵(无 libarchive 依赖):扁平/多级/同名前缀/仅根/空目录链。
    void buildArchiveTreePureMatrix() {
        auto e = [](int id, const char* dp) {
            ArchiveBrowseEntry b; b.id = id;
            b.displayPath = QString::fromUtf8(dp);
            return b;
        };
        // 仅根图片:无子目录。
        auto root = BrowseModel::buildArchiveTree({e(0, "a.jpg"), e(1, "b.jpg")});
        QCOMPARE(root.imageCount, 2);
        QVERIFY(root.dirs.isEmpty());
        // 多级 + 同名前缀(a vs ab 不得串门)+ 深层中间目录(无直属图片)。
        auto t = BrowseModel::buildArchiveTree({
            e(0, "a/1.jpg"), e(1, "ab/2.jpg"), e(2, "a/x/y/3.jpg"),
            e(3, "root.jpg"),
        });
        QCOMPARE(t.imageCount, 1);            // root.jpg
        QCOMPARE(t.dirs.size(), 2);           // a, ab(名序)
        QCOMPARE(t.dirs[0].name, QStringLiteral("a"));
        QCOMPARE(t.dirs[0].imageCount, 1);
        QCOMPARE(t.dirs[0].dirs.size(), 1);   // a/x
        QCOMPARE(t.dirs[0].dirs[0].imageCount, 0);   // 中间目录零直属
        QCOMPARE(t.dirs[0].dirs[0].dirs[0].relPath, QStringLiteral("a/x/y"));
        QCOMPARE(t.dirs[0].dirs[0].dirs[0].imageCount, 1);
        QCOMPARE(t.dirs[1].name, QStringLiteral("ab"));
        // 数字感知名序:ch2 在 ch10 前。
        auto n = BrowseModel::buildArchiveTree({e(0, "ch10/a.jpg"), e(1, "ch2/b.jpg")});
        QCOMPARE(n.dirs[0].name, QStringLiteral("ch2"));
    }

    void enterArchiveLoadsTreeEntriesAndDefaults() {
        REQUIRE_LIBARCHIVE();
#ifdef JANUS_TEST_HAS_LIBARCHIVE
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString zip = QDir(tmp.path()).filePath("comic.cbz");
        QVERIFY(writeZip(zip, {
            {QByteArray("ch01/001.jpg"), QByteArray("aa")},
            {QByteArray("ch01/002.jpg"), QByteArray("bb")},
            {QByteArray("ch02/001.jpg"), QByteArray("cc")},
            {QByteArray("cover.png"), QByteArray("pp")},
            {QByteArray("readme.txt"), QByteArray("tt")},
        }));
        BrowseModel m(m_ctx->imageSources());
        // 磁盘态先设非默认视图,验证 Disk→Archive 快照/归档默认。
        m.setSort(BrowseModel::SortMode::Size, true);
        m.setGroupMode(BrowseModel::GroupMode::Date);
        m.setSearch(QStringLiteral("keepme"));
        QSignalSpy prog(&m, &BrowseModel::archiveLoadProgress);
        m.enterArchive(zip);
        QVERIFY(m.isArchiveMode());
        QCOMPARE(m.state(), BrowseModel::State::Loading);
        QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Ready, 15000);
        // 归档默认视图:Name 升序 · Name 分组 · 搜索清空。
        QCOMPARE(m.sortMode(), BrowseModel::SortMode::Name);
        QVERIFY(!m.sortDescending());
        QCOMPARE(m.groupMode(), BrowseModel::GroupMode::Name);
        QVERIFY(m.search().isEmpty());
        // 根视图:2 个虚拟目录 + 1 张直属图片;全包统计 4。
        QCOMPARE(m.totalFolders(), 2);
        QCOMPARE(m.totalImages(), 1);
        QCOMPARE(m.archiveTotalImages(), 4);
        QVERIFY(m.archiveTotalBytes() > 0);
        QVERIFY(m.archiveFileBytes() > 0);
        QCOMPARE(m.archiveDisplayName(), QStringLiteral("comic.cbz"));
        QVERIFY(prog.count() >= 1);           // 进度至少终值一发
        // 条目面:虚拟目录 kind/isFolder;图片 name=原名、naturalId 有值。
        const auto& folderEntry = m.entryAt(0, 0);
        QCOMPARE(folderEntry.kind, BrowseModel::Kind::ArchiveDir);
        QVERIFY(folderEntry.isFolder);
        bool sawCover = false;
        for (int g = 0; g < m.groupCount(); ++g)
            for (int r = 0; r < m.itemCount(g); ++r) {
                const auto& e = m.entryAt(g, r);
                if (e.kind == BrowseModel::Kind::Image
                    || e.kind == BrowseModel::Kind::Gif) {
                    QCOMPARE(e.name, QStringLiteral("cover.png"));
                    QVERIFY(e.naturalId >= 0);
                    QVERIFY(QFileInfo::exists(e.path));   // 真实临时文件
                    sawCover = true;
                }
            }
        QVERIFY(sawCover);
        // 树结构。
        QCOMPARE(m.archiveTree().dirs.size(), 2);
        QCOMPARE(m.archiveTree().imageCount, 1);
#endif
    }

    void archiveInnerDirNavigationAndLeaveRestores() {
        REQUIRE_LIBARCHIVE();
#ifdef JANUS_TEST_HAS_LIBARCHIVE
        QTemporaryDir disk; QVERIFY(disk.isValid());
        writePng(QDir(disk.path()).filePath("d.png"), 8, 8);
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString zip = QDir(tmp.path()).filePath("m.zip");
        QVERIFY(writeZip(zip, {
            {QByteArray("ch01/001.jpg"), QByteArray("aa")},
            {QByteArray("ch01/002.jpg"), QByteArray("bb")},
            {QByteArray("root.jpg"), QByteArray("rr")},
        }));
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(disk.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        m.setSort(BrowseModel::SortMode::Type, true);
        m.setSearch(QStringLiteral("d"));

        m.enterArchive(zip);
        QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Ready, 15000);
        QCOMPARE(m.totalImages(), 1);         // 根:root.jpg
        m.setArchiveInnerDir(QStringLiteral("ch01"));
        QCOMPARE(m.archiveInnerDir(), QStringLiteral("ch01"));
        QCOMPARE(m.totalImages(), 2);
        QCOMPARE(m.totalFolders(), 0);
        m.setArchiveInnerDir(QString());      // 回根
        QCOMPARE(m.totalImages(), 1);

        m.leaveArchive();                      // 回磁盘 + 恢复快照
        QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Ready, 15000);
        QVERIFY(!m.isArchiveMode());
        QCOMPARE(m.currentDir(), disk.path());
        QCOMPARE(m.sortMode(), BrowseModel::SortMode::Type);
        QVERIFY(m.sortDescending());
        QCOMPARE(m.search(), QStringLiteral("d"));
#endif
    }

    void diskScanCollectsArchiveEntriesAndCounts() {
        REQUIRE_LIBARCHIVE();
#ifdef JANUS_TEST_HAS_LIBARCHIVE
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir("realdir"));
        writePng(d.filePath("pic.png"), 8, 8);
        { QFile f(d.filePath("comic.cbz"));                 // 假字节即可(扫描只看后缀)
          QVERIFY(f.open(QIODevice::WriteOnly)); f.write("zipzip"); }
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.totalFolders(), 1);                       // 压缩包不算文件夹
        QCOMPARE(m.totalArchives(), 1);
        QCOMPARE(m.totalImages(), 1);
        bool sawArchive = false;
        for (int g = 0; g < m.groupCount(); ++g)
            for (int r = 0; r < m.itemCount(g); ++r) {
                const auto& e = m.entryAt(g, r);
                if (e.kind == BrowseModel::Kind::Archive) {
                    QVERIFY(e.isFolder);                     // 可进入不可解码
                    QCOMPARE(e.name, QStringLiteral("comic.cbz"));
                    sawArchive = true;
                }
            }
        QVERIFY(sawArchive);
#endif
    }

    // 交叉序列(设计 §4.2 状态机六条)。
    void crossSourceSequences() {
        REQUIRE_LIBARCHIVE();
#ifdef JANUS_TEST_HAS_LIBARCHIVE
        QTemporaryDir disk; QVERIFY(disk.isValid());
        writePng(QDir(disk.path()).filePath("d1.png"), 8, 8);
        writePng(QDir(disk.path()).filePath("d2.png"), 8, 8);
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString big = QDir(tmp.path()).filePath("big.zip");
        QVERIFY(writeZip(big, bigZipItems(400)));
        const QString smallZip = QDir(tmp.path()).filePath("small.zip");
        QVERIFY(writeZip(smallZip, {{QByteArray("only.jpg"), QByteArray("x")}}));

        // ① 磁盘扫描在飞 → enterArchive:旧磁盘结果不得覆盖归档视图。
        {
            BrowseModel m(m_ctx->imageSources());
            m.setDirectory(disk.path());
            m.enterArchive(smallZip);          // 不等磁盘完成
            QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Ready, 15000);
            QVERIFY(m.isArchiveMode());
            QCOMPARE(m.archiveTotalImages(), 1);
            QTest::qWait(80);                  // 磁盘旧回投若穿透会改状态
            QVERIFY(m.isArchiveMode());
            QCOMPARE(m.totalImages(), 1);
        }
        // ② 归档 Loading 中 setDirectory:隐式退出,磁盘胜出,旧归档不穿透。
        {
            const QSet<QString> beforeRoot = browseRootDirs();
            BrowseModel m(m_ctx->imageSources());
            m.enterArchive(big);
            QCOMPARE(m.state(), BrowseModel::State::Loading);
            m.setDirectory(disk.path());
            QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Ready, 15000);
            QVERIFY(!m.isArchiveMode());
            QCOMPARE(m.totalImages(), 2);
            // 片3 复核低2:等旧归档 worker 真正收尾(目录消失=完成屏障),
            // 期间与之后磁盘视图均不得被旧 finished 污染。
            QTRY_VERIFY_WITH_TIMEOUT((browseRootDirs() - beforeRoot).isEmpty(),
                                     15000);
            QVERIFY(!m.isArchiveMode());       // 旧归档 finished 不得复活
            QCOMPARE(m.totalImages(), 2);
        }
        // ③ A→B 换档 latest-wins + 原磁盘快照经换档后仍恢复(片3 复核低1:
        // 「每次 enterArchive 都覆盖快照」的坏实现会在此丢磁盘视图设置)。
        {
            BrowseModel m(m_ctx->imageSources());
            m.setDirectory(disk.path());
            QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
            m.setSort(BrowseModel::SortMode::Size, true);   // 非默认磁盘视图
            m.enterArchive(big);
            m.enterArchive(smallZip);
            QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Ready, 15000);
            QCOMPARE(m.archiveDisplayName(), QStringLiteral("small.zip"));
            QCOMPARE(m.archiveTotalImages(), 1);
            m.leaveArchive();
            QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Ready, 15000);
            QCOMPARE(m.sortMode(), BrowseModel::SortMode::Size);
            QVERIFY(m.sortDescending());       // A→A 保留原快照,退出恢复
        }
        // ④ Loading 中 leaveArchive:取消抽取,回磁盘。
        {
            BrowseModel m(m_ctx->imageSources());
            m.setDirectory(disk.path());
            QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
            m.enterArchive(big);
            QCOMPARE(m.state(), BrowseModel::State::Loading);
            m.leaveArchive();
            QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Ready, 15000);
            QVERIFY(!m.isArchiveMode());
            QCOMPARE(m.totalImages(), 2);
        }
        // ⑤ Loading/Error 态 setArchiveInnerDir no-op。
        {
            BrowseModel m(m_ctx->imageSources());
            m.enterArchive(big);
            m.setArchiveInnerDir(QStringLiteral("bulk"));
            QCOMPARE(m.archiveInnerDir(), QString());       // Loading no-op
            m.enterArchive(QDir(tmp.path()).filePath("nope.zip"));   // 不存在
            QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Error, 15000);
            m.setArchiveInnerDir(QStringLiteral("bulk"));
            QCOMPARE(m.archiveInnerDir(), QString());       // Error no-op
        }
#endif
    }

    void archiveErrorSurfacesTypedText() {
        REQUIRE_LIBARCHIVE();
#ifdef JANUS_TEST_HAS_LIBARCHIVE
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString fake = QDir(tmp.path()).filePath("fake.zip");
        { QFile f(fake); QVERIFY(f.open(QIODevice::WriteOnly));
          f.write("this is not a zip"); }
        BrowseModel m(m_ctx->imageSources());
        QString detail;
        connect(&m, &BrowseModel::stateChanged, &m,
                [&detail](BrowseModel::State s, const QString& d) {
                    if (s == BrowseModel::State::Error) detail = d;
                });
        m.enterArchive(fake);
        QTRY_COMPARE_WITH_TIMEOUT(m.state(), BrowseModel::State::Error, 15000);
        QVERIFY2(detail.contains(QStringLiteral("无法读取")), qPrintable(detail));
        QVERIFY(m.isArchiveMode());            // 错误态仍在归档模式(arcbar 可关)
#endif
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(BrowseModel, BrowseModelTest)
#include "BrowseModelTest.moc"
