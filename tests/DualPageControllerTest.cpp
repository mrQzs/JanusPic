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
    void splitVolumeSuffix_patterns();   // 片4:标题尾部卷号段拆分(顶栏 cyan 强调)
    void singlePage_eachPageAlone();     // B8-01:单页模式每页自成跨页,定位回当前页
    void spreadForPage_matchesAndTracksModeChanges();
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

// 片4(S-DUAL 顶栏强调):设计 .r-title b{color:janus-cyan} 卷号段高亮。
// 标题=目录名,卷号靠尾部启发式:第N卷/话/册/集/期/部(可无分隔)、
// Vol.N/vN/#N/纯数字(须前分隔,防「相册2024」整名误拆);拆不出 → vol 空。
void DualPageControllerTest::splitVolumeSuffix_patterns() {
    auto t = splitVolumeSuffix(QStringLiteral("蔚蓝列车 第3卷"));
    QCOMPARE(t.main, QStringLiteral("蔚蓝列车"));
    QCOMPARE(t.vol, QStringLiteral("第3卷"));

    t = splitVolumeSuffix(QStringLiteral("蔚蓝列车第十二卷"));    // 无分隔中文数字
    QCOMPARE(t.main, QStringLiteral("蔚蓝列车"));
    QCOMPARE(t.vol, QStringLiteral("第十二卷"));

    t = splitVolumeSuffix(QStringLiteral("出租车司机 第08话"));
    QCOMPARE(t.vol, QStringLiteral("第08话"));

    t = splitVolumeSuffix(QStringLiteral("Blue Train Vol.12"));
    QCOMPARE(t.main, QStringLiteral("Blue Train"));
    QCOMPARE(t.vol, QStringLiteral("Vol.12"));

    t = splitVolumeSuffix(QStringLiteral("Sketchbook v2"));
    QCOMPARE(t.main, QStringLiteral("Sketchbook"));
    QCOMPARE(t.vol, QStringLiteral("v2"));

    t = splitVolumeSuffix(QStringLiteral("旅行手账 03"));         // 前分隔+纯数字
    QCOMPARE(t.main, QStringLiteral("旅行手账"));
    QCOMPARE(t.vol, QStringLiteral("03"));

    t = splitVolumeSuffix(QStringLiteral("相册2024"));            // 无分隔纯数字:不拆
    QCOMPARE(t.main, QStringLiteral("相册2024"));
    QVERIFY(t.vol.isEmpty());

    // 复核修正(Codex 中):书名固有数字不得误拆——裸数字须前导零才视为卷号,
    // -_— 分隔不再触发西式规则。
    t = splitVolumeSuffix(QStringLiteral("Blade Runner 2049"));
    QCOMPARE(t.main, QStringLiteral("Blade Runner 2049"));
    QVERIFY(t.vol.isEmpty());
    t = splitVolumeSuffix(QStringLiteral("Windows 11"));
    QCOMPARE(t.main, QStringLiteral("Windows 11"));
    QVERIFY(t.vol.isEmpty());
    t = splitVolumeSuffix(QStringLiteral("Catch-22"));
    QCOMPARE(t.main, QStringLiteral("Catch-22"));
    QVERIFY(t.vol.isEmpty());

    // 确认轮修正(Codex 低):分隔收紧曾误伤显式前缀——两支规则分治:
    // Vol/v/# 显式前缀允许 -_— 分隔且整段消费;裸前导零仍只认空白/·。
    t = splitVolumeSuffix(QStringLiteral("Blue Train-Vol.12"));
    QCOMPARE(t.main, QStringLiteral("Blue Train"));
    QCOMPARE(t.vol, QStringLiteral("Vol.12"));
    t = splitVolumeSuffix(QStringLiteral("Sketchbook_v2"));
    QCOMPARE(t.main, QStringLiteral("Sketchbook"));
    QCOMPARE(t.vol, QStringLiteral("v2"));
    t = splitVolumeSuffix(QStringLiteral("Blue Train—#3"));
    QCOMPARE(t.main, QStringLiteral("Blue Train"));
    QCOMPARE(t.vol, QStringLiteral("#3"));
    t = splitVolumeSuffix(QStringLiteral("Blue Train - Vol.2"));   // 混合分隔整段消费,主段无尾杠
    QCOMPARE(t.main, QStringLiteral("Blue Train"));
    QCOMPARE(t.vol, QStringLiteral("Vol.2"));
    t = splitVolumeSuffix(QStringLiteral("旅行手账-03"));           // 裸前导零:- 仍不作分隔
    QCOMPARE(t.main, QStringLiteral("旅行手账-03"));
    QVERIFY(t.vol.isEmpty());

    t = splitVolumeSuffix(QStringLiteral("第3卷"));               // 拆后 main 空:不拆
    QCOMPARE(t.main, QStringLiteral("第3卷"));
    QVERIFY(t.vol.isEmpty());

    t = splitVolumeSuffix(QStringLiteral("孤山速写"));            // 无卷号
    QCOMPARE(t.main, QStringLiteral("孤山速写"));
    QVERIFY(t.vol.isEmpty());

    t = splitVolumeSuffix(QString());                             // 空入参
    QVERIFY(t.main.isEmpty());
    QVERIFY(t.vol.isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(DualPageController, DualPageControllerTest)
void DualPageControllerTest::singlePage_eachPageAlone() {
    const auto spreads = janus::ui::buildSpreads(5, true, true);
    QCOMPARE(spreads.size(), 5);
    for (int i = 0; i < spreads.size(); ++i) {
        QCOMPARE(spreads[i].left, i);
        QCOMPARE(spreads[i].right, -1);
    }
    janus::ui::DualPageController c;
    c.start(6, 0);
    c.goToPage(4);                       // [0],[1,2],[3,4],[5] → 跨页 2
    QCOMPARE(c.spreadIndex(), 2);
    QSignalSpy changed(&c, &janus::ui::DualPageController::changed);
    c.setSinglePage(true);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(c.spreadCount(), 6);
    QCOMPARE(c.currentSpread().left, 4); // 关注页保持
    c.setSinglePage(true);
    QCOMPARE(changed.count(), 1);        // 无变化不发
    c.setSinglePage(false);
    QCOMPARE(c.currentSpread().right, 4);
}

void DualPageControllerTest::spreadForPage_matchesAndTracksModeChanges() {
    janus::ui::DualPageController c;
    QCOMPARE(c.spreadForPage(0).left, -1);
    QCOMPARE(c.spreadForPage(0).right, -1);

    c.start(6, 0);
    // Default coverAlone=true: [0], [1,2], [3,4], [5]
    QCOMPARE(c.spreadForPage(0).left, 0);
    QCOMPARE(c.spreadForPage(0).right, -1);
    QCOMPARE(c.spreadForPage(2).left, 1);
    QCOMPARE(c.spreadForPage(2).right, 2);
    QCOMPARE(c.spreadForPage(5).left, 5);
    QCOMPARE(c.spreadForPage(5).right, -1);
    QCOMPARE(c.spreadForPage(-1).left, -1);
    QCOMPARE(c.spreadForPage(6).left, -1);

    c.setCoverAlone(false);
    // [0,1], [2,3], [4,5]
    QCOMPARE(c.spreadForPage(0).left, 0);
    QCOMPARE(c.spreadForPage(0).right, 1);
    QCOMPARE(c.spreadForPage(3).left, 2);
    QCOMPARE(c.spreadForPage(3).right, 3);

    c.setSinglePage(true);
    for (int p = 0; p < 6; ++p) {
        QCOMPARE(c.spreadForPage(p).left, p);
        QCOMPARE(c.spreadForPage(p).right, -1);
    }
}

#include "DualPageControllerTest.moc"
