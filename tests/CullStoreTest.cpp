// 对比选片 · 裁决存储：评分钳位 / 计数 / 最佳互斥 / 持久化往返 / null config。
// CullStore 为 ui/src 私有类，直接编译其源文件。

#include "CullStore.h"
#include "janus/base/ConfigStore.h"

#include <QtTest>

using namespace janus::ui;

class CullStoreTest : public QObject {
    Q_OBJECT
private slots:
    void rating_clamps();
    void verdict_counts();
    void best_exclusive();
    void clearBest_works();
    void unknownPath_default();
    void persists_roundTrip();
    void nullConfig_inMemory();
};

void CullStoreTest::rating_clamps() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull1"));
    CullStore s(&cfg);
    s.setRating(QStringLiteral("a"), 9);
    QCOMPARE(s.record(QStringLiteral("a")).rating, 5);
    s.setRating(QStringLiteral("a"), -1);
    QCOMPARE(s.record(QStringLiteral("a")).rating, 0);
}

void CullStoreTest::verdict_counts() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull2"));
    CullStore s(&cfg);
    s.setVerdict(QStringLiteral("a"), Verdict::Adopt);
    s.setVerdict(QStringLiteral("b"), Verdict::Adopt);
    s.setVerdict(QStringLiteral("c"), Verdict::Reject);
    QCOMPARE(s.adoptedCount(), 2);
    QCOMPARE(s.rejectedCount(), 1);
}

void CullStoreTest::best_exclusive() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull3"));
    CullStore s(&cfg);
    s.setBest(QStringLiteral("p1"));
    s.setBest(QStringLiteral("p2"));
    QVERIFY(!s.record(QStringLiteral("p1")).best);
    QVERIFY(s.record(QStringLiteral("p2")).best);
}

void CullStoreTest::clearBest_works() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull4"));
    CullStore s(&cfg);
    s.setBest(QStringLiteral("p1"));
    s.clearBest();
    QVERIFY(!s.record(QStringLiteral("p1")).best);
}

void CullStoreTest::unknownPath_default() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull5"));
    CullStore s(&cfg);
    const CullRecord r = s.record(QStringLiteral("nope"));
    QCOMPARE(r.rating, 0);
    QVERIFY(r.verdict == Verdict::None);
    QVERIFY(!r.best);
}

void CullStoreTest::persists_roundTrip() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CullRT"));
    {
        CullStore s1(&cfg);
        s1.setRating(QStringLiteral("x"), 4);
        s1.setVerdict(QStringLiteral("x"), Verdict::Adopt);
        s1.setBest(QStringLiteral("x"));
    }
    CullStore s2(&cfg);
    const CullRecord r = s2.record(QStringLiteral("x"));
    QCOMPARE(r.rating, 4);
    QVERIFY(r.verdict == Verdict::Adopt);
    QVERIFY(r.best);
}

void CullStoreTest::nullConfig_inMemory() {
    CullStore s(nullptr);
    s.setRating(QStringLiteral("a"), 3);
    QCOMPARE(s.record(QStringLiteral("a")).rating, 3);   // 内存可读，不崩
}

QTEST_GUILESS_MAIN(CullStoreTest)
#include "CullStoreTest.moc"
