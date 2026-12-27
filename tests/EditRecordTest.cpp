// B7-T4 编辑记录(core):序列化往返、内容指纹、按路径 / 指纹找回、外部改写识别、像素步骤图与清理。
#include "janus/core/EditRecord.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace janus::core;

namespace {

QString writeFile(const QDir& dir, const QString& name, const QByteArray& data) {
    QFile f(dir.absoluteFilePath(name));
    if (!f.open(QIODevice::WriteOnly)) qFatal("cannot write");
    f.write(data);
    return dir.absoluteFilePath(name);
}

EditRecord recordFor(const QString& path, int page = 0) {
    const QFileInfo info(path);
    EditRecord r;
    r.path = info.absoluteFilePath();
    r.page = page;
    r.size = info.size();
    r.modified = info.lastModified();
    r.fingerprint = fileFingerprint(path);
    r.updated = QDateTime::currentDateTime();
    EditStep crop;
    crop.opId = QStringLiteral("geometry.cropRotate");
    crop.params = {{QStringLiteral("x"), 216}, {QStringLiteral("angle"), 2.4}};
    crop.title = QStringLiteral("裁剪");
    crop.detail = QStringLiteral("3600 × 2400");
    r.steps << crop;
    return r;
}

}  // namespace

class EditRecordTest : public QObject {
    Q_OBJECT
private slots:
    void jsonRoundTripKeepsEveryField() {
        EditRecord r;
        r.path = QStringLiteral("D:/照片/IMG_0001.HEIC");
        r.page = 2;
        r.size = 123456789012;
        r.modified = QDateTime(QDate(2026, 10, 29), QTime(9, 1, 2, 345));
        r.fingerprint = "abcdef0123456789abcdef";
        r.updated = QDateTime(QDate(2026, 10, 29), QTime(9, 5));
        EditStep color;
        color.opId = QStringLiteral("color.basic");
        color.opVersion = 3;
        color.params = {{QStringLiteral("brightness"), 35},
                        {QStringLiteral("curve"), QVariantList{0, 0, 128, 140, 255, 255}}};
        color.enabled = false;
        color.title = QStringLiteral("基础调色");
        EditStep raster;
        raster.kind = EditStep::Kind::Raster;
        raster.rasterBlob = QStringLiteral("annotation-1.png");
        raster.title = QStringLiteral("标注 · 5 个图层");
        r.steps << color << raster;

        EditRecord back;
        QVERIFY(editRecordFromJson(editRecordToJson(r), &back));
        QCOMPARE(back.path, r.path);
        QCOMPARE(back.page, 2);
        QCOMPARE(back.size, r.size);
        QCOMPARE(back.modified, r.modified);
        QCOMPARE(back.fingerprint, r.fingerprint);
        QCOMPARE(back.steps.size(), 2);
        QVERIFY(back.steps[0] == color);
        QVERIFY(back.steps[1] == raster);
        QVERIFY(!editRecordFromJson("{\"schema\": 99}", &back));   // 新版本格式:不硬读
        QVERIFY(!editRecordFromJson("not json", &back));
    }

    void fingerprintFollowsContentNotName() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const QByteArray big(300 * 1024, 'x');
        const QString a = writeFile(dir, QStringLiteral("a.jpg"), big);
        const QString b = writeFile(dir, QStringLiteral("b.jpg"), big);
        QVERIFY(!fileFingerprint(a).isEmpty());
        QCOMPARE(fileFingerprint(a), fileFingerprint(b));        // 同内容同指纹,与文件名无关
        QByteArray tail = big;
        tail[tail.size() - 10] = 'y';                            // 只改了尾部
        writeFile(dir, QStringLiteral("b.jpg"), tail);
        QVERIFY(fileFingerprint(a) != fileFingerprint(b));
        QVERIFY(fileFingerprint(dir.absoluteFilePath(QStringLiteral("missing.jpg"))).isEmpty());
    }

    void storeFindsRecordAfterMoveAndFlagsRewrite() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const QString photo = writeFile(dir, QStringLiteral("photo.png"), QByteArray(1000, 'p'));
        EditRecordStore store(dir.absoluteFilePath(QStringLiteral("edits")));
        QVERIFY(!store.find(photo, 0));
        QVERIFY(store.save(recordFor(photo)));
        auto found = store.find(photo, 0);
        QVERIFY(found);
        QCOMPARE(found->steps.size(), 1);
        QVERIFY(!store.find(photo, 1));                          // 多页按页分开

        // 移动 + 改名:按指纹找回,索引改到新位置。
        QVERIFY(dir.mkdir(QStringLiteral("moved")));
        const QString moved = dir.absoluteFilePath(QStringLiteral("moved/renamed.png"));
        QVERIFY(QFile::rename(photo, moved));
        found = store.find(moved, 0);
        QVERIFY(found);
        QCOMPARE(found->path, QFileInfo(moved).absoluteFilePath());

        // 原图被改写:不再套用,但看得出「有旧记录」。
        writeFile(dir, QStringLiteral("moved/renamed.png"), QByteArray(1000, 'q'));
        QVERIFY(!store.find(moved, 0));
        QVERIFY(store.hasStaleRecord(moved, 0));
        QVERIFY(store.remove(moved, 0));
        QVERIFY(!store.hasStaleRecord(moved, 0));
    }

    void rasterBlobsAreWrittenAndUnreferencedOnesRemoved() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const QString photo = writeFile(dir, QStringLiteral("photo.png"), QByteArray(500, 'p'));
        EditRecordStore store(dir.absoluteFilePath(QStringLiteral("edits")));
        EditRecord r = recordFor(photo);
        EditStep raster;
        raster.kind = EditStep::Kind::Raster;
        raster.rasterBlob = QStringLiteral("step-a.png");
        r.steps << raster;
        QImage pixels(8, 6, QImage::Format_RGBA64);
        pixels.fill(QColor::fromRgba64(1000, 20000, 40000, 65535));
        QVERIFY(store.save(r, {{raster.rasterBlob, pixels}}));
        const QImage back = store.loadBlob(r, raster.rasterBlob);
        QCOMPARE(back.size(), pixels.size());
        QCOMPARE(back.pixelColor(3, 3).rgba64(), pixels.pixelColor(3, 3).rgba64());   // 16 位原样
        QVERIFY(store.loadBlob(r, QStringLiteral("../stack.json")).isNull());

        r.steps.removeLast();                                    // 撤掉像素步骤
        QVERIFY(store.save(r));
        QVERIFY(store.loadBlob(r, raster.rasterBlob).isNull());  // 没人引用的图删掉
    }

    void totalBytesAndClearAll() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const QString photo = writeFile(dir, QStringLiteral("photo.png"), QByteArray(300, 'p'));
        EditRecordStore store(dir.absoluteFilePath(QStringLiteral("edits")));
        QCOMPARE(store.totalBytes(), qint64(0));
        QVERIFY(store.save(recordFor(photo)));
        QVERIFY(store.totalBytes() > 0);
        QVERIFY(store.clearAll());
        QCOMPARE(store.totalBytes(), qint64(0));
        QVERIFY(!store.find(photo, 0));
        QCOMPARE(EditRecordStore::resolveRoot(QStringLiteral("X:/custom")), QStringLiteral("X:/custom"));
        QVERIFY(EditRecordStore::resolveRoot(QString()).isEmpty());   // 测试进程不是 JanusPic:不落盘

        // Single-pass lookup on missing/cleared root and non-matching sizes:
        bool stale = true;
        QVERIFY(!store.lookup(photo, 0, &stale));
        QVERIFY(!stale);
        QVERIFY(!store.lookup(dir.absoluteFilePath(QStringLiteral("nonexistent.png")), 0, &stale));
        QVERIFY(!stale);

        QVERIFY(store.save(recordFor(photo)));
        stale = true;
        const auto hit = store.lookup(photo, 0, &stale);
        QVERIFY(hit);
        QVERIFY(!stale);

        const QString uneditedOtherSize = writeFile(dir, QStringLiteral("other.png"), QByteArray(777, 'o'));
        QVERIFY(!store.lookup(uneditedOtherSize, 0, &stale));
        QVERIFY(!stale);

        // External rewrite sets stale=true in single lookup pass
        writeFile(dir, QStringLiteral("photo.png"), QByteArray(300, 'z'));
        QVERIFY(!store.lookup(photo, 0, &stale));
        QVERIFY(stale);
    }

    void pruneDropsOldestFirst() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        EditRecordStore store(dir.absoluteFilePath(QStringLiteral("edits")));
        const QString older = writeFile(dir, QStringLiteral("older.png"), QByteArray(400, 'o'));
        const QString newer = writeFile(dir, QStringLiteral("newer.png"), QByteArray(400, 'n'));
        EditRecord a = recordFor(older);
        a.updated = QDateTime::currentDateTime().addDays(-3);
        EditRecord b = recordFor(newer);
        QVERIFY(store.save(a));
        QVERIFY(store.save(b));
        qint64 total = 0;
        QDirIterator it(store.rootDir(), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) total += QFileInfo(it.next()).size();
        // 只超出一点:删掉最旧的一条就够,新的留下。
        QCOMPARE(store.prune(total - 1 - QFileInfo(store.rootDir() + QStringLiteral("/index.json")).size()), 1);
        QVERIFY(!store.find(older, 0));
        QVERIFY(store.find(newer, 0));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(EditRecord, EditRecordTest)
#include "EditRecordTest.moc"
