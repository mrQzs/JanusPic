// P18 FrameEngine：四边独立宽度扩张画布、原图居中、边框纯色/渐变、
// Polaroid 厚底、EXIF 文字嵌入底边、退化输入安全。

#include "FrameEngine.h"

#include <QtTest>
#include <QFontDatabase>

using namespace frame;

namespace {

QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

}  // namespace

class FrameEngineTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void expandsCanvasByFourSides();
    void originalCenteredInsideBorder();
    void borderFilledWithColor();
    void verticalGradientVariesTopToBottom();
    void polaroidThickBottom();
    void captionDrawsInBottomBorder();
    void zeroBordersReturnsCopy();
    void nullInputFailsSafely();

// ---- 16h:高位深源画布中转(设计 D8)----

void deepSourceKeepsRgba64AndContentPixels() {
    QImage src(32, 24, QImage::Format_RGBA64);
    for (int y = 0; y < 24; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(src.scanLine(y));
        for (int x = 0; x < 32; ++x)
            row[x] = qRgba64(quint16(2000 + x * 1900), 40001, 12345, 65535);
    }
    frame::Spec spec;
    spec.left = spec.top = spec.right = spec.bottom = 6;
    spec.color = QColor(200, 100, 50);
    const QImage out = frame::apply(src, spec);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    QCOMPARE(out.size(), QSize(32 + 12, 24 + 12));
    // 图内容区位级保真(不透明像素 premul 往返 + SourceOver 到不透明底无损)。
    const QRgba64 content = reinterpret_cast<const QRgba64*>(out.constScanLine(6 + 3))[6 + 5];
    QCOMPARE(content.red(), quint16(2000 + 5 * 1900));
    QCOMPARE(content.green(), quint16(40001));
    // 边框区:8-bit 规格色升格(×257)。
    const QRgba64 border = reinterpret_cast<const QRgba64*>(out.constScanLine(2))[2];
    QCOMPARE(border.red(), quint16(200 * 257));
}

void deepGradientBorderVariesTopToBottom() {
    // 16h 复核补充:渐变填充在 64-bit 画布上生效(上下端异色)。
    QImage src(20, 20, QImage::Format_RGBA64);
    src.fill(QColor(50, 50, 50));
    frame::Spec spec;
    spec.left = spec.right = 0;
    spec.top = spec.bottom = 10;
    spec.fill = frame::Fill::VerticalGradient;
    spec.color = QColor(255, 0, 0);
    spec.color2 = QColor(0, 0, 255);
    const QImage out = frame::apply(src, spec);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    const QRgba64 top = reinterpret_cast<const QRgba64*>(out.constScanLine(1))[10];
    const QRgba64 bot = reinterpret_cast<const QRgba64*>(
        out.constScanLine(out.height() - 2))[10];
    QVERIFY(top.red() > bot.red());
    QVERIFY(bot.blue() > top.blue());
}

void deepShadowLookProducesDeepCanvas() {
    QImage src(20, 20, QImage::Format_RGBA64);
    src.fill(QColor(120, 130, 140));
    frame::Spec spec;
    spec.look = frame::Look::Shadow;
    spec.cornerRadius = 4;
    spec.shadowStrength = 40;
    const QImage out = frame::apply(src, spec);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    QVERIFY(out.width() > 20);   // 画布扩边(影区)
}

    // ---- P18 扩容:六样式 / 圆角 / 投影 / 齿孔(slots,类内定义) ----
    void shadowLookExpandsWithTransparentPad() {
        QImage src(60, 40, QImage::Format_ARGB32);
        src.fill(QColor(120, 160, 200));
        frame::Spec sp;
        sp.look = frame::Look::Shadow;
        sp.shadowStrength = 60;
        const QImage out = frame::apply(src, sp);
        QVERIFY(out.width() > src.width());
        QVERIFY(out.height() > src.height());
        QCOMPARE(out.pixelColor(0, 0).alpha(), 0);   // 角落透明
        // 中心仍是原图色。
        QCOMPARE(out.pixelColor(out.width() / 2, out.height() / 2 - 5),
                 QColor(120, 160, 200));
    }
    void filmLookDrawsPerforations() {
        QImage src(200, 100, QImage::Format_ARGB32);
        src.fill(QColor(90, 90, 90));
        frame::Spec sp;
        sp.look = frame::Look::Film;
        sp.top = sp.bottom = 24;
        sp.left = sp.right = 0;
        const QImage out = frame::apply(src, sp);
        // 上边带:既有深黑底也有白孔。
        bool dark = false, hole = false;
        for (int x = 0; x < out.width(); ++x) {
            const QColor c = out.pixelColor(x, 12);
            if (c.lightness() < 40) dark = true;
            if (c.lightness() > 200) hole = true;
        }
        QVERIFY(dark);
        QVERIFY(hole);
    }
    void thinLookDrawsInnerOutline() {
        QImage src(80, 60, QImage::Format_ARGB32);
        src.fill(QColor(240, 240, 240));
        frame::Spec sp;
        sp.look = frame::Look::Thin;
        sp.left = sp.top = sp.right = sp.bottom = 8;
        sp.color = Qt::white;
        const QImage out = frame::apply(src, sp);
        // 图片左上角边缘(8,8)应叠了半透明深线 → 比纯白暗。
        QVERIFY(out.pixelColor(8, 8).lightness() < 240);
    }
    void cornerRadiusClipsCorners() {
        QImage src(60, 60, QImage::Format_ARGB32);
        src.fill(QColor(200, 60, 60));
        frame::Spec sp;
        sp.left = sp.top = sp.right = sp.bottom = 10;
        sp.cornerRadius = 20;
        const QImage out = frame::apply(src, sp);
        QCOMPARE(out.pixelColor(0, 0).alpha(), 0);       // 圆角裁掉
        QVERIFY(out.pixelColor(out.width() / 2, out.height() / 2).alpha() == 255);
    }
    void detailedLayoutRendersTwoLines() {
        QImage src(300, 100, QImage::Format_ARGB32);
        src.fill(QColor(80, 80, 80));
        frame::Spec sp;
        sp.bottom = 48;
        sp.color = Qt::white;
        sp.caption = QStringLiteral("X-T5  ·  f/2.8");
        sp.captionLine2 = QStringLiteral("50.0 mm  ·  XF50mmF2");
        sp.exifLayout = frame::ExifLayout::Detailed;
        const QImage out = frame::apply(src, sp);
        // 底带上下两半都出现深色文字像素。
        const int bandTop = out.height() - 48;
        bool inkTop = false, inkLow = false;
        for (int y = bandTop; y < bandTop + 24 && !inkTop; ++y)
            for (int x = 0; x < out.width(); ++x)
                if (out.pixelColor(x, y).lightness() < 120) { inkTop = true; break; }
        for (int y = bandTop + 24; y < out.height() && !inkLow; ++y)
            for (int x = 0; x < out.width(); ++x)
                if (out.pixelColor(x, y).lightness() < 120) { inkLow = true; break; }
        QVERIFY(inkTop);
        QVERIFY(inkLow);
    }
    void badgeLayoutDrawsCyanDot() {
        QImage src(300, 100, QImage::Format_ARGB32);
        src.fill(QColor(80, 80, 80));
        frame::Spec sp;
        sp.bottom = 40;
        sp.color = Qt::white;
        sp.caption = QStringLiteral("PHOTO");
        sp.exifLayout = frame::ExifLayout::Badge;
        const QImage out = frame::apply(src, sp);
        bool cyan = false;
        for (int y = out.height() - 40; y < out.height() && !cyan; ++y)
            for (int x = 0; x < out.width(); ++x) {
                const QColor c = out.pixelColor(x, y);
                if (c.blue() > 150 && c.green() > 130 && c.red() < 100) {
                    cyan = true;
                    break;
                }
            }
        QVERIFY(cyan);
    }

private:
    QString m_font;

};

void FrameEngineTest::initTestCase() {
    if (QFontDatabase::families().isEmpty())
        QFontDatabase::addApplicationFont(QStringLiteral("C:/Windows/Fonts/arial.ttf"));
    if (!QFontDatabase::families().isEmpty()) m_font = QFontDatabase::families().first();
}

void FrameEngineTest::expandsCanvasByFourSides() {
    Spec s; s.left = 5; s.top = 3; s.right = 7; s.bottom = 9; s.color = Qt::black;
    const QImage out = apply(solid(20, 10, Qt::red), s);
    QCOMPARE(out.size(), QSize(20 + 5 + 7, 10 + 3 + 9));
}

void FrameEngineTest::originalCenteredInsideBorder() {
    Spec s; s.left = 5; s.top = 3; s.right = 7; s.bottom = 9; s.color = Qt::black;
    const QImage out = apply(solid(20, 10, QColor(200, 50, 50)), s);
    // 原图左上角像素应落在 (left, top)。
    QCOMPARE(out.pixelColor(5, 3), QColor(200, 50, 50));
    QCOMPARE(out.pixelColor(5 + 19, 3 + 9), QColor(200, 50, 50));   // 右下角
}

void FrameEngineTest::borderFilledWithColor() {
    Spec s; s.left = 4; s.top = 4; s.right = 4; s.bottom = 4; s.color = QColor(10, 20, 30);
    const QImage out = apply(solid(8, 8, Qt::white), s);
    QCOMPARE(out.pixelColor(0, 0), QColor(10, 20, 30));     // 边框角
    QCOMPARE(out.pixelColor(8, 1), QColor(10, 20, 30));     // 上边框
    QCOMPARE(out.pixelColor(8, 8), QColor(255, 255, 255));  // 内部原图
}

void FrameEngineTest::verticalGradientVariesTopToBottom() {
    Spec s; s.left = 0; s.top = 20; s.right = 0; s.bottom = 20;
    s.fill = Fill::VerticalGradient;
    s.color = QColor(0, 0, 0); s.color2 = QColor(255, 255, 255);
    const QImage out = apply(solid(10, 10, Qt::red), s);
    // 顶边框近黑，底边框近白：顶部像素应比底部暗。
    const int topV = qGray(out.pixel(5, 1));
    const int botV = qGray(out.pixel(5, out.height() - 2));
    QVERIFY2(botV > topV + 60, "竖向渐变应自顶（暗）到底（亮）");
}

void FrameEngineTest::polaroidThickBottom() {
    // Polaroid：窄边 + 厚底，原图偏上。
    Spec s; s.left = 10; s.top = 10; s.right = 10; s.bottom = 40; s.color = Qt::white;
    const QImage out = apply(solid(60, 60, QColor(30, 60, 90)), s);
    QCOMPARE(out.size(), QSize(80, 110));
    QCOMPARE(out.pixelColor(40, 5), QColor(255, 255, 255));    // 上窄白边
    QCOMPARE(out.pixelColor(40, 90), QColor(255, 255, 255));   // 厚底白边
    QCOMPARE(out.pixelColor(40, 40), QColor(30, 60, 90));      // 原图区
}

void FrameEngineTest::captionDrawsInBottomBorder() {
    if (m_font.isEmpty()) QSKIP("本环境无字体，跳过文字嵌入断言");
    Spec s; s.left = 6; s.top = 6; s.right = 6; s.bottom = 30;
    s.color = Qt::white; s.caption = QStringLiteral("JX-100 f/2.8 1/200 ISO400");
    s.captionColor = QColor(20, 20, 20);
    const QImage out = apply(solid(120, 40, QColor(180, 180, 180)), s);
    // 底边框区域应出现深色文字像素。
    bool drew = false;
    const int bottomStart = out.height() - 30;
    for (int y = bottomStart; y < out.height() && !drew; ++y)
        for (int x = 0; x < out.width(); ++x)
            if (qGray(out.pixel(x, y)) < 120) { drew = true; break; }
    QVERIFY2(drew, "底边框应绘制 caption 文字");
}

void FrameEngineTest::zeroBordersReturnsCopy() {
    const QImage src = solid(8, 8, Qt::white);
    QCOMPARE(apply(src, Spec{}), src);
}

void FrameEngineTest::nullInputFailsSafely() {
    Spec s; s.left = s.top = s.right = s.bottom = 4;
    QVERIFY(apply(QImage(), s).isNull());
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(FrameEngine, FrameEngineTest)
#include "FrameEngineTest.moc"
