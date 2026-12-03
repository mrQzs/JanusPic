// P16 WatermarkEngine：图片水印九宫格定位/偏移/不透明度混合/平铺/裁剪，
// 文字水印锚定区域改变 + opacity=0 不变，退化输入安全。

#include "WatermarkEngine.h"

#include <QtTest>
#include <QFontDatabase>

using namespace watermark;

namespace {

QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

}  // namespace

class WatermarkEngineTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void imageAnchorBottomRight();
    void imageAnchorTopLeftWithOffset();
    void imageCenterAnchor();
    void opacityBlendsMark();
    void tileRepeatsAcrossImage();
    void markLargerThanBaseClipped();
    void tileHonorsOffsetPhase();
    void textAltersAnchoredRegion();
    void textZeroOpacityLeavesBaseUnchanged();
    void degenerateInputsSafe();

// ---- 16h:高位深底图 premul 画布中转(设计 D8)----

void deepBaseKeepsRgba64AndUncoveredPixels() {
    QImage base(64, 48, QImage::Format_RGBA64);
    for (int y = 0; y < 48; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(base.scanLine(y));
        for (int x = 0; x < 64; ++x)
            row[x] = qRgba64(quint16(1000 + x * 900), 30001, 9999, 65535);   // 非 257 倍数
    }
    QImage mark(8, 8, QImage::Format_ARGB32);
    mark.fill(QColor(255, 0, 0));
    watermark::Placement p;
    p.anchor = watermark::Anchor::BottomRight;
    p.opacity = 1.0;
    const QImage out = watermark::applyImageWatermark(base, mark, p);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    // 远离水印区:位级保真(不透明像素预乘往返无损)。
    const QRgba64 far0 = reinterpret_cast<const QRgba64*>(out.constScanLine(2))[3];
    QCOMPARE(far0.red(), quint16(1000 + 3 * 900));
    QCOMPARE(far0.green(), quint16(30001));
    // 水印覆盖区:被替换为水印色(合成生效)。
    const QRgba64 covered = reinterpret_cast<const QRgba64*>(out.constScanLine(44))[60];
    QVERIFY(covered.red() > 60000);
    QVERIFY(covered.green() < 5000);
}

void deepSemiTransparentMarkBlendsInDeepDomain() {
    QImage base(16, 16, QImage::Format_RGBA64);
    for (int y = 0; y < 16; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(base.scanLine(y));
        for (int x = 0; x < 16; ++x) row[x] = qRgba64(20000, 20000, 20000, 65535);
    }
    QImage mark(16, 16, QImage::Format_ARGB32);
    mark.fill(QColor(255, 255, 255));
    watermark::Placement p;
    p.anchor = watermark::Anchor::TopLeft;
    p.opacity = 0.5;   // 半透明混合:(20000+65535)/2 量级,16-bit 域中间值
    const QImage out = watermark::applyImageWatermark(base, mark, p);
    const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(8))[8];
    QVERIFY(o.red() > 30000 && o.red() < 55000);
    QVERIFY(o.red() % 257 != 0);   // 混合在 16-bit 域完成
}

void deepRotatedMarkRuns() {
    // 16h 复核补充:旋转分支(素材 ARGB32 域 Smooth 变换)在 deep 底图上跑通。
    QImage base(48, 48, QImage::Format_RGBA64);
    base.fill(QColor(60, 70, 80));
    QImage mark(12, 12, QImage::Format_ARGB32);
    mark.fill(QColor(0, 255, 0));
    watermark::Placement p;
    p.anchor = watermark::Anchor::Center;
    p.rotationDeg = 45;
    p.opacity = 1.0;
    const QImage out = watermark::applyImageWatermark(base, mark, p);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    QVERIFY(reinterpret_cast<const QRgba64*>(out.constScanLine(24))[24].green() > 50000);
}

void deepWatermarkPerformanceSanity() {
    // 性能基准(设计 D8/Codex 16d 高风险 2):premul 画布是 Qt「次级优化」
    // 路径——输出实测值供人工评估,宽松上界仅拦灾难性慢路径。
    QImage base(1024, 1024, QImage::Format_RGBA64);
    base.fill(QColor(80, 90, 100));
    QImage mark(128, 128, QImage::Format_ARGB32);
    mark.fill(QColor(255, 0, 0, 128));
    watermark::Placement p;
    p.tile = true;
    p.opacity = 0.6;
    QElapsedTimer timer;
    timer.start();
    const QImage out = watermark::applyImageWatermark(base, mark, p);
    const qint64 deepMs = timer.elapsed();
    QCOMPARE(out.format(), QImage::Format_RGBA64);

    QImage base8 = base.convertToFormat(QImage::Format_ARGB32);
    timer.restart();
    watermark::applyImageWatermark(base8, mark, p);
    const qint64 shallowMs = timer.elapsed();
    qInfo("16h 性能基准 1024²平铺水印: deep=%lldms shallow=%lldms",
          qlonglong(deepMs), qlonglong(shallowMs));
    QVERIFY2(deepMs < 3000, qPrintable(QString::number(deepMs)));   // 灾难兜底
}

    // ---- P16 扩容:边距 / 旋转 / 底板(slots,类内定义) ----
    void marginInsetsFromEdges() {
        QImage base(100, 100, QImage::Format_ARGB32);
        base.fill(Qt::black);
        QImage mark(10, 10, QImage::Format_ARGB32);
        mark.fill(QColor(255, 0, 0));
        watermark::Placement p;
        p.anchor = watermark::Anchor::BottomRight;
        p.margin = 12;
        p.opacity = 1.0;
        const QImage out = watermark::applyImageWatermark(base, mark, p);
        // 右下角 12px 内缩:水印右下角落在 (87,87),边缘 (95,95) 仍黑。
        QCOMPARE(out.pixelColor(87, 87), QColor(255, 0, 0));
        QCOMPARE(out.pixelColor(95, 95), QColor(0, 0, 0));
        // 居中锚点不受 margin 影响。
        watermark::Placement c;
        c.anchor = watermark::Anchor::Center;
        c.margin = 20;
        const QImage outC = watermark::applyImageWatermark(base, mark, c);
        QCOMPARE(outC.pixelColor(50, 50), QColor(255, 0, 0));
    }
    void rotationRotatesMark() {
        QImage base(100, 100, QImage::Format_ARGB32);
        base.fill(Qt::black);
        QImage mark(40, 4, QImage::Format_ARGB32);   // 长横条
        mark.fill(QColor(0, 255, 0));
        watermark::Placement p;
        p.anchor = watermark::Anchor::Center;
        p.rotationDeg = 90;
        const QImage out = watermark::applyImageWatermark(base, mark, p);
        // 旋转 90° 后变竖条:中心上下 15px 内为绿,左右 15px 处为黑。
        QCOMPARE(out.pixelColor(50, 35), QColor(0, 255, 0));
        QCOMPARE(out.pixelColor(50, 65), QColor(0, 255, 0));
        QCOMPARE(out.pixelColor(35, 50), QColor(0, 0, 0));
        QCOMPARE(out.pixelColor(65, 50), QColor(0, 0, 0));
    }
    void backplateDrawsRoundedPanel() {
        QImage base(240, 120, QImage::Format_ARGB32);
        base.fill(Qt::white);
        watermark::TextStyle st;
        st.text = QStringLiteral("JanusPic");
        QFont f;
        f.setPointSize(16);
        st.font = f;
        st.color = Qt::white;
        st.backplate = true;
        st.backplateColor = QColor(0, 0, 0, 255);   // 纯黑便于断言
        watermark::Placement p;
        p.anchor = watermark::Anchor::Center;
        const QImage out = watermark::applyTextWatermark(base, st, p);
        // 中心区域出现底板暗色(白字含于黑板,采样字间空隙近中心必有暗点)。
        int dark = 0;
        for (int y = 50; y < 70; ++y)
            for (int x = 100; x < 140; ++x)
                if (out.pixelColor(x, y).lightness() < 80) ++dark;
        QVERIFY(dark > 40);
    }    void rotation45AtCornerStaysInBounds() {
        // 语义:旋转后外接矩形参与锚定,右下角锚点整体不越界。
        QImage base(100, 100, QImage::Format_ARGB32);
        base.fill(Qt::black);
        QImage mark(30, 6, QImage::Format_ARGB32);
        mark.fill(QColor(255, 255, 0));
        watermark::Placement p;
        p.anchor = watermark::Anchor::BottomRight;
        p.rotationDeg = 45;
        const QImage out = watermark::applyImageWatermark(base, mark, p);
        QCOMPARE(out.size(), base.size());
        // 外接矩形贴右下:中心 (100-13,100-13) 附近有黄色像素。
        bool hasYellow = false;
        for (int y = 78; y < 98 && !hasYellow; ++y)
            for (int x = 78; x < 98 && !hasYellow; ++x)
                if (out.pixelColor(x, y).red() > 200
                    && out.pixelColor(x, y).green() > 200)
                    hasYellow = true;
        QVERIFY(hasYellow);
    }

private:
    QString m_font;   // 实测可用字体族；空表示本环境无字体（文字用例 QSKIP）

};

void WatermarkEngineTest::initTestCase() {
    // offscreen 平台不挂载系统字体库且 Qt 不再自带字体。本项目为 Windows 专属，
    // 测试期显式加载系统字体以验证文字渲染；加载不到则文字用例跳过。
    if (!QFontDatabase::families().isEmpty()) {
        m_font = QFontDatabase::families().first();
        return;
    }
    for (const char* path : {"C:/Windows/Fonts/arial.ttf",
                             "C:/Windows/Fonts/segoeui.ttf",
                             "C:/Windows/Fonts/tahoma.ttf"}) {
        const int id = QFontDatabase::addApplicationFont(QString::fromLatin1(path));
        if (id >= 0) {
            const QStringList fams = QFontDatabase::applicationFontFamilies(id);
            if (!fams.isEmpty()) { m_font = fams.first(); break; }
        }
    }
}

void WatermarkEngineTest::imageAnchorBottomRight() {
    const QImage base = solid(20, 20, Qt::white);
    const QImage mark = solid(4, 4, QColor(0, 0, 255));
    Placement p; p.anchor = Anchor::BottomRight;
    const QImage out = applyImageWatermark(base, mark, p);
    QCOMPARE(out.size(), QSize(20, 20));
    QCOMPARE(out.pixelColor(18, 18), QColor(0, 0, 255));   // 右下角是水印
    QCOMPARE(out.pixelColor(0, 0), QColor(255, 255, 255)); // 左上角不变
}

void WatermarkEngineTest::imageAnchorTopLeftWithOffset() {
    const QImage base = solid(20, 20, Qt::white);
    const QImage mark = solid(4, 4, QColor(0, 180, 0));
    Placement p; p.anchor = Anchor::TopLeft; p.offset = QPoint(2, 3);
    const QImage out = applyImageWatermark(base, mark, p);
    QCOMPARE(out.pixelColor(3, 4), QColor(0, 180, 0));     // (2,3)..(5,6) 区域内
    QCOMPARE(out.pixelColor(1, 1), QColor(255, 255, 255)); // 偏移外不变
}

void WatermarkEngineTest::imageCenterAnchor() {
    const QImage base = solid(20, 20, Qt::white);
    const QImage mark = solid(4, 4, QColor(255, 0, 0));
    Placement p; p.anchor = Anchor::Center;
    const QImage out = applyImageWatermark(base, mark, p);
    // 居中：(20-4)/2=8 → (8,8)..(11,11)。
    QCOMPARE(out.pixelColor(9, 9), QColor(255, 0, 0));
    QCOMPARE(out.pixelColor(2, 2), QColor(255, 255, 255));
}

void WatermarkEngineTest::opacityBlendsMark() {
    const QImage base = solid(8, 8, Qt::white);
    const QImage mark = solid(8, 8, QColor(255, 0, 0));
    Placement p; p.anchor = Anchor::TopLeft; p.opacity = 0.5;
    const QImage out = applyImageWatermark(base, mark, p);
    const QColor c = out.pixelColor(4, 4);
    // 0.5*红 + 0.5*白 ≈ (255,128,128)。
    QCOMPARE(c.red(), 255);
    QVERIFY(qAbs(c.green() - 128) <= 2);
    QVERIFY(qAbs(c.blue() - 128) <= 2);
}

void WatermarkEngineTest::tileRepeatsAcrossImage() {
    const QImage base = solid(20, 20, Qt::white);
    const QImage mark = solid(4, 4, QColor(0, 0, 0));
    Placement p; p.tile = true; p.tileGap = 2;
    const QImage out = applyImageWatermark(base, mark, p);
    // 平铺：多个 4x4 黑块。统计黑色像素应远多于单块的 16。
    int black = 0;
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            if (out.pixelColor(x, y) == QColor(0, 0, 0)) ++black;
    QVERIFY2(black >= 16 * 4, "平铺应重复多个水印块");
}

void WatermarkEngineTest::markLargerThanBaseClipped() {
    const QImage base = solid(8, 8, Qt::white);
    const QImage mark = solid(20, 20, QColor(10, 20, 30));
    Placement p; p.anchor = Anchor::TopLeft;
    const QImage out = applyImageWatermark(base, mark, p);
    QCOMPARE(out.size(), QSize(8, 8));               // 不放大画布
    QCOMPARE(out.pixelColor(4, 4), QColor(10, 20, 30));
}

// 回归（Codex review P2）：平铺须按 offset 做相位偏移，且仍覆盖左/上边缘。
void WatermarkEngineTest::tileHonorsOffsetPhase() {
    const QImage base = solid(20, 20, Qt::white);
    const QImage mark = solid(4, 4, QColor(0, 0, 0));   // step=4+2=6
    Placement none; none.tile = true; none.tileGap = 2;
    Placement shifted = none; shifted.offset = QPoint(3, 0);

    const QImage a = applyImageWatermark(base, mark, none);
    const QImage b = applyImageWatermark(base, mark, shifted);
    // 无偏移：首块 [0,3] → (1,0) 黑。相位偏移后该列落入间隙 → (1,0) 白。
    QCOMPARE(a.pixelColor(1, 0), QColor(0, 0, 0));
    QCOMPARE(b.pixelColor(1, 0), QColor(255, 255, 255));
    // 相位偏移仍覆盖左边缘：x=0 仍被某块覆盖（黑）。
    QCOMPARE(b.pixelColor(0, 0), QColor(0, 0, 0));
}

void WatermarkEngineTest::textAltersAnchoredRegion() {
    if (m_font.isEmpty()) QSKIP("本环境无可用字体，跳过文字渲染断言");
    const QImage base = solid(80, 40, Qt::white);
    TextStyle s;
    s.text = QStringLiteral("WM");
    s.font = QFont(m_font, 16);
    s.color = QColor(0, 0, 0);
    Placement p; p.anchor = Anchor::Center;
    const QImage out = applyTextWatermark(base, s, p);
    QCOMPARE(out.size(), QSize(80, 40));
    // 中心区域应出现非白像素（文字）。
    bool drewCenter = false;
    for (int y = 10; y < 30 && !drewCenter; ++y)
        for (int x = 20; x < 60; ++x)
            if (out.pixelColor(x, y) != QColor(255, 255, 255)) { drewCenter = true; break; }
    QVERIFY2(drewCenter, "文字水印应在中心区域绘制");
    QCOMPARE(out.pixelColor(0, 0), QColor(255, 255, 255));   // 角落留白
}

void WatermarkEngineTest::textZeroOpacityLeavesBaseUnchanged() {
    if (m_font.isEmpty()) QSKIP("本环境无可用字体，跳过文字渲染断言");
    const QImage base = solid(80, 40, Qt::white);
    TextStyle s;
    s.text = QStringLiteral("WM");
    s.font = QFont(m_font, 16);
    Placement p; p.anchor = Anchor::Center; p.opacity = 0.0;
    const QImage out = applyTextWatermark(base, s, p);
    QCOMPARE(out, base);
}

void WatermarkEngineTest::degenerateInputsSafe() {
    const QImage base = solid(8, 8, Qt::white);
    QCOMPARE(applyImageWatermark(base, QImage(), Placement{}), base);
    QVERIFY(applyImageWatermark(QImage(), solid(4, 4, Qt::red), Placement{}).isNull());
    TextStyle empty;   // 空文字
    QCOMPARE(applyTextWatermark(base, empty, Placement{}), base);
    QVERIFY(applyTextWatermark(QImage(), TextStyle{}, Placement{}).isNull());
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(WatermarkEngine, WatermarkEngineTest)
#include "WatermarkEngineTest.moc"
