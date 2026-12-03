// P11 GeometryEngine：90°系旋转像素级断言、翻转、裁剪钳制、任意角旋转
// （T11:imgkernel Lanczos4,扩展画布尺寸公式与保持尺寸两种模式,
// 全配置可用——3 处 OpenCV QSKIP 已随换实现摘除转硬断言）。

#include "GeometryEngine.h"

#include <QtMath>
#include <QtTest>

namespace {

// 2x3 测试图：每个像素唯一颜色，便于像素级断言旋转结果。
// 布局（行优先）：
//   (0,0)=R  (1,0)=G
//   (0,1)=B  (1,1)=Y
//   (0,2)=C  (1,2)=M
QImage makeProbe() {
    QImage img(2, 3, QImage::Format_ARGB32);
    img.setPixelColor(0, 0, QColor(255, 0, 0));
    img.setPixelColor(1, 0, QColor(0, 255, 0));
    img.setPixelColor(0, 1, QColor(0, 0, 255));
    img.setPixelColor(1, 1, QColor(255, 255, 0));
    img.setPixelColor(0, 2, QColor(0, 255, 255));
    img.setPixelColor(1, 2, QColor(255, 0, 255));
    return img;
}

}  // namespace

class GeometryEngineTest : public QObject {
    Q_OBJECT
private slots:
    void rotate90MovesPixelsClockwise();
    void rotate180And270();
    void invalidQuarterReturnsOriginal();
    void flipsMirrorPixels();
    void cropClampsToImageBounds();
    void arbitraryRotationExpandsCanvas();
    void arbitraryRotationKeepsSizeWhenNotExpanding();

// ---- 16i:高位深路径 ----

void quarterTurnsAndFlipsKeepDeepBits() {
    // Qt 正交变换位深无关:90° 旋转/翻转/裁剪对 RGBA64 位级保真。
    QImage img(8, 6, QImage::Format_RGBA64);
    img.fill(Qt::black);
    reinterpret_cast<QRgba64*>(img.scanLine(1))[2] = qRgba64(51500, 1000, 65534, 65535);
    const QImage r = geometry::rotateQuarter(img, 1);
    QCOMPARE(r.format(), QImage::Format_RGBA64);
    bool found = false;   // 旋转后该像素仍位级存在
    for (int y = 0; y < r.height() && !found; ++y) {
        const auto* row = reinterpret_cast<const QRgba64*>(r.constScanLine(y));
        for (int x = 0; x < r.width() && !found; ++x)
            found = row[x].red() == 51500 && row[x].blue() == 65534;
    }
    QVERIFY(found);
    QCOMPARE(geometry::flipHorizontal(img).format(), QImage::Format_RGBA64);
    QCOMPARE(geometry::crop(img, QRect(1, 1, 4, 4)).format(), QImage::Format_RGBA64);
}

void arbitraryRotationDeepStaysSixteenBit() {
    // T11:imgkernel 自研核全配置可用,QSKIP 摘除转硬断言(设计 G3)。
    QImage img(40, 30, QImage::Format_RGBA64);
    for (int y = 0; y < 30; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 40; ++x) {
            const quint16 v = quint16(5000 + x * 1500);
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    const QImage out = geometry::rotateArbitrary(img, 15.0, true);
    QVERIFY(!out.isNull());
    QCOMPARE(out.format(), QImage::Format_RGBA64);   // CV_16UC4 直通
    // Lanczos 插值在 16-bit 域:内容区出现非 257 倍数值;插值证据
    // (16i Codex 复核):输入集合是 {5000+1500k},输出出现
    // (v-5000)%1500≠0 的新值 = 邻域被真实卷积混合。
    bool sawDeepValue = false, sawInterpolated = false;
    for (int y = out.height() / 2 - 2; y <= out.height() / 2 + 2; ++y) {
        const auto* row = reinterpret_cast<const QRgba64*>(out.constScanLine(y));
        for (int x = 4; x < out.width() - 4; ++x) {
            if (row[x].alpha() != 65535 || row[x].red() <= 5000) continue;
            if (row[x].red() % 257 != 0) sawDeepValue = true;
            if ((row[x].red() - 5000) % 1500 != 0) sawInterpolated = true;
        }
    }
    QVERIFY(sawDeepValue);
    QVERIFY(sawInterpolated);
}
};

void GeometryEngineTest::rotate90MovesPixelsClockwise() {
    const QImage src = makeProbe();
    const QImage r = geometry::rotateQuarter(src, 1);
    QCOMPARE(r.size(), QSize(3, 2));   // 2x3 → 3x2
    // 顺时针 90°：原 (0,2)=C 应到 (0,0)；原 (0,0)=R 应到 (2,0)。
    QCOMPARE(r.pixelColor(0, 0), QColor(0, 255, 255));
    QCOMPARE(r.pixelColor(2, 0), QColor(255, 0, 0));
    QCOMPARE(r.pixelColor(0, 1), QColor(255, 0, 255));
    QCOMPARE(r.pixelColor(2, 1), QColor(0, 255, 0));
}

void GeometryEngineTest::rotate180And270() {
    const QImage src = makeProbe();
    const QImage r180 = geometry::rotateQuarter(src, 2);
    QCOMPARE(r180.size(), QSize(2, 3));
    QCOMPARE(r180.pixelColor(0, 0), QColor(255, 0, 255));   // 原 (1,2)
    QCOMPARE(r180.pixelColor(1, 2), QColor(255, 0, 0));     // 原 (0,0)

    const QImage r270 = geometry::rotateQuarter(src, 3);
    QCOMPARE(r270.size(), QSize(3, 2));
    // 逆时针 90°（=顺时针 270°）：原 (1,0)=G 应到 (0,0)。
    QCOMPARE(r270.pixelColor(0, 0), QColor(0, 255, 0));
    QCOMPARE(r270.pixelColor(0, 1), QColor(255, 0, 0));     // 原 (0,0)
}

void GeometryEngineTest::invalidQuarterReturnsOriginal() {
    const QImage src = makeProbe();
    QCOMPARE(geometry::rotateQuarter(src, 0), src);
    QCOMPARE(geometry::rotateQuarter(src, 4), src);
    QVERIFY(geometry::rotateQuarter(QImage(), 1).isNull());
}

void GeometryEngineTest::flipsMirrorPixels() {
    const QImage src = makeProbe();
    const QImage h = geometry::flipHorizontal(src);
    QCOMPARE(h.size(), src.size());
    QCOMPARE(h.pixelColor(0, 0), QColor(0, 255, 0));   // 原 (1,0)
    QCOMPARE(h.pixelColor(1, 0), QColor(255, 0, 0));   // 原 (0,0)

    const QImage v = geometry::flipVertical(src);
    QCOMPARE(v.pixelColor(0, 0), QColor(0, 255, 255)); // 原 (0,2)
    QCOMPARE(v.pixelColor(0, 2), QColor(255, 0, 0));   // 原 (0,0)
}

void GeometryEngineTest::cropClampsToImageBounds() {
    QImage src(10, 8, QImage::Format_RGB32);
    src.fill(QColor(50, 100, 150));

    const QImage c = geometry::crop(src, QRect(2, 1, 4, 5));
    QCOMPARE(c.size(), QSize(4, 5));
    QCOMPARE(c.pixelColor(0, 0), QColor(50, 100, 150));

    // 越界矩形钳制到图像边界。
    const QImage clamped = geometry::crop(src, QRect(6, 4, 100, 100));
    QCOMPARE(clamped.size(), QSize(4, 4));

    // 完全在界外 → 空图。
    QVERIFY(geometry::crop(src, QRect(20, 20, 5, 5)).isNull());
    QVERIFY(geometry::crop(QImage(), QRect(0, 0, 5, 5)).isNull());
}

void GeometryEngineTest::arbitraryRotationExpandsCanvas() {
    QImage src(40, 20, QImage::Format_RGB32);
    src.fill(QColor(200, 60, 20));

    // 90° 的扩展画布旋转应精确换边。
    const QImage r90 = geometry::rotateArbitrary(src, 90.0, /*expandCanvas=*/true);
    QCOMPARE(r90.size(), QSize(20, 40));

    // 45°：新尺寸 ≈ ceil(w·cos+h·sin) × ceil(w·sin+h·cos)，允许 ±1 取整差。
    const QImage r45 = geometry::rotateArbitrary(src, 45.0, true);
    const double rad = 45.0 * M_PI / 180.0;
    const int expectW = qCeil(40 * qAbs(qCos(rad)) + 20 * qAbs(qSin(rad)));
    const int expectH = qCeil(40 * qAbs(qSin(rad)) + 20 * qAbs(qCos(rad)));
    QVERIFY(qAbs(r45.width() - expectW) <= 1);
    QVERIFY(qAbs(r45.height() - expectH) <= 1);
    // 中心像素仍是原色（旋转中心不动）。
    QCOMPARE(r45.pixelColor(r45.width() / 2, r45.height() / 2), QColor(200, 60, 20));
    // 扩展画布新区全透明(BORDER_CONSTANT 语义,T11 换核后契约不变):
    // 45° 时四角必在原图外。
    QCOMPARE(r45.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(r45.pixelColor(r45.width() - 1, r45.height() - 1).alpha(), 0);
}

void GeometryEngineTest::arbitraryRotationKeepsSizeWhenNotExpanding() {
    QImage src(40, 20, QImage::Format_RGB32);
    src.fill(QColor(20, 120, 220));

    const QImage r = geometry::rotateArbitrary(src, 30.0, /*expandCanvas=*/false);
    QCOMPARE(r.size(), QSize(40, 20));   // 保持尺寸，角部裁掉
    QCOMPARE(r.pixelColor(20, 10), QColor(20, 120, 220));

    QVERIFY(geometry::rotateArbitrary(QImage(), 30.0, true).isNull());
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(GeometryEngine, GeometryEngineTest)
#include "GeometryEngineTest.moc"
