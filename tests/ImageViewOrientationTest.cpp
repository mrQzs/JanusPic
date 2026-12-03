#include "ImageView.h"

#include <QImage>
#include <QtTest/QtTest>

using janus::ui::ImageView;

// ImageView 是 ui/src 私有类，单测直接编译其源文件（同 AerialOverlay）。
// 覆盖显示级旋转/翻转：角度状态机 + 90/270 度宽高交换 + 翻转 + 复位。
class ImageViewOrientationTest : public QObject {
    Q_OBJECT

private slots:
    void defaultsToNoOrientation();
    void rotateRightCyclesAndSwapsExtent();
    void rotateLeftCycles();
    void flipKeepsExtent();
    void setOrientationNormalizes();
    void newImageResetsOrientation();
    void orientationOnEmptyViewIsSafe();

private:
    static QImage makeImage() { return QImage(200, 100, QImage::Format_RGB32); }
};

void ImageViewOrientationTest::defaultsToNoOrientation() {
    ImageView view;
    view.setImage(makeImage());
    QCOMPARE(view.rotation(), 0);
    QVERIFY(!view.flippedH());
    QVERIFY(!view.flippedV());
    QCOMPARE(view.imageSize(), QSize(200, 100));
}

void ImageViewOrientationTest::rotateRightCyclesAndSwapsExtent() {
    ImageView view;
    view.setImage(makeImage());

    view.rotateRight();                       // 90°：宽高交换
    QCOMPARE(view.rotation(), 90);
    QCOMPARE(view.imageSize(), QSize(100, 200));

    view.rotateRight();                       // 180°：恢复原始宽高
    QCOMPARE(view.rotation(), 180);
    QCOMPARE(view.imageSize(), QSize(200, 100));

    view.rotateRight();                       // 270°：再次交换
    QCOMPARE(view.rotation(), 270);
    QCOMPARE(view.imageSize(), QSize(100, 200));

    view.rotateRight();                       // 360 -> 0：回到原点
    QCOMPARE(view.rotation(), 0);
    QCOMPARE(view.imageSize(), QSize(200, 100));
}

void ImageViewOrientationTest::rotateLeftCycles() {
    ImageView view;
    view.setImage(makeImage());

    view.rotateLeft();                        // -90 -> 270
    QCOMPARE(view.rotation(), 270);
    QCOMPARE(view.imageSize(), QSize(100, 200));

    view.rotateLeft();                        // 180
    QCOMPARE(view.rotation(), 180);
    QCOMPARE(view.imageSize(), QSize(200, 100));
}

void ImageViewOrientationTest::flipKeepsExtent() {
    ImageView view;
    view.setImage(makeImage());

    view.flipHorizontal();
    QVERIFY(view.flippedH());
    QCOMPARE(view.imageSize(), QSize(200, 100));   // 翻转不改尺寸

    view.flipVertical();
    QVERIFY(view.flippedV());
    QCOMPARE(view.imageSize(), QSize(200, 100));

    view.resetOrientation();
    QCOMPARE(view.rotation(), 0);
    QVERIFY(!view.flippedH());
    QVERIFY(!view.flippedV());
    QCOMPARE(view.imageSize(), QSize(200, 100));
}

void ImageViewOrientationTest::setOrientationNormalizes() {
    ImageView view;
    view.setImage(makeImage());

    view.setOrientation(90, true, false);
    QCOMPARE(view.rotation(), 90);
    QVERIFY(view.flippedH());
    QCOMPARE(view.imageSize(), QSize(100, 200));

    view.setOrientation(-90, false, true);    // 规整到 270
    QCOMPARE(view.rotation(), 270);
    QVERIFY(view.flippedV());

    view.setOrientation(450, false, false);   // 规整到 90
    QCOMPARE(view.rotation(), 90);
}

void ImageViewOrientationTest::newImageResetsOrientation() {
    ImageView view;
    view.setImage(makeImage());
    view.rotateRight();
    view.flipHorizontal();
    QCOMPARE(view.rotation(), 90);

    view.setImage(makeImage());               // 打开新图复位朝向
    QCOMPARE(view.rotation(), 0);
    QVERIFY(!view.flippedH());
    QVERIFY(!view.flippedV());
    QCOMPARE(view.imageSize(), QSize(200, 100));
}

void ImageViewOrientationTest::orientationOnEmptyViewIsSafe() {
    ImageView view;   // 从不调用 setImage：m_source 为空

    // 空视图上调用朝向操作不得崩溃，状态机仍正常推进。
    view.rotateRight();
    QCOMPARE(view.rotation(), 90);
    QCOMPARE(view.imageSize(), QSize(0, 0));   // 空 pixmap 尺寸为 0×0

    view.flipHorizontal();
    QVERIFY(view.flippedH());

    view.setOrientation(180, false, true);
    QCOMPARE(view.rotation(), 180);
    QVERIFY(view.flippedV());

    view.resetOrientation();
    QCOMPARE(view.rotation(), 0);
    QVERIFY(!view.flippedH());
    QVERIFY(!view.flippedV());
    QCOMPARE(view.imageSize(), QSize(0, 0));

    // 复位后再设图，朝向应回到干净状态。
    view.setImage(makeImage());
    QCOMPARE(view.rotation(), 0);
    QCOMPARE(view.imageSize(), QSize(200, 100));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewOrientation, ImageViewOrientationTest)
#include "ImageViewOrientationTest.moc"
