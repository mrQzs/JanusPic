// P11 切片 3：ImageView 交互式裁剪圈选 —— 拖拽发出源图坐标矩形、比例锁定、
// Esc 取消、显示级旋转 90° 后坐标逆映射。ui/src 私有类，直接编译源文件。

#include "ImageView.h"

#include <QtTest>
#include <QApplication>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>

using janus::ui::ImageView;

namespace {

void sendPress(QWidget* vp, const QPoint& pos) {
    const QPointF fpos(pos);
    QMouseEvent e(QEvent::MouseButtonPress, fpos, fpos, fpos,
                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(vp, &e);
}

void sendMove(QWidget* vp, const QPoint& pos) {
    const QPointF fpos(pos);
    QMouseEvent e(QEvent::MouseMove, fpos, fpos, fpos,
                  Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(vp, &e);
}

void sendRelease(QWidget* vp, const QPoint& pos) {
    const QPointF fpos(pos);
    QMouseEvent e(QEvent::MouseButtonRelease, fpos, fpos, fpos,
                  Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(vp, &e);
}

QImage makeImage(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(128, 128, 128));
    return img;
}

}  // namespace

class ImageViewCropTest : public QObject {
    Q_OBJECT
private slots:
    void dragEmitsSourceRect();
    void aspectLockConstrainsRatio();
    void escCancelsSelection();
    void rotated90MapsBackToSource();
    void beginWithoutImageIsNoop();
    void dragEntirelyOutsideImageCancels();
    void imageChangeCancelsActiveSelection();
};

void ImageViewCropTest::dragEmitsSourceRect() {
    ImageView view;
    view.resize(400, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setImage(makeImage(16, 12));
    view.actualSize();

    QRect selected;
    int canceled = 0;
    connect(&view, &ImageView::cropSelected, this, [&](const QRect& r) { selected = r; });
    connect(&view, &ImageView::cropCanceled, this, [&]() { ++canceled; });

    view.beginCropSelection(0.0);
    QVERIFY(view.cropSelectionActive());

    sendPress(view.viewport(), view.mapFromScene(QPointF(2, 3)));
    sendMove(view.viewport(), view.mapFromScene(QPointF(10, 9)));
    sendRelease(view.viewport(), view.mapFromScene(QPointF(10, 9)));
    QCoreApplication::processEvents();

    QCOMPARE(selected, QRect(QPoint(2, 3), QPoint(10, 9)));
    QVERIFY(!view.cropSelectionActive());   // 完成后自动退出圈选
    QCOMPARE(canceled, 0);
}

void ImageViewCropTest::aspectLockConstrainsRatio() {
    ImageView view;
    view.resize(400, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setImage(makeImage(64, 48));
    view.actualSize();

    QRect selected;
    connect(&view, &ImageView::cropSelected, this, [&](const QRect& r) { selected = r; });

    view.beginCropSelection(1.0);   // 1:1
    sendPress(view.viewport(), view.mapFromScene(QPointF(4, 4)));
    sendMove(view.viewport(), view.mapFromScene(QPointF(24, 12)));
    sendRelease(view.viewport(), view.mapFromScene(QPointF(24, 12)));
    QCoreApplication::processEvents();

    QVERIFY(selected.isValid());
    QCOMPARE(selected.width(), selected.height());   // 1:1 锁定
    QVERIFY(selected.width() >= 12);                  // 跟随主导轴（水平 20px）
}

void ImageViewCropTest::escCancelsSelection() {
    ImageView view;
    view.resize(400, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setImage(makeImage(16, 12));
    view.actualSize();

    QRect selected;
    int canceled = 0;
    connect(&view, &ImageView::cropSelected, this, [&](const QRect& r) { selected = r; });
    connect(&view, &ImageView::cropCanceled, this, [&]() { ++canceled; });

    view.beginCropSelection(0.0);
    sendPress(view.viewport(), view.mapFromScene(QPointF(2, 2)));
    sendMove(view.viewport(), view.mapFromScene(QPointF(8, 8)));
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &esc);
    QCoreApplication::processEvents();

    QCOMPARE(canceled, 1);
    QVERIFY(!view.cropSelectionActive());
    QVERIFY(selected.isNull());
}

void ImageViewCropTest::rotated90MapsBackToSource() {
    ImageView view;
    view.resize(400, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setImage(makeImage(16, 12));
    view.rotateRight();   // 显示 12x16
    view.actualSize();

    QRect selected;
    connect(&view, &ImageView::cropSelected, this, [&](const QRect& r) { selected = r; });

    view.beginCropSelection(0.0);
    // 显示坐标 (1,1)-(10,14)；逆映射（W=12）：(x,y)→(y, W-1-x)
    // (1,1)→(1,10)，(10,14)→(14,1) → min/max 归一 (1,1)-(14,10)
    sendPress(view.viewport(), view.mapFromScene(QPointF(1, 1)));
    sendMove(view.viewport(), view.mapFromScene(QPointF(10, 14)));
    sendRelease(view.viewport(), view.mapFromScene(QPointF(10, 14)));
    QCoreApplication::processEvents();

    QCOMPARE(selected, QRect(QPoint(1, 1), QPoint(14, 10)));
}

void ImageViewCropTest::beginWithoutImageIsNoop() {
    ImageView view;
    view.beginCropSelection(0.0);
    QVERIFY(!view.cropSelectionActive());
}

// 回归（Codex review P2）：完全落在图像外的圈选不得被钳制成边缘假裁剪。
void ImageViewCropTest::dragEntirelyOutsideImageCancels() {
    ImageView view;
    view.resize(400, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setImage(makeImage(16, 12));
    view.actualSize();   // 小图居中，四周大片留白

    QRect selected;
    int canceled = 0;
    connect(&view, &ImageView::cropSelected, this, [&](const QRect& r) { selected = r; });
    connect(&view, &ImageView::cropCanceled, this, [&]() { ++canceled; });

    view.beginCropSelection(0.0);
    // 左上角留白区域内拖拽（远离居中的 16x12 图像）。
    sendPress(view.viewport(), QPoint(10, 10));
    sendMove(view.viewport(), QPoint(60, 50));
    sendRelease(view.viewport(), QPoint(60, 50));
    QCoreApplication::processEvents();

    QCOMPARE(canceled, 1);
    QVERIFY(selected.isNull());
    QVERIFY(!view.cropSelectionActive());
}

// 回归（Codex review P2）：圈选会话中换图必须取消会话，不得跨图残留。
void ImageViewCropTest::imageChangeCancelsActiveSelection() {
    ImageView view;
    view.resize(400, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setImage(makeImage(16, 12));
    view.actualSize();

    int canceled = 0;
    connect(&view, &ImageView::cropCanceled, this, [&]() { ++canceled; });

    view.beginCropSelection(0.0);
    QVERIFY(view.cropSelectionActive());
    view.setImage(makeImage(20, 20));   // 圈选中换图
    QCOMPARE(canceled, 1);
    QVERIFY(!view.cropSelectionActive());

    view.beginCropSelection(0.0);
    QVERIFY(view.cropSelectionActive());
    view.clearImage();                  // 圈选中关图
    QCOMPARE(canceled, 2);
    QVERIFY(!view.cropSelectionActive());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewCrop, ImageViewCropTest)
#include "ImageViewCropTest.moc"
