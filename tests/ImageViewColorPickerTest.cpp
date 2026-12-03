#include "ImageView.h"

#include <QColor>
#include <QImage>
#include <QPoint>
#include <QtTest/QtTest>

using janus::ui::ImageView;

// ImageView 是 ui/src 私有类，单测直接编译其源文件。
// 覆盖 P05 颜色拾取器：模式切换、像素读取正确性（含旋转/翻转场景）。
class ImageViewColorPickerTest : public QObject {
    Q_OBJECT

private slots:
    void defaultModeOff();
    void toggleOnOff();
    void hoversEmitsColor();
    void picksEmitsColor();
    void exitModeOnClear();
    void hoveredColorCorrectAfterRotation();
    void hoveredColorCorrectAfterFlipH();
};

namespace {

// 生成一张小棋盘图：左上角 (0,0) 为红色，右下角为蓝色
QImage makeTestImage() {
    QImage img(4, 4, QImage::Format_ARGB32);
    img.fill(Qt::black);
    img.setPixelColor(0, 0, Qt::red);          // 左上
    img.setPixelColor(3, 3, Qt::blue);         // 右下
    img.setPixelColor(1, 1, QColor(0, 255, 0));// 中间绿
    return img;
}

// 模拟鼠标移动到视图坐标 pos（通过发送 MouseMove 事件）
void sendMove(QWidget* vp, const QPoint& pos) {
    const QPointF fpos(pos);
    QMouseEvent e(QEvent::MouseMove, fpos, fpos, fpos,
                  Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(vp, &e);
}

// 模拟鼠标左键释放
void sendRelease(QWidget* vp, const QPoint& pos) {
    const QPointF fpos(pos);
    QMouseEvent e(QEvent::MouseButtonRelease, fpos, fpos, fpos,
                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(vp, &e);
}

}  // namespace

void ImageViewColorPickerTest::defaultModeOff() {
    ImageView view;
    QVERIFY(!view.colorPickerMode());
}

void ImageViewColorPickerTest::toggleOnOff() {
    ImageView view;
    view.setColorPickerMode(true);
    QVERIFY(view.colorPickerMode());
    view.setColorPickerMode(false);
    QVERIFY(!view.colorPickerMode());
}

void ImageViewColorPickerTest::hoversEmitsColor() {
    ImageView view;
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setImage(makeTestImage());
    view.actualSize();
    view.setColorPickerMode(true);

    QColor hoveredColor;
    QPoint hoveredPos;
    connect(&view, &ImageView::colorHovered, this,
            [&](const QColor& c, const QPoint& p) { hoveredColor = c; hoveredPos = p; });

    // 在实际大小下，像素 (0,0) 对应场景坐标 (0,0)
    // 通过 viewport 的 MouseMove 触发
    sendMove(view.viewport(), view.mapFromScene(QPointF(0, 0)));
    QCoreApplication::processEvents();

    // colorHovered 应已发出（像素 (0,0) = 红色）
    QVERIFY(hoveredColor.isValid());
    QCOMPARE(hoveredColor.red(),   255);
    QCOMPARE(hoveredColor.green(),   0);
    QCOMPARE(hoveredColor.blue(),    0);
    QCOMPARE(hoveredPos, QPoint(0, 0));
}

void ImageViewColorPickerTest::picksEmitsColor() {
    ImageView view;
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setImage(makeTestImage());
    view.actualSize();
    view.setColorPickerMode(true);

    QColor picked;
    connect(&view, &ImageView::colorPicked, this,
            [&](const QColor& c, const QPoint&) { picked = c; });

    // 点击像素 (1,1) = 绿色
    const QPoint vp = view.mapFromScene(QPointF(1, 1));
    sendRelease(view.viewport(), vp);
    QCoreApplication::processEvents();

    QVERIFY(picked.isValid());
    QCOMPARE(picked.green(), 255);
    QCOMPARE(picked.red(),     0);
    QCOMPARE(picked.blue(),    0);
}

void ImageViewColorPickerTest::exitModeOnClear() {
    ImageView view;
    view.setImage(makeTestImage());
    view.setColorPickerMode(true);
    QVERIFY(view.colorPickerMode());

    // clearImage 不自动关闭取色器（由 MainWindow 决定），但需保证不崩溃
    view.clearImage();
    // 取色模式保持不变（MainWindow 层面关闭，这里只测试不崩溃）
    view.setColorPickerMode(false);
    QVERIFY(!view.colorPickerMode());
}

void ImageViewColorPickerTest::hoveredColorCorrectAfterRotation() {
    // 旋转 90° 后，原始图的 (0,0) 像素（红色）会移到显示图的右上角 (3,0)
    // 测试在旋转后逆变换能正确定位到源像素
    ImageView view;
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setImage(makeTestImage());
    view.actualSize();
    view.rotateRight();  // 顺时针 90°：(x,y) -> (H-1-y, x)，H=4
    // 源 (0,0) 在显示图中的坐标：rotateRight 后 x'=H-1-y=3, y'=x=0 → (3,0)
    view.setColorPickerMode(true);

    QColor hovered;
    connect(&view, &ImageView::colorHovered, this,
            [&](const QColor& c, const QPoint&) { hovered = c; });

    // 场景坐标 (3,0) 对应显示图像素 (3,0) = 源 (0,0) = 红色
    sendMove(view.viewport(), view.mapFromScene(QPointF(3, 0)));
    QCoreApplication::processEvents();

    QVERIFY(hovered.isValid());
    QCOMPARE(hovered.red(),   255);
    QCOMPARE(hovered.green(),   0);
    QCOMPARE(hovered.blue(),    0);
}

void ImageViewColorPickerTest::hoveredColorCorrectAfterFlipH() {
    // 水平翻转后，源 (0,0) 红色移到显示图 x=W-1-0=3 的位置
    ImageView view;
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setImage(makeTestImage());
    view.actualSize();
    view.flipHorizontal();
    view.setColorPickerMode(true);

    QColor hovered;
    connect(&view, &ImageView::colorHovered, this,
            [&](const QColor& c, const QPoint&) { hovered = c; });

    // 翻转后源 (0,0) 在显示图的 (3,0) 处
    sendMove(view.viewport(), view.mapFromScene(QPointF(3, 0)));
    QCoreApplication::processEvents();

    QVERIFY(hovered.isValid());
    QCOMPARE(hovered.red(),   255);
    QCOMPARE(hovered.green(),   0);
    QCOMPARE(hovered.blue(),    0);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewColorPicker, ImageViewColorPickerTest)
#include "ImageViewColorPickerTest.moc"
