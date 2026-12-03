#include "GestureMap.h"

#include "janus/base/ConfigStore.h"

#include <QtTest>
#include <QCoreApplication>
#include <QHash>

using janus::ui::GestureMap;

namespace {
class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def) const override {
        return m.value(k, def);
    }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override { ++syncCount; }
    QHash<QString, QVariant> m;
    int syncCount = 0;   // 复核修正(片2/3低2):持久化断言
};
}  // namespace

// F35 片2:手势映射持久层(设计 T5)。存储 "SEQ=action" QStringList;
// initialized 哨兵区分「首次运行」与「用户删光」(QSettings 空列表歧义)。
class GestureMapTest : public QObject {
    Q_OBJECT
private slots:
    void firstRunSeedsDefaults();
    void initializedEmptyListIsRespected();
    void roundTripPersists();
    void setOverwritesSameSequence();
    void removeDeletesEntry();
    void resetRestoresDefaults();
    void corruptEntriesDropped();
    void duplicateSequenceFirstWins();
    void defaultsMatchDesign();
};

void GestureMapTest::firstRunSeedsDefaults() {
    FakeConfig cfg;
    GestureMap map(&cfg);   // 构造即 reload
    QCOMPARE(map.entries().size(), 7);
    QCOMPARE(map.actionFor(QStringLiteral("R")), QStringLiteral("next"));
    // 首次落盘:initialized 置位 + mappings 写入(下次不再重播默认)。
    QVERIFY(cfg.m.value(QStringLiteral("ui/gestures/initialized")).toBool());
    QVERIFY(!cfg.m.value(QStringLiteral("ui/gestures/mappings"))
                 .toStringList().isEmpty());
}

void GestureMapTest::initializedEmptyListIsRespected() {
    // 用户删光所有映射:哨兵在场 + 空列表 → 尊重,不重播默认(设计 T5)。
    FakeConfig cfg;
    cfg.m.insert(QStringLiteral("ui/gestures/initialized"), true);
    cfg.m.insert(QStringLiteral("ui/gestures/mappings"), QStringList{});
    GestureMap map(&cfg);
    QCOMPARE(map.entries().size(), 0);
    QCOMPARE(map.actionFor(QStringLiteral("R")), QString());
}

void GestureMapTest::roundTripPersists() {
    FakeConfig cfg;
    {
        GestureMap map(&cfg);
        map.set(QStringLiteral("UDL"), QStringLiteral("fullscreen"));
    }
    GestureMap reloaded(&cfg);
    QCOMPARE(reloaded.actionFor(QStringLiteral("UDL")),
             QStringLiteral("fullscreen"));
    QCOMPARE(reloaded.entries().size(), 8);   // 默认 7 + 新 1
}

void GestureMapTest::setOverwritesSameSequence() {
    FakeConfig cfg;
    GestureMap map(&cfg);
    QCOMPARE(map.actionFor(QStringLiteral("R")), QStringLiteral("next"));
    const int syncBefore = cfg.syncCount;
    map.set(QStringLiteral("R"), QStringLiteral("fullscreen"));   // 覆盖占用
    QCOMPARE(map.actionFor(QStringLiteral("R")), QStringLiteral("fullscreen"));
    QCOMPARE(map.entries().size(), 7);   // 覆盖非新增
    // 复核修正回归(片2/3低2):只查当前对象是假绿——覆盖必须已落盘
    // (sync 被调 + 重载可见),删 persist 此处必红。
    QVERIFY(cfg.syncCount > syncBefore);
    GestureMap reloaded(&cfg);
    QCOMPARE(reloaded.actionFor(QStringLiteral("R")),
             QStringLiteral("fullscreen"));
}

void GestureMapTest::removeDeletesEntry() {
    FakeConfig cfg;
    GestureMap map(&cfg);
    map.remove(QStringLiteral("R"));
    QCOMPARE(map.actionFor(QStringLiteral("R")), QString());
    QCOMPARE(map.entries().size(), 6);
    GestureMap reloaded(&cfg);   // 删除持久化
    QCOMPARE(reloaded.entries().size(), 6);
}

void GestureMapTest::resetRestoresDefaults() {
    FakeConfig cfg;
    GestureMap map(&cfg);
    map.remove(QStringLiteral("R"));
    map.set(QStringLiteral("ULD"), QStringLiteral("delete"));
    map.resetToDefaults();
    QCOMPARE(map.entries().size(), 7);
    QCOMPARE(map.actionFor(QStringLiteral("R")), QStringLiteral("next"));
    QCOMPARE(map.actionFor(QStringLiteral("ULD")), QString());
    // 复核修正回归(片2/3低2):重置须落盘,重载视图一致。
    GestureMap reloaded(&cfg);
    QCOMPARE(reloaded.entries().size(), 7);
    QCOMPARE(reloaded.actionFor(QStringLiteral("ULD")), QString());
}

void GestureMapTest::corruptEntriesDropped() {
    // 坏条目静默丢弃不放大(设计 T5):非法字符/相邻重复/超长/未知动作/
    // 缺=、空端、首个=切分(动作含=不合法因动作域无=,右端整体校验)。
    FakeConfig cfg;
    cfg.m.insert(QStringLiteral("ui/gestures/initialized"), true);
    cfg.m.insert(QStringLiteral("ui/gestures/mappings"),
                 QStringList{
                     QStringLiteral("R=next"),          // 合法
                     QStringLiteral("RX=prev"),         // 非法字符
                     QStringLiteral("RR=prev"),         // 相邻重复(死映射)
                     QStringLiteral("RDRDRDR=prev"),    // 超长 7
                     QStringLiteral("L=no-such"),       // 未知动作
                     QStringLiteral("U="),              // 空动作
                     QStringLiteral("=next"),           // 空序列
                     QStringLiteral("garbage"),         // 缺 =
                     QStringLiteral("D=zoom-out"),      // 合法
                 });
    GestureMap map(&cfg);
    QCOMPARE(map.entries().size(), 2);
    QCOMPARE(map.actionFor(QStringLiteral("R")), QStringLiteral("next"));
    QCOMPARE(map.actionFor(QStringLiteral("D")), QStringLiteral("zoom-out"));
}

void GestureMapTest::duplicateSequenceFirstWins() {
    FakeConfig cfg;
    cfg.m.insert(QStringLiteral("ui/gestures/initialized"), true);
    cfg.m.insert(QStringLiteral("ui/gestures/mappings"),
                 QStringList{QStringLiteral("R=next"),
                             QStringLiteral("R=prev")});   // 重复:到先得
    GestureMap map(&cfg);
    QCOMPARE(map.entries().size(), 1);
    QCOMPARE(map.actionFor(QStringLiteral("R")), QStringLiteral("next"));
}

void GestureMapTest::defaultsMatchDesign() {
    // 设计稿默认 7 条逐一钉死(改动即红,防静默漂移)。
    const auto d = GestureMap::defaults();
    QCOMPARE(d.size(), 7);
    QHash<QString, QString> byId;
    for (const auto& e : d) byId.insert(e.first, e.second);
    QCOMPARE(byId.value(QStringLiteral("R")),  QStringLiteral("next"));
    QCOMPARE(byId.value(QStringLiteral("L")),  QStringLiteral("prev"));
    QCOMPARE(byId.value(QStringLiteral("U")),  QStringLiteral("zoom-in"));
    QCOMPARE(byId.value(QStringLiteral("D")),  QStringLiteral("zoom-out"));
    QCOMPARE(byId.value(QStringLiteral("DR")), QStringLiteral("close"));
    QCOMPARE(byId.value(QStringLiteral("UD")), QStringLiteral("refresh"));
    QCOMPARE(byId.value(QStringLiteral("RU")), QStringLiteral("rotate-cw"));
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(GestureMap) {
    QCoreApplication app(argc, argv);
    GestureMapTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "GestureMapTest.moc"
