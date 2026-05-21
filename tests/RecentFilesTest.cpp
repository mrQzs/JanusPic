#include "janus/core/RecentFiles.h"
#include "janus/base/ConfigStore.h"

#include <QtTest>
#include <QCoreApplication>
#include <QHash>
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

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    RecentFilesTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "RecentFilesTest.moc"
