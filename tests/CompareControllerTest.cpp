// 对比选片 · 控制器纯状态 + 窗格几何。CompareController 为 ui/src 私有类，直接编译其源文件。

#include "CompareController.h"

#include <QtTest>

using namespace janus::ui;

class CompareControllerTest : public QObject {
    Q_OBJECT
private slots:
    void start_initsSlots();
    void setMode_expandsAndClampsActive();
    void loadIntoActivePane_setsSlot();
    void cycleActivePane_wraps();
    void setZoom_clamps();
    void rects_twoUp();
    void rects_fourUp();
    void slider_paneCountAndClamp();
    void setSplit_clamps();
    void splitXForCanvas_maps();
    void splitPercentForX_maps();
    void paneOfCandidate_twoUp();
    void paneOfCandidate_fourUp();
    void paneOfCandidate_afterLoad();
    void reorderCandidates_appliesPermutationAndRefills();   // C2
};

void CompareControllerTest::start_initsSlots() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 2);
    QCOMPARE(c.paneCount(), 2);
    QCOMPARE(c.candidateCount(), 6);
    QCOMPARE(c.candidateAt(0), 2);
    QCOMPARE(c.candidateAt(1), 3);
    QCOMPARE(c.activePane(), 0);
    QCOMPARE(c.zoom(), 100);
}

void CompareControllerTest::setMode_expandsAndClampsActive() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 2);
    c.setMode(CompareMode::Four);
    QCOMPARE(c.paneCount(), 4);
    QCOMPARE(c.candidateAt(2), 4);
    QCOMPARE(c.candidateAt(3), 5);
    c.setActivePane(3);
    QCOMPARE(c.activePane(), 3);
    c.setMode(CompareMode::Two);          // 收缩 -> 钳 active < 2
    QVERIFY(c.activePane() < 2);
}

void CompareControllerTest::loadIntoActivePane_setsSlot() {
    CompareController c;
    c.start({"a", "b", "c", "d", "e", "f"}, 0);
    c.setActivePane(1);
    c.loadIntoActivePane(5);
    QCOMPARE(c.candidateAt(1), 5);
    QCOMPARE(c.pathForPane(1), QStringLiteral("f"));
}

void CompareControllerTest::cycleActivePane_wraps() {
    CompareController c;
    c.start({"a", "b"}, 0);
    QCOMPARE(c.activePane(), 0);
    c.cycleActivePane(); QCOMPARE(c.activePane(), 1);
    c.cycleActivePane(); QCOMPARE(c.activePane(), 0);
}

void CompareControllerTest::setZoom_clamps() {
    CompareController c;
    c.setZoom(5);    QCOMPARE(c.zoom(), 50);
    c.setZoom(9999); QCOMPARE(c.zoom(), 400);
    c.setZoom(150);  QCOMPARE(c.zoom(), 150);
}

void CompareControllerTest::rects_twoUp() {
    const auto r = computeCompareRects(QSize(800, 600), 2, 8);
    QCOMPARE(r.size(), 2);
    QCOMPARE(r[0].width(), r[1].width());
    QCOMPARE(r[0].height(), 600);
    QCOMPARE(r[1].height(), 600);
    QVERIFY(r[1].left() >= r[0].right());
    QVERIFY(r[0].left() >= 0 && r[1].right() <= 800);
}

void CompareControllerTest::rects_fourUp() {
    const auto r = computeCompareRects(QSize(800, 600), 4, 8);
    QCOMPARE(r.size(), 4);
    QCOMPARE(r[0].size(), r[3].size());            // 对角等尺寸
    QVERIFY(r[1].left() >= r[0].right());          // 右上在右
    QVERIFY(r[2].top() >= r[0].bottom());          // 左下在下
    QVERIFY(r[3].right() <= 800 && r[3].bottom() <= 600);
}

void CompareControllerTest::slider_paneCountAndClamp() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 0);
    c.setMode(CompareMode::Four);
    c.setActivePane(3);
    c.setMode(CompareMode::Slider);
    QCOMPARE(c.paneCount(), 2);
    QVERIFY(c.activePane() < 2);
}

void CompareControllerTest::setSplit_clamps() {
    CompareController c;
    QCOMPARE(c.split(), 50);
    c.setSplit(-5);   QCOMPARE(c.split(), 0);
    c.setSplit(150);  QCOMPARE(c.split(), 100);
    c.setSplit(60);   QCOMPARE(c.split(), 60);
}

void CompareControllerTest::splitXForCanvas_maps() {
    const QRect canvas(100, 0, 800, 600);
    QCOMPARE(splitXForCanvas(canvas, 50), 500);
    QCOMPARE(splitXForCanvas(canvas, 0), 100);
    QCOMPARE(splitXForCanvas(canvas, 100), 900);
}

void CompareControllerTest::splitPercentForX_maps() {
    const QRect canvas(100, 0, 800, 600);
    QCOMPARE(splitPercentForX(canvas, 500), 50);
    QCOMPARE(splitPercentForX(canvas, 50), 0);      // 越左 -> 0
    QCOMPARE(splitPercentForX(canvas, 2000), 100);  // 越右 -> 100
    QCOMPARE(splitPercentForX(QRect(0, 0, 0, 10), 5), 0);   // 宽 0 不崩
}

void CompareControllerTest::paneOfCandidate_twoUp() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 0);
    QCOMPARE(c.paneOfCandidate(0), 0);
    QCOMPARE(c.paneOfCandidate(1), 1);
    QCOMPARE(c.paneOfCandidate(2), -1);   // 超出 paneCount(2)
}

void CompareControllerTest::paneOfCandidate_fourUp() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 0);
    c.setMode(CompareMode::Four);
    QCOMPARE(c.paneOfCandidate(2), 2);
    QCOMPARE(c.paneOfCandidate(3), 3);
}

void CompareControllerTest::paneOfCandidate_afterLoad() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 0);
    c.setActivePane(0);
    c.loadIntoActivePane(5);
    QCOMPARE(c.paneOfCandidate(5), 0);
    QCOMPARE(c.paneOfCandidate(0), -1);
}

// C2:合法排列重排候选并从新首张装填;非排列(长度/重复/越界)忽略。
void CompareControllerTest::reorderCandidates_appliesPermutationAndRefills() {
    janus::ui::CompareController c;
    c.start({QStringLiteral("a"), QStringLiteral("b"),
             QStringLiteral("c"), QStringLiteral("d")}, 0);
    c.reorderCandidates({2, 0, 3, 1});
    QCOMPARE(c.candidates(),
             (QStringList{QStringLiteral("c"), QStringLiteral("a"),
                          QStringLiteral("d"), QStringLiteral("b")}));
    QCOMPARE(c.candidateAt(0), 0);   // 新序首张起装填
    QCOMPARE(c.pathForPane(0), QStringLiteral("c"));

    const QStringList before = c.candidates();
    c.reorderCandidates({0, 1});            // 长度不符:忽略
    QCOMPARE(c.candidates(), before);
    c.reorderCandidates({0, 0, 1, 2});      // 重复:忽略
    QCOMPARE(c.candidates(), before);
    c.reorderCandidates({0, 1, 2, 9});      // 越界:忽略
    QCOMPARE(c.candidates(), before);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(CompareController, CompareControllerTest)
#include "CompareControllerTest.moc"
