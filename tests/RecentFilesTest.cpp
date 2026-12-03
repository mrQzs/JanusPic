#include "janus/core/RecentFiles.h"
#include "janus/base/ConfigStore.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QStringList>
#include <QVariant>

using namespace janus;

namespace {
// 内存版 IConfigStore，隔离测试不碰真实 QSettings。
class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def) const override { return m.value(k, def); }
    void     set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void     remove(const QString& k) override { m.remove(k); }
    void     sync() override {}
private:
    QHash<QString, QVariant> m;
};
}  // namespace

class RecentFilesTest : public QObject {
    Q_OBJECT
private slots:
    void prependsAndDedupes();
    void capsToMax();
    void clearEmpties();
    void dedupesCaseInsensitively();
    void capsStoredOverflowOnRead();
    void recordsTimestamps();
    void clearAlsoDropsTimes();
    void legacyEntriesHaveNoTime();
};

void RecentFilesTest::prependsAndDedupes() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 5);
    recent.add(QStringLiteral("C:/img/a.png"));
    recent.add(QStringLiteral("C:/img/b.png"));
    recent.add(QStringLiteral("C:/img/a.png"));   // 重复 -> 置顶且去重
    const QStringList items = recent.items();
    QCOMPARE(items.size(), 2);
    QVERIFY(items.first().endsWith(QStringLiteral("a.png")));
    QVERIFY(items.at(1).endsWith(QStringLiteral("b.png")));
}

void RecentFilesTest::capsToMax() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 3);
    recent.add(QStringLiteral("C:/1.png"));
    recent.add(QStringLiteral("C:/2.png"));
    recent.add(QStringLiteral("C:/3.png"));
    recent.add(QStringLiteral("C:/4.png"));
    const QStringList items = recent.items();
    QCOMPARE(items.size(), 3);
    QVERIFY(items.first().endsWith(QStringLiteral("4.png")));
    QVERIFY(!items.join(QLatin1Char(';')).contains(QStringLiteral("1.png")));
}

void RecentFilesTest::clearEmpties() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 5);
    recent.add(QStringLiteral("C:/x.png"));
    recent.clear();
    QVERIFY(recent.items().isEmpty());
}

void RecentFilesTest::dedupesCaseInsensitively() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 5);
    recent.add(QStringLiteral("C:/img/A.png"));
    recent.add(QStringLiteral("C:/IMG/a.PNG"));   // 同一文件不同大小写 -> 视为重复
    QCOMPARE(recent.items().size(), 1);
}

void RecentFilesTest::capsStoredOverflowOnRead() {
    FakeConfig cfg;
    // 模拟旧/手改配置存了超过上限的条目
    cfg.set(QStringLiteral("recentFiles"),
            QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"),
                        QStringLiteral("d"), QStringLiteral("e"), QStringLiteral("f"),
                        QStringLiteral("g")});
    core::RecentFiles recent(&cfg, 5);
    QCOMPARE(recent.items().size(), 5);   // 读取时也截断到上限
}

void RecentFilesTest::recordsTimestamps() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 5);
    const QDateTime before = QDateTime::currentDateTime().addSecs(-2);
    recent.add(QStringLiteral("C:/img/a.png"));

    const QList<core::RecentEntry> es = recent.entries();
    QCOMPARE(es.size(), 1);
    QVERIFY(es.first().path.endsWith(QStringLiteral("a.png")));
    QVERIFY(es.first().lastOpened.isValid());
    QVERIFY(es.first().lastOpened >= before);
}

void RecentFilesTest::clearAlsoDropsTimes() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 5);
    recent.add(QStringLiteral("C:/x.png"));
    recent.clear();
    QVERIFY(recent.entries().isEmpty());   // 路径与时间映射都被清掉
}

void RecentFilesTest::legacyEntriesHaveNoTime() {
    FakeConfig cfg;
    // 旧配置只有路径列表、没有时间映射 -> entries() 给出 invalid 时间（归"更早"）
    cfg.set(QStringLiteral("recentFiles"), QStringList{QStringLiteral("C:/legacy.png")});
    core::RecentFiles recent(&cfg, 5);

    const QList<core::RecentEntry> es = recent.entries();
    QCOMPARE(es.size(), 1);
    QVERIFY(!es.first().lastOpened.isValid());
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(RecentFiles) {
    QCoreApplication app(argc, argv);
    RecentFilesTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "RecentFilesTest.moc"
