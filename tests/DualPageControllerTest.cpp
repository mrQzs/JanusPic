// 双页模式 · 控制器:配对 / 翻页 clamp / 方向 / 进度。
// DualPageController 为 ui/src 私有类,直接编译其源文件。GUILESS,无 I/O。

#include "DualPageController.h"

#include <QtTest>

using namespace janus::ui;

class DualPageControllerTest : public QObject {
    Q_OBJECT
private slots:
    void buildSpreads_coverAlone();
    void buildSpreads_fromStart();
    void buildSpreads_tailOdd();
    void buildSpreads_emptyAndSingle();
    void spreadIndexOfPage_finds();
    void start_locatesStartPage();
    void nextPrev_clamp();
    void goToPage_jumps();
    void setCoverAlone_keepsPage();
    void setDirection_noReconfigure();
    void progress_endIsOne();
};

void DualPageControllerTest::buildSpreads_coverAlone() {
    const auto s = buildSpreads(5, true);            // [0],[1,2],[3,4]
    QCOMPARE(s.size(), 3);
    QCOMPARE(s[0].left, 0); QCOMPARE(s[0].right, -1);
    QCOMPARE(s[1].left, 1); QCOMPARE(s[1].right, 2);
    QCOMPARE(s[2].left, 3); QCOMPARE(s[2].right, 4);
}

void DualPageControllerTest::buildSpreads_fromStart() {
    const auto s = buildSpreads(5, false);           // [0,1],[2,3],[4]
    QCOMPARE(s.size(), 3);
    QCOMPARE(s[0].left, 0); QCOMPARE(s[0].right, 1);
    QCOMPARE(s[1].left, 2); QCOMPARE(s[1].right, 3);
    QCOMPARE(s[2].left, 4); QCOMPARE(s[2].right, -1);
}

void DualPageControllerTest::buildSpreads_tailOdd() {
    const auto s = buildSpreads(4, true);            // [0],[1,2],[3]
    QCOMPARE(s.size(), 3);
    QCOMPARE(s[0].right, -1);
    QCOMPARE(s[1].left, 1); QCOMPARE(s[1].right, 2);
    QCOMPARE(s[2].left, 3); QCOMPARE(s[2].right, -1);
}

void DualPageControllerTest::buildSpreads_emptyAndSingle() {
    QCOMPARE(buildSpreads(0, true).size(), 0);
    QCOMPARE(buildSpreads(0, false).size(), 0);
    const auto s = buildSpreads(1, true);
    QCOMPARE(s.size(), 1);
    QCOMPARE(s[0].left, 0); QCOMPARE(s[0].right, -1);
}

void DualPageControllerTest::spreadIndexOfPage_finds() {
    const auto s = buildSpreads(5, true);            // [0],[1,2],[3,4]
    QCOMPARE(spreadIndexOfPage(s, 3), 2);
    QCOMPARE(spreadIndexOfPage(s, 2), 1);
    QCOMPARE(spreadIndexOfPage(s, 99), 0);           // 不存在 → 0
}

void DualPageControllerTest::start_locatesStartPage() {
    DualPageController c;
    c.start(10, 5);
    const Spread sp = c.currentSpread();
    QVERIFY(sp.left == 5 || sp.right == 5);
}

void DualPageControllerTest::nextPrev_clamp() {
    DualPageController c;
    c.start(5, 0);                                   // 3 跨页
    c.goHome();
    c.prevSpread();
    QCOMPARE(c.spreadIndex(), 0);                    // 下界 clamp
    c.goEnd();
    const int last = c.spreadCount() - 1;
    c.nextSpread();
    QCOMPARE(c.spreadIndex(), last);                 // 上界 clamp
}

void DualPageControllerTest::goToPage_jumps() {
    DualPageController c;
    c.start(10, 0);
    c.goToPage(7);
    const Spread sp = c.currentSpread();
    QVERIFY(sp.left == 7 || sp.right == 7);
}

void DualPageControllerTest::setCoverAlone_keepsPage() {
    DualPageController c;
    c.start(12, 0);
    c.goToPage(6);
    c.setCoverAlone(false);                          // 切偏移后当前页仍在视图
    const Spread sp = c.currentSpread();
    QVERIFY(sp.left == 6 || sp.right == 6);
}

void DualPageControllerTest::setDirection_noReconfigure() {
    DualPageController c;
    c.start(7, 0);
    const int before = c.spreadCount();
    c.setDirection(ReadDir::RTL);
    QCOMPARE(c.spreadCount(), before);               // 方向不改配对
    QVERIFY(c.direction() == ReadDir::RTL);
}

void DualPageControllerTest::progress_endIsOne() {
    DualPageController c;
    c.start(10, 0);
    c.goEnd();
    QCOMPARE(c.progress(), 1.0);
}

QTEST_GUILESS_MAIN(DualPageControllerTest)
#include "DualPageControllerTest.moc"
