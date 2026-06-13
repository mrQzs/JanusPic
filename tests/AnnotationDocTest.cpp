// P17 标注文档：add/remove/move、命中测试（最顶层）、z-order 置顶、
// 扁平化渲染（矩形填充/线条/z 叠放/不透明度）。

#include "AnnotationDoc.h"

#include <QtTest>

using namespace annotation;

namespace {

QImage whiteBase(int w = 40, int h = 40) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(Qt::white);
    return img;
}

Item rectItem(const QPoint& a, const QPoint& b, QColor c, bool filled = true) {
    Item it;
    it.type = Type::Rect;
    it.points = {a, b};
    it.color = c;
    it.filled = filled;
    it.lineWidth = 2;
    return it;
}

}  // namespace

class AnnotationDocTest : public QObject {
    Q_OBJECT
private slots:
    void addAssignsStableIdsAndCounts();
    void removeDropsItem();
    void moveTranslatesPoints();
    void hitTestReturnsTopmost();
    void hitTestMissReturnsMinusOne();
    void hitTestLineIsShapeAware();
    void hitTestOutlinedEllipseHollowCenter();
    void raiseToTopChangesZAndHit();
    void flattenFilledRectPaintsRegion();
    void flattenRespectsZOrder();
    void flattenOpacityBlends();
    void flattenEmptyReturnsCopy();
};

void AnnotationDocTest::addAssignsStableIdsAndCounts() {
    Document doc;
    const int id1 = doc.add(rectItem({1, 1}, {5, 5}, Qt::red));
    const int id2 = doc.add(rectItem({2, 2}, {6, 6}, Qt::blue));
    QVERIFY(id1 > 0);
    QVERIFY(id2 > 0);
    QVERIFY(id1 != id2);
    QCOMPARE(doc.count(), 2);
    QVERIFY(doc.item(id1) != nullptr);
    QCOMPARE(doc.item(id1)->color, QColor(Qt::red));
}

void AnnotationDocTest::removeDropsItem() {
    Document doc;
    const int id = doc.add(rectItem({1, 1}, {5, 5}, Qt::red));
    QVERIFY(doc.remove(id));
    QCOMPARE(doc.count(), 0);
    QVERIFY(doc.item(id) == nullptr);
    QVERIFY(!doc.remove(id));        // 重复删除返回 false
    QVERIFY(!doc.remove(999));       // 未知 id
}

void AnnotationDocTest::moveTranslatesPoints() {
    Document doc;
    const int id = doc.add(rectItem({1, 1}, {5, 5}, Qt::red));
    QVERIFY(doc.move(id, QPoint(10, 20)));
    QCOMPARE(doc.item(id)->points.at(0), QPoint(11, 21));
    QCOMPARE(doc.item(id)->points.at(1), QPoint(15, 25));
    QVERIFY(!doc.move(999, QPoint(1, 1)));
}

void AnnotationDocTest::hitTestReturnsTopmost() {
    Document doc;
    const int lower = doc.add(rectItem({0, 0}, {20, 20}, Qt::red));
    const int upper = doc.add(rectItem({10, 10}, {30, 30}, Qt::blue));
    // (15,15) 同时落在两者，应命中后添加（更顶层）的 upper。
    QCOMPARE(doc.hitTest(QPoint(15, 15)), upper);
    // (5,5) 仅在 lower。
    QCOMPARE(doc.hitTest(QPoint(5, 5)), lower);
}

void AnnotationDocTest::hitTestMissReturnsMinusOne() {
    Document doc;
    doc.add(rectItem({0, 0}, {10, 10}, Qt::red));
    QCOMPARE(doc.hitTest(QPoint(30, 30)), -1);
}

// 回归（Codex review P2）：线/箭头按线段几何命中，非粗包围盒。
void AnnotationDocTest::hitTestLineIsShapeAware() {
    Document doc;
    Item line;
    line.type = Type::Line;
    line.points = {QPoint(0, 0), QPoint(100, 100)};
    line.lineWidth = 3;
    const int id = doc.add(line);

    QCOMPARE(doc.hitTest(QPoint(50, 50)), id);    // 线上
    QCOMPARE(doc.hitTest(QPoint(52, 49)), id);    // 线附近（容差内）
    QCOMPARE(doc.hitTest(QPoint(0, 100)), -1);    // 对角另一端：包围盒内但远离线 → 不命中
    QCOMPARE(doc.hitTest(QPoint(100, 0)), -1);
}

// 回归（Codex review P2）：描边椭圆只在描边附近命中，空心中心不命中。
void AnnotationDocTest::hitTestOutlinedEllipseHollowCenter() {
    Document doc;
    Item ell;
    ell.type = Type::Ellipse;
    ell.points = {QPoint(0, 0), QPoint(60, 40)};
    ell.filled = false;
    ell.lineWidth = 2;
    const int id = doc.add(ell);

    QCOMPARE(doc.hitTest(QPoint(30, 0)), id);    // 顶部描边附近
    QCOMPARE(doc.hitTest(QPoint(30, 20)), -1);   // 空心中心：不命中

    // 填充椭圆则中心命中。
    Item filled = ell;
    filled.filled = true;
    Document doc2;
    const int id2 = doc2.add(filled);
    QCOMPARE(doc2.hitTest(QPoint(30, 20)), id2);
}

void AnnotationDocTest::raiseToTopChangesZAndHit() {
    Document doc;
    const int lower = doc.add(rectItem({0, 0}, {20, 20}, Qt::red));
    const int upper = doc.add(rectItem({10, 10}, {30, 30}, Qt::blue));
    QCOMPARE(doc.hitTest(QPoint(15, 15)), upper);
    QVERIFY(doc.raiseToTop(lower));
    QCOMPARE(doc.hitTest(QPoint(15, 15)), lower);   // 置顶后 lower 命中
    QCOMPARE(doc.idsByZ().last(), lower);            // z 顶端
}

void AnnotationDocTest::flattenFilledRectPaintsRegion() {
    Document doc;
    doc.add(rectItem({10, 10}, {20, 20}, QColor(0, 128, 0), /*filled=*/true));
    const QImage out = doc.flatten(whiteBase());
    QCOMPARE(out.size(), QSize(40, 40));
    QCOMPARE(out.pixelColor(15, 15), QColor(0, 128, 0));   // 区域内填充
    QCOMPARE(out.pixelColor(2, 2), QColor(255, 255, 255)); // 区域外原样
}

void AnnotationDocTest::flattenRespectsZOrder() {
    Document doc;
    doc.add(rectItem({5, 5}, {30, 30}, QColor(200, 0, 0), true));      // 底
    doc.add(rectItem({10, 10}, {25, 25}, QColor(0, 0, 200), true));    // 顶
    const QImage out = doc.flatten(whiteBase());
    QCOMPARE(out.pixelColor(17, 17), QColor(0, 0, 200));   // 重叠处显示顶层蓝
    QCOMPARE(out.pixelColor(7, 7), QColor(200, 0, 0));     // 仅底层处红
}

void AnnotationDocTest::flattenOpacityBlends() {
    Document doc;
    Item it = rectItem({0, 0}, {39, 39}, QColor(255, 0, 0), true);
    it.opacity = 0.5;   // 半透明（马克笔）
    doc.add(it);
    const QImage out = doc.flatten(whiteBase());
    const QColor c = out.pixelColor(20, 20);
    // 0.5*红 + 0.5*白 ≈ (255,128,128)。
    QCOMPARE(c.red(), 255);
    QVERIFY(qAbs(c.green() - 128) <= 4);
}

void AnnotationDocTest::flattenEmptyReturnsCopy() {
    Document doc;
    const QImage base = whiteBase();
    QCOMPARE(doc.flatten(base), base);
    QVERIFY(doc.flatten(QImage()).isNull());
}

QTEST_MAIN(AnnotationDocTest)
#include "AnnotationDocTest.moc"
