// P02 收藏存储：SQLite 路径+sha1 双 key —— 增删查/toggle、文件移动后凭内容
// sha1 仍可识别并迁移、按时间倒序列出、m3u/JSON 导出、跨实例持久化、坏目录失败安全。

#include "FavoritesStore.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

namespace {

QString writeFile(const QDir& dir, const QString& name, const QByteArray& content) {
    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) qFatal("cannot write %s", qPrintable(path));
    f.write(content);
    return path;
}

}  // namespace

class FavoritesStoreTest : public QObject {
    Q_OBJECT
private slots:
    void createsDbAndStartsEmpty();
    void addContainsRemoveRoundTrip();
    void addIsIdempotent();
    void toggleFlips();
    void movedFileRecognizedBySha1AndRehomed();
    void allPathsNewestFirst();
    void persistsAcrossReopen();
    void exportsM3u();
    void exportsJson();
    void invalidDbDirFailsSafely();

    // P02 收藏集:指派/查询/枚举/过滤;旧库迁移由 ALTER 容错承担。
    void collectionsRoundtrip() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString db = QDir(tmp.path()).absoluteFilePath(QStringLiteral("f.db"));
        FavoritesStore store(db);
        QVERIFY(store.isValid());
        QDir dir(tmp.path());
        const QString a = writeFile(dir, QStringLiteral("a.png"),
                                    QByteArrayLiteral("aa"));
        const QString b = writeFile(dir, QStringLiteral("b.png"),
                                    QByteArrayLiteral("bb"));
        QVERIFY(store.add(a));
        QVERIFY(store.add(b));
        QVERIFY(store.collections().isEmpty());
        QVERIFY(store.setCollection(a, QStringLiteral("旅行")));
        QCOMPARE(store.collectionOf(a), QStringLiteral("旅行"));
        QCOMPARE(store.collections(), QStringList{QStringLiteral("旅行")});
        QCOMPARE(store.pathsInCollection(QStringLiteral("旅行")),
                 QStringList{a});
        QCOMPARE(store.pathsInCollection(QString()).size(), 2);   // 空=全部
        QVERIFY(!store.setCollection(QStringLiteral("no/such"), QStringLiteral("x")));
    }
};

void FavoritesStoreTest::createsDbAndStartsEmpty() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    FavoritesStore store(QDir(tmp.path()).absoluteFilePath(QStringLiteral("fav.db")));
    QVERIFY(store.isValid());
    QCOMPARE(store.count(), 0);
    QVERIFY(store.allPaths().isEmpty());
}

void FavoritesStoreTest::addContainsRemoveRoundTrip() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeFile(dir, QStringLiteral("a.png"), QByteArrayLiteral("PNG-A"));
    FavoritesStore store(dir.absoluteFilePath(QStringLiteral("fav.db")));

    QVERIFY(!store.contains(img));
    QVERIFY(store.add(img));
    QVERIFY(store.contains(img));
    QCOMPARE(store.count(), 1);

    QVERIFY(store.remove(img));
    QVERIFY(!store.contains(img));
    QCOMPARE(store.count(), 0);
}

void FavoritesStoreTest::addIsIdempotent() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeFile(dir, QStringLiteral("a.png"), QByteArrayLiteral("PNG-A"));
    FavoritesStore store(dir.absoluteFilePath(QStringLiteral("fav.db")));

    QVERIFY(store.add(img));
    QVERIFY(store.add(img));
    QCOMPARE(store.count(), 1);
}

void FavoritesStoreTest::toggleFlips() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeFile(dir, QStringLiteral("a.png"), QByteArrayLiteral("PNG-A"));
    FavoritesStore store(dir.absoluteFilePath(QStringLiteral("fav.db")));

    QVERIFY(store.toggle(img));        // off -> on
    QVERIFY(store.contains(img));
    QVERIFY(!store.toggle(img));       // on -> off
    QVERIFY(!store.contains(img));
}

void FavoritesStoreTest::movedFileRecognizedBySha1AndRehomed() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString oldPath = writeFile(dir, QStringLiteral("a.png"), QByteArrayLiteral("PNG-A"));
    FavoritesStore store(dir.absoluteFilePath(QStringLiteral("fav.db")));
    QVERIFY(store.add(oldPath));

    // 模拟移动：同内容换路径。
    const QString newPath = dir.absoluteFilePath(QStringLiteral("moved.png"));
    QVERIFY(QFile::rename(oldPath, newPath));

    // 双 key：路径未命中时按内容 sha1 命中。
    QVERIFY(store.contains(newPath));

    // add 命中旧 sha1 → 迁移到新路径，不产生重复记录。
    QVERIFY(store.add(newPath));
    QCOMPARE(store.count(), 1);
    QCOMPARE(store.allPaths(), QStringList{newPath});

    // 迁移后按新路径删除。
    QVERIFY(store.remove(newPath));
    QCOMPARE(store.count(), 0);
}

void FavoritesStoreTest::allPathsNewestFirst() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeFile(dir, QStringLiteral("a.png"), QByteArrayLiteral("PNG-A"));
    const QString b = writeFile(dir, QStringLiteral("b.png"), QByteArrayLiteral("PNG-B"));
    const QString c = writeFile(dir, QStringLiteral("c.png"), QByteArrayLiteral("PNG-C"));
    FavoritesStore store(dir.absoluteFilePath(QStringLiteral("fav.db")));

    QVERIFY(store.add(a));
    QTest::qWait(5);   // added_at 毫秒时间戳需可区分
    QVERIFY(store.add(b));
    QTest::qWait(5);
    QVERIFY(store.add(c));

    QCOMPARE(store.allPaths(), (QStringList{c, b, a}));
}

void FavoritesStoreTest::persistsAcrossReopen() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeFile(dir, QStringLiteral("a.png"), QByteArrayLiteral("PNG-A"));
    const QString db = dir.absoluteFilePath(QStringLiteral("fav.db"));
    {
        FavoritesStore store(db);
        QVERIFY(store.add(img));
    }
    FavoritesStore reopened(db);
    QVERIFY(reopened.isValid());
    QVERIFY(reopened.contains(img));
    QCOMPARE(reopened.count(), 1);
}

void FavoritesStoreTest::exportsM3u() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeFile(dir, QStringLiteral("a.png"), QByteArrayLiteral("PNG-A"));
    const QString b = writeFile(dir, QStringLiteral("b.png"), QByteArrayLiteral("PNG-B"));
    FavoritesStore store(dir.absoluteFilePath(QStringLiteral("fav.db")));
    QVERIFY(store.add(a));
    QTest::qWait(5);
    QVERIFY(store.add(b));

    const QString out = dir.absoluteFilePath(QStringLiteral("fav.m3u"));
    QVERIFY(store.exportM3u(out));

    QFile f(out);
    QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
    const QStringList lines = QString::fromUtf8(f.readAll())
                                  .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QCOMPARE(lines.value(0), QStringLiteral("#EXTM3U"));
    QCOMPARE(lines.mid(1), (QStringList{b, a}));   // 与 allPaths 同序
}

void FavoritesStoreTest::exportsJson() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeFile(dir, QStringLiteral("a.png"), QByteArrayLiteral("PNG-A"));
    FavoritesStore store(dir.absoluteFilePath(QStringLiteral("fav.db")));
    QVERIFY(store.add(a));

    const QString out = dir.absoluteFilePath(QStringLiteral("fav.json"));
    QVERIFY(store.exportJson(out));

    QFile f(out);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    QVERIFY(doc.isObject());
    QCOMPARE(doc.object().value(QStringLiteral("version")).toInt(), 1);
    const QJsonArray favs = doc.object().value(QStringLiteral("favorites")).toArray();
    QCOMPARE(favs.size(), 1);
    const QJsonObject entry = favs.first().toObject();
    QCOMPARE(entry.value(QStringLiteral("path")).toString(), a);
    QVERIFY(!entry.value(QStringLiteral("sha1")).toString().isEmpty());
    QVERIFY(entry.value(QStringLiteral("addedAt")).toDouble() > 0);
}

void FavoritesStoreTest::invalidDbDirFailsSafely() {
    // 把"父目录"指向一个普通文件：mkpath 必然失败，且与机器盘符映射无关。
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString blocker = writeFile(QDir(tmp.path()), QStringLiteral("blocker"),
                                      QByteArrayLiteral("not a dir"));
    FavoritesStore store(blocker + QStringLiteral("/sub/fav.db"));
    QVERIFY(!store.isValid());
    QVERIFY(!store.add(QStringLiteral("x.png")));
    QVERIFY(!store.contains(QStringLiteral("x.png")));
    QCOMPARE(store.count(), 0);
    QVERIFY(store.allPaths().isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(FavoritesStore, FavoritesStoreTest)
#include "FavoritesStoreTest.moc"
