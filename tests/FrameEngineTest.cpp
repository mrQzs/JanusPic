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

QTEST_MAIN(FrameEngineTest)
#include "FrameEngineTest.moc"
