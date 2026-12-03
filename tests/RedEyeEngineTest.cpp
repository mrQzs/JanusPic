// P20 RedEyeEngine：红眼像素判定（红相高饱和）、圆形区域内修正去红、
// 区域外/非红不动、强度控制、半径裁剪、alpha 保持、退化输入安全。

#include "RedEyeEngine.h"

#include <QtTest>

using namespace redeye;

namespace {

QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

}  // namespace

class RedEyeEngineTest : public QObject {
    Q_OBJECT
private slots:
    void detectsRedEyePixels();
    void rejectsNonRedPixels();
    void correctionRemovesRedInCircle();
    void outsideCircleUntouched();
    void nonRedInsideCircleUntouched();
    void strengthControlsAmount();
    void alphaPreserved();
    void degenerateInputsSafe();
    void noChangeReturnsSourceUnchanged();
};

void RedEyeEngineTest::detectsRedEyePixels() {
    QVERIFY(isRedEyePixel(220, 30, 30));    // 鲜红
    QVERIFY(isRedEyePixel(200, 60, 50));    // 偏红
}

void RedEyeEngineTest::rejectsNonRedPixels() {
    QVERIFY(!isRedEyePixel(30, 30, 30));     // 暗灰（自然瞳孔）
    QVERIFY(!isRedEyePixel(240, 240, 240));  // 白（高光）
    QVERIFY(!isRedEyePixel(40, 200, 40));    // 绿
    QVERIFY(!isRedEyePixel(40, 40, 200));    // 蓝
    QVERIFY(!isRedEyePixel(200, 180, 180));  // 低饱和肤色（不应误判）
}

void RedEyeEngineTest::correctionRemovesRedInCircle() {
    QImage img = solid(40, 40, QColor(210, 35, 35));   // 整图红眼红
    const QImage out = correct(img, QPoint(20, 20), 10, 1.0);
    const QColor c = out.pixelColor(20, 20);
    QVERIFY2(!isRedEyePixel(c.red(), c.green(), c.blue()), "圆心红应被去除");
    // 去红后 R 不再显著高于 G/B（去饱和压暗）。
    QVERIFY(c.red() <= qMax(c.green(), c.blue()) + 20);
}

void RedEyeEngineTest::outsideCircleUntouched() {
    QImage img = solid(40, 40, QColor(210, 35, 35));
    const QImage out = correct(img, QPoint(20, 20), 5, 1.0);
    // 角落远在半径外 → 保持原红。
    QCOMPARE(out.pixelColor(0, 0), QColor(210, 35, 35));
}

void RedEyeEngineTest::nonRedInsideCircleUntouched() {
    QImage img = solid(40, 40, QColor(60, 120, 200));   // 蓝，非红
    const QImage out = correct(img, QPoint(20, 20), 15, 1.0);
    QCOMPARE(out.pixelColor(20, 20), QColor(60, 120, 200));   // 非红像素不动
}

void RedEyeEngineTest::strengthControlsAmount() {
    QImage img = solid(40, 40, QColor(210, 35, 35));
    const int full = correct(img, QPoint(20, 20), 10, 1.0).pixelColor(20, 20).red();
    const int half = correct(img, QPoint(20, 20), 10, 0.5).pixelColor(20, 20).red();
    // 半强度保留更多原红：half 的 R 应高于 full。
    QVERIFY2(half > full, "强度越低保留越多红");
    QVERIFY(half < 210);
}

void RedEyeEngineTest::alphaPreserved() {
    QImage img = solid(40, 40, QColor(210, 35, 35, 150));
    QCOMPARE(correct(img, QPoint(20, 20), 10, 1.0).pixelColor(20, 20).alpha(), 150);
}

void RedEyeEngineTest::degenerateInputsSafe() {
    QImage img = solid(20, 20, QColor(210, 35, 35));
    QCOMPARE(correct(img, QPoint(10, 10), 0, 1.0), img);    // radius<1 原样
    QVERIFY(correct(QImage(), QPoint(0, 0), 5, 1.0).isNull());
    // 圆心在界外但部分圆覆盖图内：不崩溃。
    QVERIFY(!correct(img, QPoint(-2, -2), 8, 1.0).isNull());
}

// 回归（Codex review P2）：圆内无红眼像素时，必须原样返回源（含格式），
// 否则上层因格式变化（RGB32→ARGB32）误判为有效编辑并推空撤销项。
void RedEyeEngineTest::noChangeReturnsSourceUnchanged() {
    QImage rgb32(40, 40, QImage::Format_RGB32);
    rgb32.fill(QColor(60, 120, 200));   // 蓝，无红眼
    const QImage out = correct(rgb32, QPoint(20, 20), 15, 1.0);
    QCOMPARE(out.format(), QImage::Format_RGB32);
    QCOMPARE(out, rgb32);
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(RedEyeEngine, RedEyeEngineTest)
#include "RedEyeEngineTest.moc"
