// F21 片1:ArchiveExtractor 纯核心 TDD(设计 §4 片1/§5)。
// 全离线:zip fixture 用 libarchive write API 现生成(片0 冒烟已验可行);
// 编码/安全名走直接单元测。
#include "ArchiveExtractor.h"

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
    ok = ok && archive_write_open_filename(a, zipPath.toLocal8Bit().constData()) == ARCHIVE_OK;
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

    // 只有非图片。
    const QString noimg = QDir(tmp.path()).absoluteFilePath(u"ni.zip"_s);
    QVERIFY(writeZip(noimg, {{QByteArray("a.txt"), QByteArray("x")}}));
    QCOMPARE(ex.extractAll(noimg, dest.path(), {}, entries), ArchiveOpenStatus::NoImages);

    // 非压缩包。
    const QString bad = QDir(tmp.path()).absoluteFilePath(u"bad.zip"_s);
    { QFile f(bad); QVERIFY(f.open(QIODevice::WriteOnly));
      QVERIFY(f.write("not an archive at all") > 0); }
    QCOMPARE(ex.extractAll(bad, dest.path(), {}, entries), ArchiveOpenStatus::NotAnArchive);
}

QTEST_APPLESS_MAIN(ArchiveExtractorTest)
#include "ArchiveExtractorTest.moc"
