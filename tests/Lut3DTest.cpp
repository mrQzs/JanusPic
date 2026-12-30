// P19 Lut3D：.cube 解析、恒等 LUT 保形、反相 LUT、通道交换、三线性插值、
// 强度混合、alpha 保持、解析失败安全。

#include "Lut3D.h"

#include <QtTest>

#include <functional>

using filters::Lut3D;

namespace {

// 生成 size^3 的 .cube 文本；f(r,g,b) 各取 0..1 输入返回输出 (R,G,B)。
QString makeCube(int size, std::function<void(double, double, double, double&, double&, double&)> f) {
    QString out = QStringLiteral("# test cube\nLUT_3D_SIZE %1\n").arg(size);
    for (int b = 0; b < size; ++b)
        for (int g = 0; g < size; ++g)
            for (int r = 0; r < size; ++r) {
                const double ri = double(r) / (size - 1);
                const double gi = double(g) / (size - 1);
                const double bi = double(b) / (size - 1);
                double oR, oG, oB;
                f(ri, gi, bi, oR, oG, oB);
                out += QStringLiteral("%1 %2 %3\n")
                           .arg(oR, 0, 'f', 6).arg(oG, 0, 'f', 6).arg(oB, 0, 'f', 6);
            }
    return out;
}

QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

}  // namespace

class Lut3DTest : public QObject {
    Q_OBJECT
private slots:
    void parsesCubeSize();
    void identityPreservesColors();
    void invertLut();
    void channelSwapRGtoGR();
    void trilinearInterpolatesBetweenNodes();
    void strengthBlends();
    void alphaPreserved();
    void invalidCubeFailsSafely();
    void oversizedLutRejected();
    void zeroStrengthReturnsSourceUnchanged();
    // 16g:16-bit 分支(行级归一化统一)
    void deepInvertKeepsRgba64Precision();
    void deepStrengthBlendsInDeepDomain();
    void nonFiniteNanAndInfNodesRejected();
};

void Lut3DTest::deepInvertKeepsRgba64Precision() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double r, double g, double b,
                                                double& oR, double& oG, double& oB) {
        oR = 1.0 - r; oG = 1.0 - g; oB = 1.0 - b;   // 反相
    })));
    QImage img(4, 4, QImage::Format_RGBA64);
    QRgba64 px = qRgba64(51500, 1000, 30000, 51400);   // 非 257 倍数:真 16-bit
    for (int y = 0; y < 4; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 4; ++x) row[x] = px;
    }
    const QImage out = lut.apply(img, 1.0);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(2))[2];
    QVERIFY(qAbs(int(o.red())   - (65535 - 51500)) <= 2);   // 16-bit 域反相
    QVERIFY(qAbs(int(o.green()) - (65535 - 1000))  <= 2);
    QVERIFY(qAbs(int(o.blue())  - (65535 - 30000)) <= 2);
    QCOMPARE(o.alpha(), quint16(51400));                    // alpha 16-bit 保真
}

void Lut3DTest::deepStrengthBlendsInDeepDomain() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double, double, double,
                                                double& oR, double& oG, double& oB) {
        oR = 1.0; oG = 1.0; oB = 1.0;   // 全白 LUT
    })));
    QImage img(2, 2, QImage::Format_RGBA64);
    for (int y = 0; y < 2; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 2; ++x) row[x] = qRgba64(20000, 20000, 20000, 65535);
    }
    const QImage out = lut.apply(img, 0.5);   // 半混:(20000+65535)/2 ≈ 42768
    const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(0))[0];
    QVERIFY(qAbs(int(o.red()) - 42768) <= 2);
    QVERIFY(o.red() % 257 != 0);   // 混合在 16-bit 域完成(非 8-bit 台阶值)
}

void Lut3DTest::parsesCubeSize() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double r, double g, double b,
                                               double& oR, double& oG, double& oB) {
        oR = r; oG = g; oB = b;
    })));
    QVERIFY(lut.isValid());
    QCOMPARE(lut.size(), 2);
}

void Lut3DTest::identityPreservesColors() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(17, [](double r, double g, double b,
                                                double& oR, double& oG, double& oB) {
        oR = r; oG = g; oB = b;
    })));
    const QImage out = lut.apply(solid(8, 8, QColor(123, 200, 60)), 1.0);
    const QColor c = out.pixelColor(4, 4);
    QVERIFY(qAbs(c.red() - 123)   <= 1);
    QVERIFY(qAbs(c.green() - 200) <= 1);
    QVERIFY(qAbs(c.blue() - 60)   <= 1);
}

void Lut3DTest::invertLut() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double r, double g, double b,
                                               double& oR, double& oG, double& oB) {
        oR = 1.0 - r; oG = 1.0 - g; oB = 1.0 - b;
    })));
    const QColor c = lut.apply(solid(4, 4, QColor(200, 50, 10)), 1.0).pixelColor(1, 1);
    QVERIFY(qAbs(c.red() - 55)   <= 1);   // 255-200
    QVERIFY(qAbs(c.green() - 205) <= 1);  // 255-50
    QVERIFY(qAbs(c.blue() - 245)  <= 1);  // 255-10
}

void Lut3DTest::channelSwapRGtoGR() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double r, double g, double b,
                                               double& oR, double& oG, double& oB) {
        oR = g; oG = r; oB = b;   // 交换 R/G
    })));
    const QColor c = lut.apply(solid(4, 4, QColor(200, 40, 90)), 1.0).pixelColor(1, 1);
    QVERIFY(qAbs(c.red() - 40)   <= 1);
    QVERIFY(qAbs(c.green() - 200) <= 1);
    QVERIFY(qAbs(c.blue() - 90)   <= 1);
}

void Lut3DTest::trilinearInterpolatesBetweenNodes() {
    // size=2 的反相 LUT：中间灰输入应插值到中间灰输出（无台阶）。
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double r, double g, double b,
                                               double& oR, double& oG, double& oB) {
        oR = 1.0 - r; oG = 1.0 - g; oB = 1.0 - b;
    })));
    const QColor c = lut.apply(solid(4, 4, QColor(128, 128, 128)), 1.0).pixelColor(1, 1);
    QVERIFY2(qAbs(c.red() - 127) <= 2, "三线性插值应得到约 255-128=127");
}

void Lut3DTest::strengthBlends() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double r, double g, double b,
                                               double& oR, double& oG, double& oB) {
        oR = 1.0 - r; oG = 1.0 - g; oB = 1.0 - b;   // 反相
    })));
    const QImage src = solid(4, 4, QColor(200, 50, 10));
    // strength 0 → 原图。
    QCOMPARE(lut.apply(src, 0.0).pixelColor(1, 1), QColor(200, 50, 10));
    // strength 0.5 → 原(200)与反相(55)的中点 ≈ 127。
    const QColor mid = lut.apply(src, 0.5).pixelColor(1, 1);
    QVERIFY(qAbs(mid.red() - 127) <= 2);
}

void Lut3DTest::alphaPreserved() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double r, double g, double b,
                                               double& oR, double& oG, double& oB) {
        oR = 1.0 - r; oG = 1.0 - g; oB = 1.0 - b;
    })));
    QImage src = solid(4, 4, QColor(200, 50, 10, 123));
    QCOMPARE(lut.apply(src, 1.0).pixelColor(1, 1).alpha(), 123);
}

void Lut3DTest::invalidCubeFailsSafely() {
    Lut3D lut;
    QVERIFY(!lut.loadFromCubeText(QStringLiteral("not a cube\nrandom text")));
    QVERIFY(!lut.isValid());
    // 无效 LUT apply 返回原图拷贝。
    const QImage src = solid(4, 4, QColor(10, 20, 30));
    QCOMPARE(lut.apply(src, 1.0).pixelColor(1, 1), QColor(10, 20, 30));
    // size 与数据行数不符 → 失败。
    QVERIFY(!lut.loadFromCubeText(QStringLiteral("LUT_3D_SIZE 2\n0 0 0\n1 1 1\n")));
}

// 回归（Codex review P2）：超大 LUT_3D_SIZE 导致 size^3*3 溢出 int 可能算成 0，
// 空数据块不得被误判为有效，apply 也不得越界。
void Lut3DTest::oversizedLutRejected() {
    Lut3D lut;
    // 4096^3*3 在 32 位下溢出。无配套数据 → 必须拒绝。
    QVERIFY(!lut.loadFromCubeText(QStringLiteral("LUT_3D_SIZE 4096\n")));
    QVERIFY(!lut.isValid());
    // apply 在无效 LUT 上返回原图拷贝，不崩溃。
    QImage src(4, 4, QImage::Format_ARGB32);
    src.fill(QColor(10, 20, 30));
    QCOMPARE(lut.apply(src, 1.0).pixelColor(1, 1), QColor(10, 20, 30));
}

// 回归（Codex review P2）：strength=0 必须原样返回源（含格式），否则上层
// out!=source 因格式变化误判为有效编辑。用 RGB32 源（非 ARGB32）验证。
void Lut3DTest::zeroStrengthReturnsSourceUnchanged() {
    Lut3D lut;
    QVERIFY(lut.loadFromCubeText(makeCube(2, [](double r, double g, double b,
                                               double& oR, double& oG, double& oB) {
        oR = 1.0 - r; oG = 1.0 - g; oB = 1.0 - b;
    })));
    QImage rgb32(4, 4, QImage::Format_RGB32);
    rgb32.fill(QColor(200, 50, 10));
    const QImage out = lut.apply(rgb32, 0.0);
    QCOMPARE(out.format(), QImage::Format_RGB32);   // 格式未变
    QCOMPARE(out, rgb32);                            // 像素与格式全等
}

void Lut3DTest::nonFiniteNanAndInfNodesRejected() {
    const QString base = QStringLiteral(
        "LUT_3D_SIZE 2\n"
        "0 0 0\n1 0 0\n0 1 0\n1 1 0\n"
        "0 0 1\n1 0 1\n0 1 1\n");
    for (const QString& badTriplet : {
             QStringLiteral("nan 1 1\n"),
             QStringLiteral("1 -nan 1\n"),
             QStringLiteral("1 1 inf\n"),
             QStringLiteral("-inf 1 1\n")}) {
        Lut3D lut;
        QVERIFY2(!lut.loadFromCubeText(base + badTriplet), qPrintable(badTriplet));
        QVERIFY(!lut.isValid());
    }
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(Lut3D, Lut3DTest)
#include "Lut3DTest.moc"
