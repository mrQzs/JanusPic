// F21 片0 构建接入冒烟测试:证明 libarchive 链接可用(读+写 API 均可调),
// 并验证「测试内用 libarchive write API 现生成 zip fixture」这条片1 依赖的
// 测试缝真实可行(设计 §4 片0 / §5)。无产品代码,只打通构建与库。
#include <archive.h>
#include <archive_entry.h>

#include <QtTest>
#include <QByteArray>
#include <QDir>
#include <QTemporaryDir>

using namespace Qt::StringLiterals;

namespace {

// 用 libarchive write API 在 zipPath 生成含给定 (名, 内容) 条目的 zip。
bool writeZip(const QString& zipPath,
              const QVector<QPair<QByteArray, QByteArray>>& entries) {
    struct archive* a = archive_write_new();
    if (!a) return false;
    bool ok = archive_write_set_format_zip(a) == ARCHIVE_OK;
#ifdef Q_OS_WIN
    ok = ok && archive_write_open_filename_w(a, reinterpret_cast<const wchar_t*>(zipPath.utf16())) == ARCHIVE_OK;
#else
    const QByteArray encodedZipPath = QFile::encodeName(zipPath);
    ok = ok && archive_write_open_filename(a, encodedZipPath.constData()) == ARCHIVE_OK;
#endif
    for (const auto& [name, data] : entries) {
        if (!ok) break;
        struct archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, name.constData());
        archive_entry_set_size(e, data.size());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        ok = ok && archive_write_header(a, e) == ARCHIVE_OK;
        if (ok && !data.isEmpty()) {
            const la_ssize_t n = archive_write_data(a, data.constData(), data.size());
            ok = ok && n == static_cast<la_ssize_t>(data.size());
        }
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
    return ok;
}

}  // namespace

class ArchiveSmokeTest : public QObject {
    Q_OBJECT
private slots:
    void versionLinks();
    void writeThenReadRoundTrip();
};

void ArchiveSmokeTest::versionLinks() {
    // 链接与运行期加载都通:能取到版本号(3.8.5 = 3008005)。
    QVERIFY(archive_version_number() >= 3000000);
    QVERIFY(archive_version_string() != nullptr);
}

void ArchiveSmokeTest::writeThenReadRoundTrip() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString zipPath = QDir(tmp.path()).absoluteFilePath(u"smoke.zip"_s);

    const QVector<QPair<QByteArray, QByteArray>> entries{
        {QByteArray("001.jpg"), QByteArray("hello-jpeg-bytes")},
        {QByteArray("002.png"), QByteArray("world-png-bytes-longer")},
    };
    QVERIFY2(writeZip(zipPath, entries), "libarchive write zip 失败");
    QVERIFY(QFileInfo::exists(zipPath));

    struct archive* a = archive_read_new();
    QVERIFY(a);
    QCOMPARE(archive_read_support_format_all(a), ARCHIVE_OK);
    QCOMPARE(archive_read_support_filter_all(a), ARCHIVE_OK);
#ifdef Q_OS_WIN
    QCOMPARE(archive_read_open_filename_w(a, reinterpret_cast<const wchar_t*>(zipPath.utf16()), 10240),
             ARCHIVE_OK);
#else
    const QByteArray encodedZipRead = QFile::encodeName(zipPath);
    QCOMPARE(archive_read_open_filename(a, encodedZipRead.constData(), 10240),
             ARCHIVE_OK);
#endif

    int seen = 0;
    QByteArray firstName, firstData;
    struct archive_entry* e = nullptr;
    while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
        const char* name = archive_entry_pathname(e);
        QVERIFY(name != nullptr);
        if (seen == 0) firstName = QByteArray(name);
        // 逐块读回内容(片1 逐块取消/预算的同款 data_block 循环雏形)。
        QByteArray data;
        const void* buf = nullptr;
        size_t len = 0;
        la_int64_t offset = 0;
        int r;
        while ((r = archive_read_data_block(a, &buf, &len, &offset)) == ARCHIVE_OK) {
            data.append(static_cast<const char*>(buf), static_cast<int>(len));
        }
        QVERIFY(r == ARCHIVE_EOF || r == ARCHIVE_OK);
        if (seen == 0) firstData = data;
        ++seen;
    }
    archive_read_free(a);

    QCOMPARE(seen, 2);
    QCOMPARE(firstName, QByteArray("001.jpg"));
    QCOMPARE(firstData, QByteArray("hello-jpeg-bytes"));
}

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(ArchiveSmoke, ArchiveSmokeTest)
#include "ArchiveSmokeTest.moc"
