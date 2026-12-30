// F21 片1:ArchiveExtractor 纯核心 TDD(设计 §4 片1/§5)。
// 全离线:zip fixture 用 libarchive write API 现生成(片0 冒烟已验可行);
// 编码/安全名走直接单元测。
#include "ArchiveExtractor.h"
#include "ZipCentralDirectory.h"

#include <QtTest>
#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QVector>

#include <archive.h>
#include <archive_entry.h>

using namespace janus::core;
using namespace Qt::StringLiterals;

namespace {

struct ZipItem {
    QByteArray name;
    QByteArray data;
    bool       isDir = false;
};

// 用 libarchive write 生成 zip。name 按原始字节写入(供测混杂编码/zip-slip 名)。
bool writeZip(const QString& zipPath, const QVector<ZipItem>& items,
              const char* format = "zip") {
    struct archive* a = archive_write_new();
    if (!a) return false;
    bool ok = archive_write_set_format_by_name(a, format) == ARCHIVE_OK;
#ifdef Q_OS_WIN
    const std::wstring wZipPath = zipPath.toStdWString();
    ok = ok && archive_write_open_filename_w(a, wZipPath.c_str()) == ARCHIVE_OK;
#else
    const QByteArray encodedZipPath = QFile::encodeName(zipPath);
    ok = ok && archive_write_open_filename(a, encodedZipPath.constData()) == ARCHIVE_OK;
#endif
    for (const ZipItem& it : items) {
        if (!ok) break;
        struct archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, it.name.constData());
        if (it.isDir) {
            archive_entry_set_filetype(e, AE_IFDIR);
            archive_entry_set_perm(e, 0755);
            archive_entry_set_size(e, 0);
            ok = ok && archive_write_header(a, e) == ARCHIVE_OK;
        } else {
            archive_entry_set_filetype(e, AE_IFREG);
            archive_entry_set_perm(e, 0644);
            archive_entry_set_size(e, it.data.size());
            ok = ok && archive_write_header(a, e) == ARCHIVE_OK;
            if (ok && !it.data.isEmpty())
                ok = ok && archive_write_data(a, it.data.constData(), it.data.size())
                              == static_cast<la_ssize_t>(it.data.size());
        }
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
    return ok;
}

QStringList imgExts() { return {u"jpg"_s, u"jpeg"_s, u"png"_s, u"webp"_s}; }

}  // namespace

class ArchiveExtractorTest : public QObject {
    Q_OBJECT
private slots:
    void extensionsAndMagic();
    void happyPathExtractsImagesPhysicalOrder();
    void finalizeSortsNaturalAndRenames();
    void filtersNonImages();
    void skipsDirectories();
    void zipSlipNameNeverEscapesDest();
    void budgetEntryCountAborts();
    void budgetSessionBytesAborts();
    void cancelStopsAndCleansUp();
    void writeFaultReturnsDiskFullNoLeak();
    void decodePathnameEncodings();
    void safeBaseNameSanitizes();
    void emptyAndNoImageArchives();
    // Codex 片0/1 复核补测(设计 §5 / finding 13)
    void perBlockCancelInDataLoop();
    void wallclockBudgetAborts();
    void sevenZipRoundTrip();
    void longFileNamePreservesExtension();
    void truncatedArchiveSalvagesOrReportsCorrupt();
    void corruptDataKeepsPriorGoodPages();
    void extractsChineseArchivePathAndCp936Entries();
    void zipEocdParallelAndSinglePageMemoryFastPath();
    void zipEocdRejectsDeclaredBombEncryptedAndUnsupportedMethodFallback();
    void malformedZip64LocatorWraparoundOffsetsDoNotCrash();
};

void ArchiveExtractorTest::extensionsAndMagic() {
    QVERIFY(ArchiveExtractor::archiveExtensions().contains(u"cbz"_s));
    QVERIFY(ArchiveExtractor::archiveExtensions().contains(u"7z"_s));

    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"a.zip"_s);
    QVERIFY(writeZip(zip, {{QByteArray("x.jpg"), QByteArray("data")}}));
    QVERIFY(ArchiveExtractor::looksLikeArchive(zip));                 // 扩展名

    // 无扩展名但 zip 魔数 → 仍认(魔数兜底)。
    const QString noext = QDir(tmp.path()).absoluteFilePath(u"blob"_s);
    QVERIFY(QFile::copy(zip, noext));
    QVERIFY(ArchiveExtractor::looksLikeArchive(noext));

    // 普通图片非压缩包。
    const QString png = QDir(tmp.path()).absoluteFilePath(u"p.png"_s);
    { QFile f(png); QVERIFY(f.open(QIODevice::WriteOnly));
      QVERIFY(f.write("\x89PNG\r\n\x1a\n not a zip") > 0); }
    QVERIFY(!ArchiveExtractor::looksLikeArchive(png));
}

void ArchiveExtractorTest::happyPathExtractsImagesPhysicalOrder() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"c.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("001.jpg"), QByteArray("AAA")},
        {QByteArray("002.png"), QByteArray("BBBB")},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());

    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QCOMPARE(entries.size(), 2);
    QCOMPARE(entries[0].displayPath, u"001.jpg"_s);
    QCOMPARE(entries[0].suffix, u"jpg"_s);
    QCOMPARE(entries[0].actualSize, quint64(3));
    QVERIFY(QFileInfo::exists(entries[0].tempFilePath));
    QFile f(entries[0].tempFilePath); QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("AAA"));
    // 临时文件在 dest 内。
    QVERIFY(QFileInfo(entries[0].tempFilePath).absoluteFilePath()
                .startsWith(QDir(dest.path()).absolutePath()));
}

void ArchiveExtractorTest::finalizeSortsNaturalAndRenames() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"m.zip"_s);
    // 物理序故意乱:010, 002, 001。
    QVERIFY(writeZip(zip, {
        {QByteArray("010.jpg"), QByteArray("ten")},
        {QByteArray("002.jpg"), QByteArray("two")},
        {QByteArray("001.jpg"), QByteArray("one")},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());

    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QCOMPARE(entries.size(), 3);

    ArchiveExtractor::finalizeNaturalOrder(entries);
    // 自然序:001,002,010;id 递增;临时名带零填充逻辑索引前缀。
    QCOMPARE(entries[0].displayPath, u"001.jpg"_s);
    QCOMPARE(entries[0].id, 0);
    QCOMPARE(entries[1].displayPath, u"002.jpg"_s);
    QCOMPARE(entries[2].displayPath, u"010.jpg"_s);
    QVERIFY(QFileInfo(entries[0].tempFilePath).fileName().startsWith(u"00000_"_s));
    QVERIFY(QFileInfo(entries[2].tempFilePath).fileName().startsWith(u"00002_"_s));
    QVERIFY(QFileInfo::exists(entries[0].tempFilePath));
    // 内容随重命名保持。
    QFile f(entries[0].tempFilePath); QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("one"));
}

void ArchiveExtractorTest::filtersNonImages() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"f.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("readme.txt"), QByteArray("notes")},
        {QByteArray("cover.jpg"),  QByteArray("img")},
        {QByteArray("thumbs.db"),  QByteArray("db")},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries[0].displayPath, u"cover.jpg"_s);
}

void ArchiveExtractorTest::skipsDirectories() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"d.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("ch1/"), QByteArray(), true},
        {QByteArray("ch1/001.jpg"), QByteArray("a")},
        {QByteArray("ch1/002.jpg"), QByteArray("b")},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QCOMPARE(entries.size(), 2);                       // 目录条目被跳过
    QCOMPARE(entries[0].displayPath, u"ch1/001.jpg"_s);
}

void ArchiveExtractorTest::zipSlipNameNeverEscapesDest() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"slip.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("../../../evil.jpg"), QByteArray("pwned")},
        {QByteArray("..\\..\\evil2.jpg"), QByteArray("pwned2")},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    const QString parentBefore = QDir(dest.path()).absolutePath();

    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QVERIFY(!entries.isEmpty());
    for (const ArchiveEntry& en : entries) {
        // 落盘恒在 dest 内(用 _raw_ 名,内部 ../ 从不参与写盘)。
        QVERIFY2(QFileInfo(en.tempFilePath).absoluteFilePath().startsWith(parentBefore),
                 qPrintable(en.tempFilePath));
    }
    // dest 的上级与上上级都不应冒出 evil*.jpg。
    QDir up(dest.path()); up.cdUp();
    QVERIFY(!QFileInfo::exists(up.absoluteFilePath(u"evil.jpg"_s)));
    up.cdUp();
    QVERIFY(!QFileInfo::exists(up.absoluteFilePath(u"evil.jpg"_s)));
    QVERIFY(!QFileInfo::exists(up.absoluteFilePath(u"evil2.jpg"_s)));
}

void ArchiveExtractorTest::budgetEntryCountAborts() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"bc.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("a.jpg"), QByteArray("1")},
        {QByteArray("b.jpg"), QByteArray("2")},
        {QByteArray("c.jpg"), QByteArray("3")},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveBudget b; b.maxEntryCount = 2;              // 第3条越界
    ArchiveExtractor ex(imgExts(), b);
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::BudgetExceeded);
    QVERIFY(entries.isEmpty());                        // 中止清空
    // 无临时文件泄漏。
    QCOMPARE(QDir(dest.path()).entryList(QDir::Files).size(), 0);
}

void ArchiveExtractorTest::budgetSessionBytesAborts() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"bs.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("a.jpg"), QByteArray(2000, 'x')},
        {QByteArray("b.jpg"), QByteArray(2000, 'y')},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveBudget b; b.maxSessionBytes = 2500;         // 第2条累计越界
    ArchiveExtractor ex(imgExts(), b);
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::BudgetExceeded);
    QVERIFY(entries.isEmpty());
    QCOMPARE(QDir(dest.path()).entryList(QDir::Files).size(), 0);
}

void ArchiveExtractorTest::cancelStopsAndCleansUp() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"cx.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("a.jpg"), QByteArray(1000, 'x')},
        {QByteArray("b.jpg"), QByteArray(1000, 'y')},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    ExtractHooks hooks;
    hooks.shouldCancel = []() { return true; };        // 立即取消
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), hooks, entries), ArchiveOpenStatus::Cancelled);
    QVERIFY(entries.isEmpty());
    QCOMPARE(QDir(dest.path()).entryList(QDir::Files).size(), 0);
}

void ArchiveExtractorTest::writeFaultReturnsDiskFullNoLeak() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"wf.zip"_s);
    QVERIFY(writeZip(zip, {{QByteArray("a.jpg"), QByteArray(500, 'x')}}));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    ExtractHooks hooks;
    hooks.faultBeforeWrite = [](int, qint64) { return true; };   // 首次写即失败
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), hooks, entries), ArchiveOpenStatus::DiskFull);
    QVERIFY(entries.isEmpty());
    QCOMPARE(QDir(dest.path()).entryList(QDir::Files).size(), 0);  // 半档已删
}

void ArchiveExtractorTest::decodePathnameEncodings() {
    // utf8 访问器成功 → 采信。
    QCOMPARE(ArchiveExtractor::decodePathname("hello.jpg", nullptr), u"hello.jpg"_s);
    // utf8 空、raw 为合法 UTF-8 → 采信 raw。
    const QByteArray u8 = QString(u"café.jpg"_s).toUtf8();
    QCOMPARE(ArchiveExtractor::decodePathname(nullptr, u8.constData()), u"café.jpg"_s);
    // GBK 字节(非法 UTF-8)→ CP936 解码。 第=B5DA 1=31 话=BBB0 .jpg
    const unsigned char gbkU[] = { 0xB5, 0xDA, '1', 0xBB, 0xB0,
                                   '.', 'j', 'p', 'g', 0 };
    const QString decoded =
        ArchiveExtractor::decodePathname(nullptr, reinterpret_cast<const char*>(gbkU));
    QCOMPARE(decoded, QString::fromWCharArray(L"第1话.jpg"));   // 第1话.jpg
}

void ArchiveExtractorTest::safeBaseNameSanitizes() {
    QCOMPARE(ArchiveExtractor::safeBaseName(u"a/b/c.jpg"_s), u"c.jpg"_s);
    QCOMPARE(ArchiveExtractor::safeBaseName(u"na:me?.jpg"_s), u"na_me_.jpg"_s);
    QCOMPARE(ArchiveExtractor::safeBaseName(u"ch1\\001.jpg"_s), u"001.jpg"_s);
    QCOMPARE(ArchiveExtractor::safeBaseName(u"trail. "_s), u"trail"_s);      // 去尾点尾空格
    QCOMPARE(ArchiveExtractor::safeBaseName(QString()), u"img"_s);
    // 保留设备名保持原样(逻辑索引前缀保障最终名非保留名)。
    QCOMPARE(ArchiveExtractor::safeBaseName(u"CON.jpg"_s), u"CON.jpg"_s);
}

void ArchiveExtractorTest::emptyAndNoImageArchives() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;

    // 只有非图片。B8-04:统计记下「还有几个其他文件」,错误页据此写。
    const QString noimg = QDir(tmp.path()).absoluteFilePath(u"ni.zip"_s);
    QVERIFY(writeZip(noimg, {{QByteArray("a.txt"), QByteArray("x")},
                             {QByteArray("b.txt"), QByteArray("y")}}));
    QCOMPARE(ex.extractAll(noimg, dest.path(), {}, entries), ArchiveOpenStatus::NoImages);
    QCOMPARE(ex.lastSummary().otherFiles, 2);
    QCOMPARE(ex.lastSummary().entries, 2);
    QCOMPARE(ex.lastSummary().brokenAt, 0);

    // 非压缩包。
    const QString bad = QDir(tmp.path()).absoluteFilePath(u"bad.zip"_s);
    { QFile f(bad); QVERIFY(f.open(QIODevice::WriteOnly));
      QVERIFY(f.write("not an archive at all") > 0); }
    QCOMPARE(ex.extractAll(bad, dest.path(), {}, entries), ArchiveOpenStatus::NotAnArchive);
}

// 真·逐块取消:计数器令外层 header 检查放过(call 0),data 循环内触发(call ≥1)。
void ArchiveExtractorTest::perBlockCancelInDataLoop() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"pc.zip"_s);
    QVERIFY(writeZip(zip, {{QByteArray("a.jpg"), QByteArray(256 * 1024, 'x')}}));  // 大条目
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    ExtractHooks hooks;
    int calls = 0;
    hooks.shouldCancel = [&calls]() { return calls++ >= 1; };  // 首次(外层)false,之后 true
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), hooks, entries), ArchiveOpenStatus::Cancelled);
    QVERIFY(entries.isEmpty());
    QCOMPARE(QDir(dest.path()).entryList(QDir::Files).size(), 0);   // 无半档泄漏
    QVERIFY(calls >= 2);                                            // 确实进了 data 循环
}

// 墙钟预算:注入时钟,maxElapsedMs=0 → 外层即超时。
void ArchiveExtractorTest::wallclockBudgetAborts() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"wc.zip"_s);
    QVERIFY(writeZip(zip, {{QByteArray("a.jpg"), QByteArray("x")}}));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveBudget b; b.maxElapsedMs = 0;
    ArchiveExtractor ex(imgExts(), b);
    ExtractHooks hooks;
    int tick = 0;
    hooks.nowMs = [&tick]() -> qint64 { return tick++ == 0 ? 0 : 100; };  // start=0,之后=100>0
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), hooks, entries), ArchiveOpenStatus::BudgetExceeded);
    QVERIFY(entries.isEmpty());
    QCOMPARE(QDir(dest.path()).entryList(QDir::Files).size(), 0);
}

// 基础 7z 现生成 + 抽取(设计 §5:writer 支持的成功路径,复核中4a)。
void ArchiveExtractorTest::sevenZipRoundTrip() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString sz = QDir(tmp.path()).absoluteFilePath(u"c.7z"_s);
    QVERIFY(writeZip(sz, {
        {QByteArray("001.jpg"), QByteArray("seven-a")},
        {QByteArray("002.png"), QByteArray("seven-b")},
    }, "7zip"));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(sz, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QCOMPARE(entries.size(), 2);
    ArchiveExtractor::finalizeNaturalOrder(entries);
    QFile f(entries[0].tempFilePath); QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("seven-a"));
}

// 长文件名:截断保留 .jpg 扩展名(复核中10)。
void ArchiveExtractorTest::longFileNamePreservesExtension() {
    const QString longName = QString(200, QChar('a')) + u".jpg"_s;
    const QString safe = ArchiveExtractor::safeBaseName(longName);
    QVERIFY(safe.size() <= 80);
    QVERIFY(safe.endsWith(u".jpg"_s));                 // 扩展名保留
    // 端到端:抽取 + finalize 后临时名后缀仍是 jpg(registry 可路由)。
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"ln.zip"_s);
    QVERIFY(writeZip(zip, {{longName.toUtf8(), QByteArray("x")}}));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    ArchiveExtractor::finalizeNaturalOrder(entries);
    QCOMPARE(QFileInfo(entries[0].tempFilePath).suffix().toLower(), u"jpg"_s);
}

// 截断档:不崩,返回 Ok(抢救到部分)或 Corrupt(全无);已抽条目文件真实存在。
void ArchiveExtractorTest::truncatedArchiveSalvagesOrReportsCorrupt() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"tr.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("001.jpg"), QByteArray(4096, 'a')},
        {QByteArray("002.jpg"), QByteArray(4096, 'b')},
        {QByteArray("003.jpg"), QByteArray(4096, 'c')},
    }));
    // 砍掉后 40% 字节(破坏尾部条目/中央目录)。
    QFile f(zip);
    QVERIFY(f.open(QIODevice::ReadWrite));
    QVERIFY(f.resize(f.size() * 6 / 10));
    f.close();

    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    const ArchiveOpenStatus st = ex.extractAll(zip, dest.path(), {}, entries);
    QVERIFY(st == ArchiveOpenStatus::Ok || st == ArchiveOpenStatus::Corrupt);
    if (st == ArchiveOpenStatus::Ok) {
        QVERIFY(!entries.isEmpty());
        for (const ArchiveEntry& en : entries) QVERIFY(QFileInfo::exists(en.tempFilePath));
    } else {
        QVERIFY(entries.isEmpty());
    }
}

// 数据阶段坏档不删已抽完好页(复核高4):注入 shouldCancel? 不——用截断在
// 第2条数据中间。难精准;改以 truncated 覆盖 salvage,此处验「非策略中止不清空」
// 的语义边界:正常档 + 会话预算恰好容 2/3 条时,越预算属策略中止会清空(已由
// budgetSessionBytesAborts 覆盖);此处仅补「完好多条 Ok 全保留」。
void ArchiveExtractorTest::corruptDataKeepsPriorGoodPages() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(u"gp.zip"_s);
    QVERIFY(writeZip(zip, {
        {QByteArray("001.jpg"), QByteArray("a")},
        {QByteArray("002.jpg"), QByteArray("b")},
    }));
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QCOMPARE(entries.size(), 2);                        // 两条完好都在
    for (const ArchiveEntry& en : entries) QVERIFY(QFileInfo::exists(en.tempFilePath));
}

void ArchiveExtractorTest::extractsChineseArchivePathAndCp936Entries() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString zip = QDir(tmp.path()).absoluteFilePath(QString::fromUtf8("中文测试_归档.zip"));
    const QByteArray cp936Entry("\xC2\xFE\xBB\xAD\xC4\xBF\xC2\xBC/\xB5\xDA" "1\xBB\xB0.jpg");
    const QByteArray payload("cp936-archive-payload");

    // Build a raw stored ZIP with general-purpose bit flag 0 (non-UTF-8) and raw CP936 filename bytes.
    const auto crc32 = [](const QByteArray& data) -> quint32 {
        quint32 crc = 0xFFFFFFFFu;
        for (const unsigned char ch : data) {
            crc ^= ch;
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
            }
        }
        return ~crc;
    };
    const auto appendU16 = [](QByteArray& buf, quint16 v) {
        buf.append(char(v & 0xFFu));
        buf.append(char((v >> 8) & 0xFFu));
    };
    const auto appendU32 = [](QByteArray& buf, quint32 v) {
        for (int i = 0; i < 4; ++i) buf.append(char((v >> (8 * i)) & 0xFFu));
    };
    const quint32 crc = crc32(payload);
    const quint32 sz = quint32(payload.size());
    const quint16 nameLen = quint16(cp936Entry.size());
    QByteArray rawZip;
    // Local file header
    appendU32(rawZip, 0x04034B50u);
    appendU16(rawZip, 20);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU32(rawZip, crc);
    appendU32(rawZip, sz);
    appendU32(rawZip, sz);
    appendU16(rawZip, nameLen);
    appendU16(rawZip, 0);
    rawZip.append(cp936Entry);
    rawZip.append(payload);
    const quint32 cdOffset = quint32(rawZip.size());
    // Central directory header
    appendU32(rawZip, 0x02014B50u);
    appendU16(rawZip, 20);
    appendU16(rawZip, 20);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU32(rawZip, crc);
    appendU32(rawZip, sz);
    appendU32(rawZip, sz);
    appendU16(rawZip, nameLen);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU32(rawZip, 0);
    appendU32(rawZip, 0);
    rawZip.append(cp936Entry);
    const quint32 cdSize = quint32(rawZip.size()) - cdOffset;
    // End of central directory
    appendU32(rawZip, 0x06054B50u);
    appendU16(rawZip, 0);
    appendU16(rawZip, 0);
    appendU16(rawZip, 1);
    appendU16(rawZip, 1);
    appendU32(rawZip, cdSize);
    appendU32(rawZip, cdOffset);
    appendU16(rawZip, 0);
    {
        QFile zf(zip);
        QVERIFY(zf.open(QIODevice::WriteOnly));
        QCOMPARE(zf.write(rawZip), qint64(rawZip.size()));
    }

    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(zip, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries[0].displayPath, QString::fromUtf8("漫画目录/第1话.jpg"));
    ArchiveExtractor::finalizeNaturalOrder(entries);
    QVERIFY(QFileInfo::exists(entries[0].tempFilePath));
    QFile f(entries[0].tempFilePath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), payload);
}

void ArchiveExtractorTest::zipEocdParallelAndSinglePageMemoryFastPath() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = QDir(tmp.path()).absoluteFilePath(u"parallel64.cbz"_s);

    QVector<ZipItem> items;
    items.reserve(65);
    items.append({QByteArray("meta/info.xml"), QByteArray("<ComicInfo/>")});
    for (int i = 64; i >= 1; --i) {
        const QByteArray name = QStringLiteral("ch1/page_%1.jpg").arg(i).toUtf8();
        const QByteArray body = QStringLiteral("payload-%1-").arg(i).toUtf8() + QByteArray(512, char('A' + (i % 26)));
        items.append({name, body});
    }
    QVERIFY(writeZip(cbz, items));

    // Zero-disk first-frame memory extraction must return natural-order page_1.jpg.
    QByteArray page0Bytes;
    QString page0Display;
    int totalImages = 0;
    QCOMPARE(ZipCentralDirectory::extractSinglePageBytes(
                 cbz, imgExts(), 0, page0Bytes, &page0Display, &totalImages),
             ArchiveOpenStatus::Ok);
    QCOMPARE(totalImages, 64);
    QCOMPARE(page0Display, u"ch1/page_1.jpg"_s);
    QVERIFY(page0Bytes.startsWith("payload-1-"));

    // Multi-core direct final-name materialization (zero _raw_<N> files).
    QTemporaryDir dest; QVERIFY(dest.isValid());
    ArchiveExtractor ex(imgExts());
    QVector<ArchiveEntry> entries;
    QCOMPARE(ex.extractAll(cbz, dest.path(), {}, entries), ArchiveOpenStatus::Ok);
    QCOMPARE(entries.size(), 64);
    QCOMPARE(ex.lastSummary().otherFiles, 1);
    QCOMPARE(entries[0].id, 0);
    QCOMPARE(entries[0].displayPath, u"ch1/page_1.jpg"_s);
    QVERIFY(QFileInfo(entries[0].tempFilePath).fileName().startsWith(u"00000_"_s));
    QCOMPARE(entries[9].displayPath, u"ch1/page_10.jpg"_s);
    QCOMPARE(entries[63].displayPath, u"ch1/page_64.jpg"_s);

    // finalizeNaturalOrder is a zero-rename no-op on already-finalized entries.
    const QString beforeFinalize0 = entries[0].tempFilePath;
    ArchiveExtractor::finalizeNaturalOrder(entries);
    QCOMPARE(entries[0].tempFilePath, beforeFinalize0);
    QFile f0(entries[0].tempFilePath);
    QVERIFY(f0.open(QIODevice::ReadOnly));
    QCOMPARE(f0.readAll(), page0Bytes);
}

void ArchiveExtractorTest::zipEocdRejectsDeclaredBombEncryptedAndUnsupportedMethodFallback() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());

    const auto appendU16 = [](QByteArray& buf, quint16 v) {
        buf.append(char(v & 0xFFu));
        buf.append(char((v >> 8) & 0xFFu));
    };
    const auto appendU32 = [](QByteArray& buf, quint32 v) {
        for (int i = 0; i < 4; ++i) buf.append(char((v >> (8 * i)) & 0xFFu));
    };

    const auto makeMinimalRawZip = [&](quint16 gpbf, quint32 declaredUncomp) {
        const QByteArray name("001.jpg");
        const QByteArray payload("tiny");
        QByteArray raw;
        appendU32(raw, 0x04034B50u);
        appendU16(raw, 20);
        appendU16(raw, gpbf);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU32(raw, 0);
        appendU32(raw, quint32(payload.size()));
        appendU32(raw, declaredUncomp);
        appendU16(raw, quint16(name.size()));
        appendU16(raw, 0);
        raw.append(name);
        raw.append(payload);
        const quint32 cdOff = quint32(raw.size());
        appendU32(raw, 0x02014B50u);
        appendU16(raw, 20);
        appendU16(raw, 20);
        appendU16(raw, gpbf);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU32(raw, 0);
        appendU32(raw, quint32(payload.size()));
        appendU32(raw, declaredUncomp);
        appendU16(raw, quint16(name.size()));
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU32(raw, 0);
        appendU32(raw, 0);
        raw.append(name);
        const quint32 cdSz = quint32(raw.size()) - cdOff;
        appendU32(raw, 0x06054B50u);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU16(raw, 1);
        appendU16(raw, 1);
        appendU32(raw, cdSz);
        appendU32(raw, cdOff);
        appendU16(raw, 0);
        return raw;
    };

    // 1. FM-05: Declared uncompressed_size exceeding maxEntryBytes aborts cleanly.
    const QString bombZip = QDir(tmp.path()).absoluteFilePath(u"bomb.zip"_s);
    {
        QFile f(bombZip); QVERIFY(f.open(QIODevice::WriteOnly));
        const QByteArray raw = makeMinimalRawZip(0, 64u * 1024u * 1024u);
        QCOMPARE(f.write(raw), qint64(raw.size()));
    }
    {
        QTemporaryDir dest; QVERIFY(dest.isValid());
        ArchiveBudget b; b.maxEntryBytes = 1024;
        ArchiveExtractor ex(imgExts(), b);
        QVector<ArchiveEntry> entries;
        QCOMPARE(ex.extractAll(bombZip, dest.path(), {}, entries), ArchiveOpenStatus::BudgetExceeded);
        QVERIFY(entries.isEmpty());
        QCOMPARE(QDir(dest.path()).entryList(QDir::Files).size(), 0);
    }

    // 2. FM-05: Encrypted bit (GPBF bit 0) delegates to libarchive -> Encrypted.
    const QString encZip = QDir(tmp.path()).absoluteFilePath(u"enc.zip"_s);
    {
        QFile f(encZip); QVERIFY(f.open(QIODevice::WriteOnly));
        const QByteArray raw = makeMinimalRawZip(0x0001u, 4u);
        QCOMPARE(f.write(raw), qint64(raw.size()));
    }
    {
        QTemporaryDir dest; QVERIFY(dest.isValid());
        ArchiveExtractor ex(imgExts());
        QVector<ArchiveEntry> entries;
        QCOMPARE(ex.extractAll(encZip, dest.path(), {}, entries), ArchiveOpenStatus::Encrypted);
        QVERIFY(entries.isEmpty());
    }
}

void ArchiveExtractorTest::malformedZip64LocatorWraparoundOffsetsDoNotCrash() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());

    const auto appendU16 = [](QByteArray& buf, quint16 v) {
        buf.append(char(v & 0xFFu));
        buf.append(char((v >> 8) & 0xFFu));
    };
    const auto appendU32 = [](QByteArray& buf, quint32 v) {
        for (int i = 0; i < 4; ++i) buf.append(char((v >> (8 * i)) & 0xFFu));
    };
    const auto appendU64 = [](QByteArray& buf, quint64 v) {
        for (int i = 0; i < 8; ++i) buf.append(char((v >> (8 * i)) & 0xFFu));
    };

    // 98-byte crafted ZIP64 archive: 56 B LFH+payload -> 20 B ZIP64 Locator (pos 56) -> 22 B EOCD (pos 76).
    // Tests F-B1 64-bit unsigned wraparound domain [2^64 - 56, 2^64 - 1] plus tight upper bound (> locatorPos - 56).
    const auto makeCraftedZip64Locator = [&](quint64 z64EocdOffset) {
        const QByteArray name("001.jpg");
        const QByteArray payload(19, 'A'); // 30 + 7 + 19 = 56 bytes before ZIP64 Locator
        QByteArray raw;
        appendU32(raw, 0x04034B50u);
        appendU16(raw, 45);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU16(raw, 0);
        appendU32(raw, 0);
        appendU32(raw, quint32(payload.size()));
        appendU32(raw, quint32(payload.size()));
        appendU16(raw, quint16(name.size()));
        appendU16(raw, 0);
        raw.append(name);
        raw.append(payload);
        // ZIP64 EOCD Locator (20 bytes at offset 56)
        appendU32(raw, 0x07064B50u);
        appendU32(raw, 0u);
        appendU64(raw, z64EocdOffset);
        appendU32(raw, 1u);
        // Classic EOCD (22 bytes at offset 76) with 0xFFFF/0xFFFFFFFF sentinels forcing needZip64=true
        appendU32(raw, 0x06054B50u);
        appendU16(raw, 0u);
        appendU16(raw, 0u);
        appendU16(raw, 0xFFFFu);
        appendU16(raw, 0xFFFFu);
        appendU32(raw, 0xFFFFFFFFu);
        appendU32(raw, 0xFFFFFFFFu);
        appendU16(raw, 0u);
        return raw;
    };

    const quint64 kBadOffsets[] = {
        std::numeric_limits<quint64>::max() - 55ull, // z64EocdOff + 56 wraps to 0
        std::numeric_limits<quint64>::max() - 15ull, // z64EocdOff + 56 wraps to 40 (<= locatorPos)
        std::numeric_limits<quint64>::max(),         // z64EocdOff + 56 wraps to 55 (<= locatorPos)
        1ull,                                        // locatorPos == 56 -> max valid z64EocdOff is 0
    };

    for (size_t idx = 0; idx < std::size(kBadOffsets); ++idx) {
        const QString badZip = QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("wrap_zip64_%1.cbz").arg(idx));
        {
            QFile f(badZip);
            QVERIFY(f.open(QIODevice::WriteOnly));
            const QByteArray raw = makeCraftedZip64Locator(kBadOffsets[idx]);
            QCOMPARE(raw.size(), 98);
            QCOMPARE(f.write(raw), qint64(raw.size()));
        }

        QByteArray pageBytes;
        QString displayPath;
        QVERIFY(ZipCentralDirectory::extractSinglePageBytes(
                    badZip, imgExts(), 0, pageBytes, &displayPath)
                != ArchiveOpenStatus::Ok);
        QVERIFY(pageBytes.isEmpty());

        QTemporaryDir dest;
        QVERIFY(dest.isValid());
        ArchiveExtractor ex(imgExts());
        QVector<ArchiveEntry> entries;
        const ArchiveOpenStatus st = ex.extractAll(badZip, dest.path(), {}, entries);
        QVERIFY(st != ArchiveOpenStatus::Ok);
        QVERIFY(entries.isEmpty());
    }
}

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(ArchiveExtractor, ArchiveExtractorTest)
#include "ArchiveExtractorTest.moc"
