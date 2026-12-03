#include "GestureRecognizer.h"
#include "GestureActions.h"

#include <QtTest>
#include <QCoreApplication>
#include <QPoint>
#include <QVector>

using janus::ui::GestureRecognizer;
namespace GestureActions = janus::ui::GestureActions;

// F35 片1:方向序列识别纯核心(设计 T1:锚点阈值+同向折叠+45° 轴向迟滞
// 1.3×)。全部合成点列,离线穷举。
class GestureRecognizerTest : public QObject {
    Q_OBJECT
private slots:
    void straightLinesFourDirections();
    void lShapeTurnsWithHysteresis();
    void reversalProducesTwoSegments();
    void sameAxisReversalNoHysteresis();
    void diagonalReversalUsesBareAxisJudgement();
    void hysteresisExactBoundaryFlips();
    void hugeCoordinatesNoOverflow();
    void jitterBelowThresholdProducesNothing();
    void nearDiagonalStaysSingleSegment();
    void exactDiagonalFirstSegmentIsVertical();
    void shortStrokeIsEmpty();
    void overflowBeyondSixSegments();
    void sensitivityThresholds();
    void incrementalMatchesPureFunction();
    void sequenceValidation();
    void actionCatalogCoversDefaults();
};

void GestureRecognizerTest::straightLinesFourDirections() {
    const int m = 40;
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {60, 0}}, m),
             QStringLiteral("R"));
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {-60, 0}}, m),
             QStringLiteral("L"));
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {0, -60}}, m),
             QStringLiteral("U"));   // 屏幕坐标 y 向下:dy<0 = 上
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {0, 60}}, m),
             QStringLiteral("D"));
}

void GestureRecognizerTest::lShapeTurnsWithHysteresis() {
    // 明确直角转向:垂直分量绝对占优(≥1.3×),迟滞放行。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {60, 0}, {60, 60}}, 40),
             QStringLiteral("RD"));
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {0, 60}, {60, 60}}, 40),
             QStringLiteral("DR"));
}

void GestureRecognizerTest::reversalProducesTwoSegments() {
    // 折返 UD:同向折叠推进锚点,反向段从最近锚点重新累计(一审确认语义)。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {0, -50}, {0, 10}}, 40),
             QStringLiteral("UD"));
}

void GestureRecognizerTest::sameAxisReversalNoHysteresis() {
    // 同轴反向(R→L)无迟滞:符号明确反转,不存在 45° 歧义(设计 T1)。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {50, 0}, {-10, 0}}, 40),
             QStringLiteral("RL"));
}

void GestureRecognizerTest::diagonalReversalUsesBareAxisJudgement() {
    // 复核修正回归(片1中1):沿轴符号反转=新笔画,裸判主轴——原实现
    // R 后 (-50,-60) 被迟滞粘成 L(600<650),契约要 U。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {50, 0}, {0, -60}}, 40),
             QStringLiteral("RU"));   // R 段后向左上折返,垂直占优 → U
    // 垂直对称:U 后向右下折返,水平占优 → R(裸判 60>50)。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {0, -50}, {60, 0}}, 40),
             QStringLiteral("UR"));
}

void GestureRecognizerTest::hysteresisExactBoundaryFlips() {
    // 恰 1.3× 边界锁定(片1低):lastHorizontal 时条件为 ady*10 < adx*13,
    // 相等(40,52)不满足 < → 转垂直;差一像素(40,51)维持水平。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {60, 0}, {100, 52}}, 40),
             QStringLiteral("RD"));
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {60, 0}, {100, 51}}, 40),
             QStringLiteral("R"));
    // lastVertical 对称:条件 adx*10 >= ady*13,相等(52,40)→ 转水平。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {0, 60}, {52, 100}}, 40),
             QStringLiteral("DR"));
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {0, 60}, {51, 100}}, 40),
             QStringLiteral("D"));
}

void GestureRecognizerTest::hugeCoordinatesNoOverflow() {
    // 复核修正回归(片1中2):int 平方/abs*13 溢出 UB——极端坐标下超长
    // 笔画必须仍被正确识别(负锚点+十万级位移)。
    QCOMPARE(GestureRecognizer::recognize(
                 {{-100000, -100000}, {100000, -100000}}, 40),
             QStringLiteral("R"));
    QCOMPARE(GestureRecognizer::recognize(
                 {{100000, 100000}, {100000, -100000}, {-100000, -100000}}, 64),
             QStringLiteral("UL"));
}

void GestureRecognizerTest::jitterBelowThresholdProducesNothing() {
    // 阈值内乱抖:任何点距锚点 < minSeg,不产生方向。
    QVector<QPoint> pts{{0, 0}};
    for (int i = 1; i <= 30; ++i)
        pts.append({(i % 2) ? 20 : -20, (i % 3) ? 15 : -15});
    QCOMPARE(GestureRecognizer::recognize(pts, 40), QString());
}

void GestureRecognizerTest::nearDiagonalStaysSingleSegment() {
    // 一审中4 指定回归:45° 两侧反复跨界的东北直线——裸 |dx|>|dy| 会震荡出
    // RURU;迟滞 1.3× 下保持首判方向单段。
    QCOMPARE(GestureRecognizer::recognize(
                 {{0, 0}, {44, -46}, {90, -90}, {134, -136}, {180, -180}}, 40),
             QStringLiteral("U"));
    // 一审复现例原文:(0,0)→(41,-39)→(80,-80) 裸判得 RU;迟滞后保持 R。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {41, -39}, {80, -80}}, 40),
             QStringLiteral("R"));
}

void GestureRecognizerTest::exactDiagonalFirstSegmentIsVertical() {
    // |dx|==|dy| 精确 45° 首段:裸判 |dx|>|dy| 为 false → 垂直(文档化行为,
    // 不悬空)。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {50, 50}}, 40),
             QStringLiteral("D"));
}

void GestureRecognizerTest::shortStrokeIsEmpty() {
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {39, 0}}, 40), QString());
    QCOMPARE(GestureRecognizer::recognize({{0, 0}}, 40), QString());
    QCOMPARE(GestureRecognizer::recognize({}, 40), QString());
}

void GestureRecognizerTest::overflowBeyondSixSegments() {
    // 7 段折线(RDRDRDR):超上限 → overflow,序列作废(HUD 未识别/不派发)。
    QVector<QPoint> pts{{0, 0}};
    QPoint cur(0, 0);
    for (int i = 0; i < 7; ++i) {
        cur += (i % 2 == 0) ? QPoint(60, 0) : QPoint(0, 60);
        pts.append(cur);
    }
    GestureRecognizer rec;
    rec.begin(pts.first(), 40);
    for (int i = 1; i < pts.size(); ++i) rec.addPoint(pts.at(i));
    QVERIFY(rec.overflowed());
    QCOMPARE(rec.sequence(), QString());
    QCOMPARE(GestureRecognizer::recognize(pts, 40), QString());
    // 恰好 6 段:合法。
    QVector<QPoint> six{{0, 0}};
    cur = QPoint(0, 0);
    for (int i = 0; i < 6; ++i) {
        cur += (i % 2 == 0) ? QPoint(60, 0) : QPoint(0, 60);
        six.append(cur);
    }
    QCOMPARE(GestureRecognizer::recognize(six, 40), QStringLiteral("RDRDRD"));
}

void GestureRecognizerTest::sensitivityThresholds() {
    QCOMPARE(GestureRecognizer::minSegForSensitivity(0), 64);   // 低
    QCOMPARE(GestureRecognizer::minSegForSensitivity(1), 40);   // 中
    QCOMPARE(GestureRecognizer::minSegForSensitivity(2), 26);   // 高
    QCOMPARE(GestureRecognizer::minSegForSensitivity(-3), 40);  // 越界钳默认
    QCOMPARE(GestureRecognizer::minSegForSensitivity(9), 40);
    // 45px 笔画:低灵敏度(64)识别不出,中(40)识别出——录制一致性的根基
    // (一审中7 场景)。
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {45, 0}}, 64), QString());
    QCOMPARE(GestureRecognizer::recognize({{0, 0}, {45, 0}}, 40),
             QStringLiteral("R"));
}

void GestureRecognizerTest::incrementalMatchesPureFunction() {
    // 增量(实时 HUD 路径)与纯函数(录制/测试路径)同实现同结果。
    const QVector<QPoint> pts{{0, 0},   {60, 5},   {65, 70},  {10, 75},
                              {5, 10},  {70, 15},  {75, 80}};
    GestureRecognizer rec;
    rec.begin(pts.first(), 26);
    for (int i = 1; i < pts.size(); ++i) rec.addPoint(pts.at(i));
    QCOMPARE(rec.sequence(), GestureRecognizer::recognize(pts, 26));
    QVERIFY(!rec.sequence().isEmpty());
}

void GestureRecognizerTest::sequenceValidation() {
    QVERIFY(GestureRecognizer::isValidSequence(QStringLiteral("R")));
    QVERIFY(GestureRecognizer::isValidSequence(QStringLiteral("DRDRDR")));
    QVERIFY(!GestureRecognizer::isValidSequence(QString()));           // 空
    QVERIFY(!GestureRecognizer::isValidSequence(QStringLiteral("RR"))); // 相邻重复:
        // recognizer 折叠后不可能产出,接受即死映射(一审低9)
    QVERIFY(!GestureRecognizer::isValidSequence(QStringLiteral("RX")));  // 非法字符
    QVERIFY(!GestureRecognizer::isValidSequence(QStringLiteral("ru")));  // 小写不收
    QVERIFY(!GestureRecognizer::isValidSequence(
        QStringLiteral("RDRDRDR")));   // 超长(7)
}

void GestureRecognizerTest::actionCatalogCoversDefaults() {
    // 目录须覆盖默认 7 映射的全部动作 + find 未知返 nullptr。
    for (const char* id : {"next", "prev", "zoom-in", "zoom-out", "close",
                           "refresh", "rotate-cw"}) {
        const auto* info = GestureActions::find(QLatin1String(id));
        QVERIFY2(info, id);
        QVERIFY(!info->title.isEmpty());
        QVERIFY(!info->iconId.isEmpty());
    }
    QVERIFY(!GestureActions::find(QStringLiteral("no-such-action")));
    QVERIFY(GestureActions::all().size() >= 7);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(GestureRecognizer) {
    QCoreApplication app(argc, argv);
    GestureRecognizerTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "GestureRecognizerTest.moc"
