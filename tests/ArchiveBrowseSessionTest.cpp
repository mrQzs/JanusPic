// F21 浏览器工作台 片1:ArchiveBrowseSession 导出会话 TDD(设计 §4.1/§5 片1)。
// 全离线:zip fixture 用 libarchive write API 现生成(ArchiveExtractorTest 先例);
// 断言:自然序/字段面/分隔符归一化/mtime 透出/进度计数/close·析构在飞安全
// (task-owned shared state,目录随 worker 退出消失)/换档 epoch 隔离/错误分型。
#include "janus/core/ArchiveBrowseSession.h"

#include <QtTest>
#include <QDir>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <archive.h>
#include <archive_entry.h>

using namespace janus::core;
using namespace Qt::StringLiterals;

namespace {

struct ZipItem {
    QByteArray name;
    QByteArray data;
    qint64     mtime = 0;   // 0 = 不设
};

bool writeZip(const QString& zipPath, const QVector<ZipItem>& items) {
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
        if (it.mtime > 0) archive_entry_set_mtime(e, it.mtime, 0);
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

QStringList kImgExts() {
    return {u"jpg"_s, u"jpeg"_s, u"png"_s, u"webp"_s};
}

// 会话临时目录父根(实现约定,测试以差集观察目录生灭)。
QString browseRoot() {
    return QDir(QDir::tempPath()).absoluteFilePath(u"JanusPic/browse"_s);
}

QSet<QString> rootDirs() {
    QSet<QString> s;
    const QDir root(browseRoot());
    for (const QFileInfo& fi :
         root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        s.insert(fi.absoluteFilePath());
    return s;
}

}  // namespace

class ArchiveBrowseSessionTest : public QObject {
    Q_OBJECT
private slots:
    void staticProbesForwarded();
    void naturalOrderAndFieldsAfterFinish();
    void mixedSeparatorsNormalized();
    void mtimeSurfacedFromArchive();
    void progressCountsMaterializedImages();
    void closeReleasesTempDirEventually();
    void destructWhileInFlightIsSafeAndCleans();
    void reopenSwitchesToNewArchiveLatestWins();
    void notAnArchiveReportsStatus();
    void deferredCleanupRetries();
    void progressSlotReentrantCloseIsSafe();
    void deferredRegistryRejectsOutsideBrowseRoot();
};

void ArchiveBrowseSessionTest::staticProbesForwarded() {
    QVERIFY(ArchiveBrowseSession::archiveExtensions().contains(u"cbz"_s));
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"a.zip"_s);
    QVERIFY(writeZip(zip, {{QByteArray("x.jpg"), QByteArray("d"), 0}}));
    QVERIFY(ArchiveBrowseSession::isArchivePath(zip));
    QVERIFY(!ArchiveBrowseSession::isArchivePath(tmp.path() + u"/nope.txt"_s));
}

void ArchiveBrowseSessionTest::naturalOrderAndFieldsAfterFinish() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"comic.cbz"_s);
    // 物理序故意乱放:自然序 ch01/001,002 → ch02/001 → cover(QCollator numeric;
    // 纯 ASCII 目录名免 locale 歧义——CJK 排序位置属引擎契约,不在此测)。
    QVERIFY(writeZip(zip, {
        {QByteArray("ch02/001.jpg"), QByteArray("cc"), 0},
        {QByteArray("cover.png"), QByteArray("p"), 0},
        {QByteArray("ch01/002.jpg"), QByteArray("bb"), 0},
        {QByteArray("readme.txt"), QByteArray("t"), 0},      // 非图:不出现
        {QByteArray("ch01/001.jpg"), QByteArray("aa"), 0},
    }));

    ArchiveBrowseSession s(kImgExts());
    QSignalSpy fin(&s, &ArchiveBrowseSession::finished);
    s.open(zip);
    QVERIFY(s.isLoading());
    QVERIFY(s.entries().isEmpty());          // loading 期为空(引擎契约)
    QTRY_VERIFY_WITH_TIMEOUT(fin.count() >= 1, 15000);
    QVERIFY(!s.isLoading());
    QCOMPARE(s.status(), ArchiveBrowseStatus::Ok);
    QCOMPARE(s.archivePath(), zip);
    QVERIFY(s.archiveFileBytes() > 0);

    const auto es = s.entries();
    QCOMPARE(es.size(), 4);                  // 图片 4,txt 被过滤
    QStringList dp;
    for (const auto& e : es) dp << e.displayPath;
    QCOMPARE(dp, QStringList({u"ch01/001.jpg"_s, u"ch01/002.jpg"_s,
                              u"ch02/001.jpg"_s, u"cover.png"_s}));
    for (int i = 0; i < es.size(); ++i) {
        QCOMPARE(es[i].id, i);               // id = 自然序下标
        QVERIFY2(QFileInfo::exists(es[i].tempFilePath),
                 qPrintable(es[i].tempFilePath));
        QVERIFY(es[i].bytes > 0);            // actualSize 口径
        QVERIFY(!es[i].suffix.isEmpty());
    }
    QVERIFY(es[0].tempFilePath.startsWith(browseRoot()));   // 统一父根约定
}

void ArchiveBrowseSessionTest::mixedSeparatorsNormalized() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"m.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("ch\\001.jpg"), QByteArray("a"), 0},    // 反斜杠条目名
        {QByteArray("ch/002.jpg"),  QByteArray("b"), 0},
    }));
    ArchiveBrowseSession s(kImgExts());
    QSignalSpy fin(&s, &ArchiveBrowseSession::finished);
    s.open(zip);
    QTRY_VERIFY_WITH_TIMEOUT(fin.count() >= 1, 15000);
    QCOMPARE(s.status(), ArchiveBrowseStatus::Ok);
    const auto es = s.entries();
    QCOMPARE(es.size(), 2);
    // 导出边界归一化(设计 §3.5):两条同落 ch/ 层级。
    QCOMPARE(es[0].displayPath, u"ch/001.jpg"_s);
    QCOMPARE(es[1].displayPath, u"ch/002.jpg"_s);
}

void ArchiveBrowseSessionTest::mtimeSurfacedFromArchive() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"t.zip"_s);
    const qint64 stamp = 1234567890;
    QVERIFY(writeZip(zip, {{QByteArray("a.jpg"), QByteArray("x"), stamp}}));
    ArchiveBrowseSession s(kImgExts());
    QSignalSpy fin(&s, &ArchiveBrowseSession::finished);
    s.open(zip);
    QTRY_VERIFY_WITH_TIMEOUT(fin.count() >= 1, 15000);
    QCOMPARE(s.entries().size(), 1);
    QCOMPARE(s.entries()[0].mtimeSecs, stamp);   // §3.6 additive 透出
}

void ArchiveBrowseSessionTest::progressCountsMaterializedImages() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"p.zip"_s);
    QVector<ZipItem> items;
    for (int i = 0; i < 12; ++i)
        items << ZipItem{QByteArray("img") + QByteArray::number(i) + ".jpg",
                         QByteArray("dat"), 0};
    QVERIFY(writeZip(zip, items));
    ArchiveBrowseSession s(kImgExts());
    QSignalSpy prog(&s, &ArchiveBrowseSession::progress);
    QSignalSpy fin(&s, &ArchiveBrowseSession::finished);
    s.open(zip);
    QTRY_VERIFY_WITH_TIMEOUT(fin.count() >= 1, 15000);
    QVERIFY(prog.count() >= 1);
    QCOMPARE(prog.last().at(0).toInt(), 12);     // 终值 = 图片数(「已抽取 n 张」)
}

void ArchiveBrowseSessionTest::closeReleasesTempDirEventually() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"c.zip"_s);
    QVERIFY(writeZip(zip, {{QByteArray("a.jpg"), QByteArray("x"), 0}}));
    ArchiveBrowseSession s(kImgExts());
    QSignalSpy fin(&s, &ArchiveBrowseSession::finished);
    s.open(zip);
    QTRY_VERIFY_WITH_TIMEOUT(fin.count() >= 1, 15000);
    QCOMPARE(s.status(), ArchiveBrowseStatus::Ok);
    const QString dir = QFileInfo(s.entries()[0].tempFilePath).absolutePath();
    QVERIFY(QFileInfo::exists(dir));
    s.close();
    QVERIFY(s.entries().isEmpty());              // close 即不可见
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(dir), 15000);   // 目录最终消失
}

void ArchiveBrowseSessionTest::destructWhileInFlightIsSafeAndCleans() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"big.zip"_s);
    // 片1 复核低3:2000×8KB(解压+落盘+重命名 2000 文件)保证跨过析构点仍
    // 在飞;泄漏断言用**本次新增目录的精确差集**,不受并行测试父根增删干扰。
    QVector<ZipItem> items;
    for (int i = 0; i < 2000; ++i)
        items << ZipItem{QByteArray("d/img") + QByteArray::number(i) + ".jpg",
                         QByteArray(8192, 'x'), 0};
    QVERIFY(writeZip(zip, items));

    const QSet<QString> before = rootDirs();
    QString created;
    {
        ArchiveBrowseSession s(kImgExts());
        s.open(zip);
        QTRY_VERIFY_WITH_TIMEOUT(!(rootDirs() - before).isEmpty(), 15000);
        const QSet<QString> fresh = rootDirs() - before;
        QCOMPARE(fresh.size(), 1);
        created = *fresh.begin();
    }   // 在飞析构:GUI 不等 worker,worker 持股目录、退出时删除
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(created), 15000);
}

void ArchiveBrowseSessionTest::reopenSwitchesToNewArchiveLatestWins() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zipA = QDir(tmp.path()).absoluteFilePath(u"a.zip"_s);
    const QString zipB = QDir(tmp.path()).absoluteFilePath(u"b.zip"_s);
    QVector<ZipItem> big;
    for (int i = 0; i < 300; ++i)
        big << ZipItem{QByteArray("a") + QByteArray::number(i) + ".jpg",
                       QByteArray(4096, 'a'), 0};
    QVERIFY(writeZip(zipA, big));
    QVERIFY(writeZip(zipB, {{QByteArray("only.jpg"), QByteArray("b"), 0}}));

    const QSet<QString> before = rootDirs();
    ArchiveBrowseSession s(kImgExts());
    QSignalSpy fin(&s, &ArchiveBrowseSession::finished);
    s.open(zipA);
    s.open(zipB);                                // A 在飞即换 B:latest-wins
    QTRY_VERIFY_WITH_TIMEOUT(fin.count() >= 1, 15000);
    QCOMPARE(s.archivePath(), zipB);             // 旧档 finished 不得穿透(epoch)
    QCOMPARE(s.status(), ArchiveBrowseStatus::Ok);
    QCOMPARE(s.entries().size(), 1);
    QCOMPARE(s.entries()[0].displayPath, u"only.jpg"_s);
    // B 的目录在;A 的目录随其 worker 退出消失(片1 复核低3:精确差集断言,
    // 最终新增目录只剩 B 一个)。
    const QString bDir = QFileInfo(s.entries()[0].tempFilePath).absolutePath();
    QVERIFY(QFileInfo::exists(bDir));
    QTRY_VERIFY_WITH_TIMEOUT((rootDirs() - before) == QSet<QString>{bDir}, 15000);
}

void ArchiveBrowseSessionTest::notAnArchiveReportsStatus() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString fake = QDir(tmp.path()).absoluteFilePath(u"fake.zip"_s);
    { QFile f(fake); QVERIFY(f.open(QIODevice::WriteOnly));
      QVERIFY(f.write("just text, not a zip at all") > 0); }
    ArchiveBrowseSession s(kImgExts());
    QSignalSpy fin(&s, &ArchiveBrowseSession::finished);
    s.open(fake);
    QTRY_VERIFY_WITH_TIMEOUT(fin.count() >= 1, 15000);
    QVERIFY(s.status() == ArchiveBrowseStatus::NotAnArchive
            || s.status() == ArchiveBrowseStatus::Corrupt);
    QVERIFY(s.entries().isEmpty());
}

void ArchiveBrowseSessionTest::deferredCleanupRetries() {
    // 进程级 registry(二审中1):登记的路径由下次 open/析构/显式重试删除。
    QDir().mkpath(browseRoot());
    const QString ghost =
        QDir(browseRoot()).absoluteFilePath(u"ghost-test-dir"_s);
    QVERIFY(QDir().mkpath(ghost));
    { QFile f(ghost + u"/x.bin"_s);
      QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
    ArchiveBrowseSession::registerDeferredCleanupForTest(ghost);
    QVERIFY(QFileInfo::exists(ghost));
    ArchiveBrowseSession::retryDeferredCleanup();
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(ghost), 5000);
}

void ArchiveBrowseSessionTest::progressSlotReentrantCloseIsSafe() {
    // 片1 复核中1:progress 直连槽内 close()——状态提交先于信号发射,重入
    // 后旧回调不得复活 entries/installed、不得再发 finished。
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"r.zip"_s);
    QVERIFY(writeZip(zip, {{QByteArray("a.jpg"), QByteArray("x"), 0}}));
    ArchiveBrowseSession s(kImgExts());
    QSignalSpy prog(&s, &ArchiveBrowseSession::progress);
    QSignalSpy fin(&s, &ArchiveBrowseSession::finished);
    connect(&s, &ArchiveBrowseSession::progress, &s, [&s]() { s.close(); });
    s.open(zip);
    QTRY_VERIFY_WITH_TIMEOUT(prog.count() >= 1, 15000);
    QTest::qWait(120);                       // 让潜在的伪 finished 走完队列
    QCOMPARE(fin.count(), 0);                // 重入 close 作废本结果
    QVERIFY(s.entries().isEmpty());          // 状态未复活
    QVERIFY(!s.isLoading());
}

void ArchiveBrowseSessionTest::deferredRegistryRejectsOutsideBrowseRoot() {
    // 片1 复核中2:deferred 通道是递归删除入口——browse 根外路径拒登记,
    // retryDeferredCleanup 绝不触碰(不删、不清空,原样留存)。
    QTemporaryDir victim; QVERIFY(victim.isValid());
    { QFile f(victim.path() + u"/keep.txt"_s);
      QVERIFY(f.open(QIODevice::WriteOnly)); f.write("keep"); }
    ArchiveBrowseSession::registerDeferredCleanupForTest(victim.path());
    ArchiveBrowseSession::retryDeferredCleanup();
    QVERIFY(QFileInfo::exists(victim.path() + u"/keep.txt"_s));   // 毫发无损
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ArchiveBrowseSession, ArchiveBrowseSessionTest)
#include "ArchiveBrowseSessionTest.moc"
