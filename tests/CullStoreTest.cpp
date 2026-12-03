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
    void twoInstances_interleavedWrites_merge();   // B1b:双实例合并写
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

// B1b 回归:双实例同 key 交错写(浏览器面板 + 对比选片双窗场景),
// 写前重载合并——后写者不得用旧快照覆盖丢弃先写者的记录。
void CullStoreTest::twoInstances_interleavedWrites_merge() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                 QStringLiteral("CullMerge"));
    cfg.remove(QStringLiteral("compareCull"));   // 用例开头复位
    CullStore a(&cfg);   // A 先构造(旧快照)
    CullStore b(&cfg);
    b.setRating(QStringLiteral("fromB"), 2);     // B 先写
    a.setRating(QStringLiteral("fromA"), 5);     // A 后写:不得覆盖丢 fromB

    CullStore check(&cfg);
    QCOMPARE(check.record(QStringLiteral("fromA")).rating, 5);
    QCOMPARE(check.record(QStringLiteral("fromB")).rating, 2);

    // setBest 全局唯一语义同样基于最新集:A 设 best 后 B 侧的 best 清掉。
    b.setBest(QStringLiteral("fromB"));
    a.setBest(QStringLiteral("fromA"));
    CullStore check2(&cfg);
    QVERIFY(check2.record(QStringLiteral("fromA")).best);
    QVERIFY(!check2.record(QStringLiteral("fromB")).best);

    // reload:读侧拉取别实例新写。
    b.reload();
    QCOMPARE(b.record(QStringLiteral("fromA")).rating, 5);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(CullStore, CullStoreTest)
#include "CullStoreTest.moc"
