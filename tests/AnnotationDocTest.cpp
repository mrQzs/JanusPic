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

Item rectItem(const QPoint& a, const QPoint& b, QColor c, bool solid = true) {
    Item it;
    it.type = Type::Rect;
    it.points = {a, b};
    it.color = c;
    it.fillMode = solid ? FillMode::Solid : FillMode::None;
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
    void hiddenItemSkipsRenderAndHit();
    void stepNumberAutoIncrementBasis();
    void highlightDarkensByMultiply();
    void blurSoftensRegion();
    void coverFillsRegionWithInk();
    void calloutRendersBoxAndHits();
    void arrowCapNoneOmitsHead();

// ---- 16h:高位深底图 premul 画布中转(设计 D8)----

void deepFlattenKeepsRgba64AndUntouchedPixels() {
    QImage base(40, 30, QImage::Format_RGBA64);
    for (int y = 0; y < 30; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(base.scanLine(y));
        for (int x = 0; x < 40; ++x)
            row[x] = qRgba64(quint16(3000 + x * 1500), 20001, 8888, 65535);
    }
    Document doc;
    doc.add(rectItem(QPoint(25, 5), QPoint(38, 15), QColor(255, 0, 0)));
    const QImage out = doc.flatten(base);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    // 未标注区:位级保真。
    const QRgba64 far0 = reinterpret_cast<const QRgba64*>(out.constScanLine(25))[3];
    QCOMPARE(far0.red(), quint16(3000 + 3 * 1500));
    QCOMPARE(far0.green(), quint16(20001));
    // 标注区:被填充色覆盖。
    const QRgba64 inRect = reinterpret_cast<const QRgba64*>(out.constScanLine(10))[30];
    QVERIFY(inRect.red() > 60000);
    QVERIFY(inRect.green() < 5000);
}

void deepFlattenSemiTransparentItemBlendsInDeepDomain() {
    // 16h 复核补充:半透明标注 opacity 混合在 16-bit 域完成(非 257 倍数)。
    QImage base(30, 30, QImage::Format_RGBA64);
    for (int y = 0; y < 30; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(base.scanLine(y));
        for (int x = 0; x < 30; ++x) row[x] = qRgba64(20000, 20000, 20000, 65535);
    }
    Document doc;
    Item it = rectItem(QPoint(5, 5), QPoint(25, 25), QColor(255, 255, 255));
    it.opacity = 0.5;
    doc.add(it);
    const QImage out = doc.flatten(base);
    const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(15))[15];
    QVERIFY(o.red() > 30000 && o.red() < 55000);   // 半混中间值
    QVERIFY(o.red() % 257 != 0);                    // 16-bit 域混合
}

void deepFlattenBlurItemRuns() {
    QImage base(64, 48, QImage::Format_RGBA64);
    for (int y = 0; y < 48; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(base.scanLine(y));
        for (int x = 0; x < 64; ++x) {
            const quint16 v = quint16((x * 137 + y * 91) % 60000);
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    Document doc;
    Item it;
    it.type = Type::Blur;
    it.points = {QPoint(8, 8), QPoint(40, 32)};
    doc.add(it);
    const QImage out = doc.flatten(base);   // blurRegion 全 QImage API,位深无关
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    QCOMPARE(out.size(), base.size());
}

void hiDpiBaseImageRendersAtPhysicalCoordinatesAndPreservesDpr() {
    QImage base8(240, 180, QImage::Format_ARGB32);
    base8.fill(Qt::white);
    for (int y = 0; y < 180; ++y) {
        for (int x = 140; x < 230; ++x) {
            base8.setPixelColor(x, y, (((x / 2) + (y / 2)) & 1) ? Qt::black : Qt::white);
        }
    }
    base8.setDevicePixelRatio(2.0);

    Document doc8;
    doc8.add(rectItem(QPoint(40, 30), QPoint(100, 80), QColor(255, 0, 0), /*solid=*/true));
    Item blurIt;
    blurIt.type = Type::Blur;
    blurIt.blurMode = BlurMode::Blur;
    blurIt.blurStrength = 10;
    blurIt.points = {QPoint(145, 90), QPoint(215, 150)};
    doc8.add(blurIt);

    const QImage out8 = doc8.flatten(base8);
    QCOMPARE(out8.size(), QSize(240, 180));
    QCOMPARE(out8.devicePixelRatio(), 2.0);
    // Physical (50, 40) inside [40..100, 30..80] MUST be painted red (not shifted 2x to [80..200, 60..160])
    QCOMPARE(out8.pixelColor(50, 40), QColor(255, 0, 0));
    QCOMPARE(out8.pixelColor(90, 70), QColor(255, 0, 0));
    QCOMPARE(out8.pixelColor(120, 120), QColor(Qt::white));
    // Physical blur region [145..215, 90..150] MUST smooth the checker at (170, 110) while keeping (170, 30) sharp
    QVERIFY(qAbs(out8.pixelColor(170, 110).red() - out8.pixelColor(172, 110).red()) < 100);
    QVERIFY(qAbs(out8.pixelColor(170, 30).red() - out8.pixelColor(172, 30).red()) > 200);

    // 16-bit deep RGBA64 base image with DPR = 2.0
    QImage base16(240, 180, QImage::Format_RGBA64);
    base16.fill(Qt::white);
    base16.setDevicePixelRatio(2.0);

    Document doc16;
    doc16.add(rectItem(QPoint(40, 30), QPoint(100, 80), QColor(255, 0, 0), /*solid=*/true));
    const QImage out16 = doc16.flatten(base16);
    QCOMPARE(out16.format(), QImage::Format_RGBA64);
    QCOMPARE(out16.size(), QSize(240, 180));
    QCOMPARE(out16.devicePixelRatio(), 2.0);
    const QRgba64 hitPx = reinterpret_cast<const QRgba64*>(out16.constScanLine(40))[50];
    const QRgba64 outsidePx = reinterpret_cast<const QRgba64*>(out16.constScanLine(120))[120];
    QVERIFY(hitPx.red() > 60000 && hitPx.green() < 2000);
    QCOMPARE(outsidePx.green(), quint16(65535));
}

void highDpiMetadataAndCustomDotsPerMeterKeepTextWithinBackplateAndPreserveMetadata() {
    QImage base(320, 160, QImage::Format_ARGB32);
    base.fill(Qt::white);
    base.setDevicePixelRatio(1.5);
    base.setDotsPerMeterX(11811); // 300 DPI pHYs
    base.setDotsPerMeterY(11811);

    Document doc;
    Item txt;
    txt.type = Type::Text;
    txt.points = {QPoint(28, 52)};
    txt.text = QStringLiteral("Retina 300dpi\nLine Two");
    txt.fontPointSize = 18;
    txt.textBackplate = true;
    txt.color = QColor(255, 0, 0);
    const int textId = doc.add(txt);

    const QImage out = doc.flatten(base);
    QCOMPARE(out.size(), QSize(320, 160));
    QCOMPARE(out.devicePixelRatio(), 1.5);
    QCOMPARE(out.dotsPerMeterX(), 11811);
    QCOMPARE(out.dotsPerMeterY(), 11811);

    // Every painted non-white pixel must stay inside (or within 2px AA fringe of) the hitTest backplate box,
    // proving 300-DPI dotsPerMeter did NOT blow up QPainter::drawText 3.1x outside the 96-DPI backplate.
    int paintedCount = 0;
    for (int y = 0; y < out.height(); ++y) {
        for (int x = 0; x < out.width(); ++x) {
            if (out.pixelColor(x, y) != QColor(Qt::white)) {
                ++paintedCount;
                const bool nearHitBox = (doc.hitTest(QPoint(x, y)) == textId)
                    || (doc.hitTest(QPoint(std::max(0, x - 2), y)) == textId)
                    || (doc.hitTest(QPoint(x, std::max(0, y - 2))) == textId)
                    || (doc.hitTest(QPoint(std::min(319, x + 2), y)) == textId)
                    || (doc.hitTest(QPoint(x, std::min(159, y + 2))) == textId);
                QVERIFY2(nearHitBox,
                         qPrintable(QStringLiteral("Painted text pixel (%1,%2) overflowed outside text hit box!")
                                        .arg(x).arg(y)));
            }
        }
    }
    QVERIFY(paintedCount > 50);
}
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
    ell.fillMode = FillMode::None;
    ell.lineWidth = 2;
    const int id = doc.add(ell);

    QCOMPARE(doc.hitTest(QPoint(30, 0)), id);    // 顶部描边附近
    QCOMPARE(doc.hitTest(QPoint(30, 20)), -1);   // 空心中心：不命中

    // 填充椭圆则中心命中。
    Item filled = ell;
    filled.fillMode = FillMode::Solid;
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
    doc.add(rectItem({10, 10}, {20, 20}, QColor(0, 128, 0), /*solid=*/true));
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

void AnnotationDocTest::hiddenItemSkipsRenderAndHit() {
    Document doc;
    const int id = doc.add(rectItem({10, 10}, {30, 30}, QColor(200, 0, 0)));
    QVERIFY(doc.setVisible(id, false));
    // 隐藏：flatten 不渲染、hitTest 不命中。
    const QImage flat = doc.flatten(whiteBase());
    QCOMPARE(flat.pixelColor(20, 20), QColor(Qt::white));
    QCOMPARE(doc.hitTest(QPoint(20, 20)), -1);
    QVERIFY(doc.setVisible(id, true));
    QCOMPARE(doc.hitTest(QPoint(20, 20)), id);
}

void AnnotationDocTest::stepNumberAutoIncrementBasis() {
    Document doc;
    QCOMPARE(doc.maxStepNumber(), 0);
    annotation::Item n1;
    n1.type = Type::StepNumber;
    n1.number = 1;
    n1.points = {QPoint(10, 10)};
    doc.add(n1);
    annotation::Item n5 = n1;
    n5.number = 5;
    n5.points = {QPoint(40, 10)};
    doc.add(n5);
    QCOMPARE(doc.maxStepNumber(), 5);
    // 圆徽渲染：中心为本色。
    n1.color = QColor(0xe8, 0x48, 0x3c);
    Document doc2;
    doc2.add(n1);
    const QImage flat = doc2.flatten(whiteBase());
    QCOMPARE(flat.pixelColor(10, 10).red() > 150, true);
}

void AnnotationDocTest::highlightDarkensByMultiply() {
    Document doc;
    annotation::Item hl;
    hl.type = Type::Highlight;
    hl.color = QColor(0xf2, 0xc3, 0x4a);   // 设计高亮黄
    hl.points = {QPoint(5, 5), QPoint(40, 30)};
    doc.add(hl);
    const QImage flat = doc.flatten(whiteBase());
    const QColor inside = flat.pixelColor(20, 18);
    // 正片叠底半透明：白底应被压暗且偏色（蓝通道显著下降）。
    QVERIFY(inside.blue() < 250);
    QVERIFY(inside != QColor(Qt::white));
    QCOMPARE(flat.pixelColor(2, 2), QColor(Qt::white));   // 区域外不动
}

void AnnotationDocTest::coverFillsRegionWithInk() {
    // B4-03「遮挡」:区域整块盖成墨色,区域外不动。
    Document doc;
    annotation::Item cover;
    cover.type = Type::Blur;
    cover.blurMode = annotation::BlurMode::Cover;
    cover.points = {QPoint(8, 8), QPoint(40, 32)};
    doc.add(cover);
    const QImage flat = doc.flatten(whiteBase(64, 48));
    QCOMPARE(flat.pixelColor(20, 20), QColor(0x1c, 0x24, 0x30));
    QCOMPARE(flat.pixelColor(50, 40), QColor(Qt::white));
}

void AnnotationDocTest::blurSoftensRegion() {
    // 棋盘细节区域柔化后应变均匀（相邻像素差异消失）。
    QImage base(64, 48, QImage::Format_ARGB32);
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            base.setPixelColor(x, y, ((x + y) % 2) ? Qt::black : Qt::white);
    Document doc;
    annotation::Item blur;
    blur.type = Type::Blur;
    blur.points = {QPoint(8, 8), QPoint(56, 40)};
    doc.add(blur);
    const QImage flat = doc.flatten(base);
    // 区域内相邻像素不再黑白交替（被块状均值化为灰）。
    const QColor a = flat.pixelColor(24, 24);
    const QColor b = flat.pixelColor(25, 24);
    QVERIFY(qAbs(a.red() - b.red()) < 100);
    // 区域外棋盘保持锐利。
    QVERIFY(qAbs(flat.pixelColor(2, 2).red()
                 - flat.pixelColor(3, 2).red()) > 200);
}

void AnnotationDocTest::calloutRendersBoxAndHits() {
    Document doc;
    annotation::Item co;
    co.type = Type::Callout;
    co.text = QStringLiteral("桅杆高光溢出");
    co.text2 = QStringLiteral("建议 高光 −20");
    co.fontPointSize = 10;
    co.points = {QPoint(10, 6), QPoint(40, 44)};
    const int id = doc.add(co);
    const QImage flat = doc.flatten(whiteBase(128, 96));
    // 气泡白底框内应有非白像素（描边/文字），框左上角命中。
    QCOMPARE(doc.hitTest(QPoint(14, 10)), id);
    bool nonWhite = false;
    for (int y = 6; y < 40 && !nonWhite; ++y)
        for (int x = 10; x < 120 && !nonWhite; ++x)
            if (flat.pixelColor(x, y) != QColor(Qt::white)) nonWhite = true;
    QVERIFY(nonWhite);
}

void AnnotationDocTest::arrowCapNoneOmitsHead() {
    // 端点=无：箭头退化为纯直线（终点附近无三角填充）。
    annotation::Item arrow;
    arrow.type = Type::Arrow;
    arrow.color = QColor(200, 0, 0);
    arrow.lineWidth = 1;
    arrow.points = {QPoint(4, 24), QPoint(56, 24)};
    arrow.arrowCap = annotation::ArrowCap::None;
    Document none;
    none.add(arrow);
    const QImage flatNone = none.flatten(whiteBase(64, 48));
    arrow.arrowCap = annotation::ArrowCap::Single;
    Document single;
    single.add(arrow);
    const QImage flatSingle = single.flatten(whiteBase(64, 48));
    // 单向端点在终点上方有三角红像素；无端点则该处为白。
    // tip=(56,24) len=8:x=53 处三角 y∈[22.6,25.4];1px 线仅盖 y=24,
    // 故 (53,23) 无端点时为白、单向端点时为三角红。
    QCOMPARE(flatNone.pixelColor(53, 23), QColor(Qt::white));
    QVERIFY(flatSingle.pixelColor(53, 23) != QColor(Qt::white));
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(AnnotationDoc, AnnotationDocTest)
#include "AnnotationDocTest.moc"
