#include "ImageView.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QMovie>
#include <QTemporaryDir>
#include <QApplication>
#include <QSignalSpy>
#include <QWheelEvent>
#include <QtTest/QtTest>

using janus::ui::ImageView;

// P13 视图锁定：切图时保持显示模式/缩放倍率（锁定缩放）与相对平移位置（保持平移）。
// ImageView 是 ui/src 私有类，单测直接编译其源文件（同 Orientation/Crop 套路）。
// 语义：Fit 锁定的是"各图自适应"模式、Actual 恒 1:1、Free 保持数值倍率；
// 首图或 clearImage 后无前态，仍走默认策略（大图→适应，小图→1:1）。

// 最小 1x1 双帧 GIF89a（白→黑），免外部夹具（同 ImageViewAnimationTest）。
static const unsigned char kAnimGifData[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61,
    0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00,
    0xFF, 0xFF, 0xFF,  0x00, 0x00, 0x00,
    0x21, 0xFF, 0x0B,
    0x4E, 0x45, 0x54, 0x53, 0x43, 0x41, 0x50, 0x45, 0x32, 0x2E, 0x30,
    0x03, 0x01, 0x00, 0x00, 0x00,
    0x21, 0xF9, 0x04, 0x00, 0x32, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x44, 0x01, 0x00,
    0x21, 0xF9, 0x04, 0x00, 0x32, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x4C, 0x01, 0x00,
    0x3B
};

namespace {

QString writeAnimGif(const QDir& dir) {
    const QString path = dir.absoluteFilePath(QStringLiteral("anim.gif"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(reinterpret_cast<const char*>(kAnimGifData),
            static_cast<qint64>(sizeof(kAnimGifData)));
    return path;
}

QImage makeImage(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::darkGray);
    return img;
}

// 视口尺寸参与 fit/actual 决策与平移映射，必须先曝光窗口取得确定尺寸。
void prepareView(ImageView& view, int w = 400, int h = 300) {
    view.resize(w, h);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
}

}  // namespace

class ImageViewLockTest : public QObject {
    Q_OBJECT

private slots:
    void unlockedResetsZoomOnNewImage();
    void lockedFreeZoomPersists();
    void lockedFitRefitsPerImage();
    void lockedActualStaysActual();
    void lockKicksInOnlyWithPriorImage();
    void lockedPanKeepsRelativeCenter();
    void panLockOffRecentersNewImage();
    void lockedZoomAppliesToMovie();
    void reloadClearKeepsLockAcrossLoadingGap();   // 复核修正:加载清屏不丢前态
    void transientPriorConsumedOnce();
    void consecutiveReloadClearsKeepPrior();       // 13c复核修正:连续加载不丢前态
    void upscaleOnFitsSmallImage();                // P13c:小图放大适应窗口
    void upscaleDoesNotOverrideLock();
    void viewMemoryRememberRestoreRoundTrip();     // P13d:每图视图状态记忆
    void viewMemoryDisabledClearsRecords();
    void longImageFitsWidthFromTop();              // B8-05:长图默认适应宽度、从顶端开始
    void longImageWheelPansCtrlZooms();            // B8-05:长图滚轮平移,Ctrl+滚轮缩放
    void longImageDoubleClickReturnsToWidth();     // B8-05:双击回到适应宽度
};

// 回归：默认不锁定，切图重置为默认策略（大图→适应窗口）。
void ImageViewLockTest::unlockedResetsZoomOnNewImage() {
    ImageView view;
    prepareView(view);
    view.setImage(makeImage(800, 600));
    view.setZoom(2.5);
    QCOMPARE(view.zoom(), qreal(2.5));

    view.setImage(makeImage(800, 600));
    QVERIFY(view.zoom() < 1.0);   // 大图重新 fit，手动倍率被重置
}

// 锁定后：手动缩放（Free）的倍率跨图保持。
void ImageViewLockTest::lockedFreeZoomPersists() {
    ImageView view;
    prepareView(view);
    view.setLockZoom(true);
    view.setImage(makeImage(800, 600));
    view.setZoom(2.5);

    view.setImage(makeImage(1000, 500));
    QCOMPARE(view.zoom(), qreal(2.5));

    view.setImage(makeImage(600, 900));   // 连续切图仍保持
    QCOMPARE(view.zoom(), qreal(2.5));
}

// 锁定的是"适应窗口"模式本身：各图按自身尺寸 refit，数值不冻结。
void ImageViewLockTest::lockedFitRefitsPerImage() {
    ImageView view;
    prepareView(view);
    view.setLockZoom(true);
    view.setImage(makeImage(800, 600));   // Fit，约 0.5
    const qreal zoomA = view.zoom();
    QVERIFY(zoomA < 1.0);

    view.setImage(makeImage(2000, 300));  // 纵横比不同，refit 后倍率不同
    const qreal zoomB = view.zoom();
    QVERIFY(zoomB < 1.0);
    QVERIFY(!qFuzzyCompare(zoomA, zoomB));
}

// 锁定 + Actual：新图仍 1:1（不锁定时大图会被 refit）。
void ImageViewLockTest::lockedActualStaysActual() {
    ImageView view;
    prepareView(view);
    view.setLockZoom(true);
    view.setImage(makeImage(800, 600));
    view.actualSize();
    QCOMPARE(view.zoom(), qreal(1.0));

    view.setImage(makeImage(900, 700));
    QCOMPARE(view.zoom(), qreal(1.0));
}

// clearImage 后无前态：即使开着锁，下一张仍走默认策略。
void ImageViewLockTest::lockKicksInOnlyWithPriorImage() {
    ImageView view;
    prepareView(view);
    view.setLockZoom(true);
    view.setImage(makeImage(800, 600));
    view.setZoom(3.0);

    view.clearImage();
    view.setImage(makeImage(800, 600));
    QVERIFY(view.zoom() < 1.0);   // 默认 fit，而非残留 3.0
}

// 保持平移：视口中心在旧图内的相对位置按比例映射到新图。
void ImageViewLockTest::lockedPanKeepsRelativeCenter() {
    ImageView view;
    prepareView(view, 200, 200);
    view.setLockZoom(true);
    view.setLockPan(true);
    view.setImage(makeImage(1000, 1000));
    view.setZoom(2.0);
    view.setCenter(QPointF(750.0, 500.0));   // 比例 (0.75, 0.5)

    view.setImage(makeImage(500, 1000));
    const QPointF c = view.center();
    QVERIFY(qAbs(c.x() - 375.0) < 8.0);   // 0.75 * 500
    QVERIFY(qAbs(c.y() - 500.0) < 8.0);   // 0.50 * 1000
}

// 只锁缩放不锁平移：新图显式居中，不残留旧滚动位置。
void ImageViewLockTest::panLockOffRecentersNewImage() {
    ImageView view;
    prepareView(view, 200, 200);
    view.setLockZoom(true);
    view.setLockPan(false);
    view.setImage(makeImage(1000, 1000));
    view.setZoom(2.0);
    view.setCenter(QPointF(100.0, 100.0));   // 挪向左上角

    view.setImage(makeImage(1000, 1000));
    const QPointF c = view.center();
    QVERIFY(qAbs(c.x() - 500.0) < 8.0);
    QVERIFY(qAbs(c.y() - 500.0) < 8.0);
}

// setMovie 与 setImage 同样遵守锁定（1x1 GIF 默认会走 1:1，锁定后保持旧倍率）。
void ImageViewLockTest::lockedZoomAppliesToMovie() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    ImageView view;
    prepareView(view);
    view.setLockZoom(true);
    view.setImage(makeImage(800, 600));
    view.setZoom(3.0);

    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);   // 所有权移交
    QCOMPARE(view.imageSize(), QSize(1, 1));
    QCOMPARE(view.zoom(), qreal(3.0));
}

// Codex 高级发现的复核修正:宿主加载路径(kDocumentLoading)会先清屏再 setImage,
// clearImageForReload() 须暂存前态,否则锁定在慢解码/未预读路径静默失效。
void ImageViewLockTest::reloadClearKeepsLockAcrossLoadingGap() {
    ImageView view;
    prepareView(view, 200, 200);
    view.setLockZoom(true);
    view.setLockPan(true);
    view.setImage(makeImage(1000, 1000));
    view.setZoom(2.5);
    view.setCenter(QPointF(750.0, 500.0));

    view.clearImageForReload();                    // 加载过渡:清屏但保留前态
    QCOMPARE(view.imageSize(), QSize(0, 0));

    view.setImage(makeImage(500, 1000));
    QCOMPARE(view.zoom(), qreal(2.5));             // 倍率跨过加载间隙保持
    const QPointF c = view.center();
    QVERIFY(qAbs(c.x() - 375.0) < 8.0);            // 平移比例同样保持
    QVERIFY(qAbs(c.y() - 500.0) < 8.0);
}

// 暂存前态只消费一次;普通 clearImage() 则彻底丢弃前态(关文档语义)。
void ImageViewLockTest::transientPriorConsumedOnce() {
    ImageView view;
    prepareView(view);
    view.setLockZoom(true);
    view.setImage(makeImage(800, 600));
    view.setZoom(3.0);

    view.clearImageForReload();
    view.setImage(makeImage(800, 600));
    QCOMPARE(view.zoom(), qreal(3.0));

    view.clearImage();                             // 关文档:丢弃前态
    view.setImage(makeImage(800, 600));
    QVERIFY(view.zoom() < 1.0);                    // 回默认 fit,无残留 3.0
}

// Codex 中级项复核修正:快速翻页时 loading 事件连发(前一张从未 opened),
// 第二次清屏不得用空视图的无效前态覆盖仍未消费的有效暂存。
void ImageViewLockTest::consecutiveReloadClearsKeepPrior() {
    ImageView view;
    prepareView(view);
    view.setLockZoom(true);
    view.setImage(makeImage(800, 600));
    view.setZoom(2.5);

    view.clearImageForReload();   // loading:A → B
    view.clearImageForReload();   // loading:B → C(B 未及解码)
    view.setImage(makeImage(800, 600));
    QCOMPARE(view.zoom(), qreal(2.5));   // 前态穿过两次清屏仍保持
}

// P13c:开启"小图放大适应窗口"后,默认策略对小图也进 Fit(放大铺满);
// 关闭(默认)保持既有行为(小图 1:1)。
void ImageViewLockTest::upscaleOnFitsSmallImage() {
    ImageView view;
    prepareView(view, 400, 300);

    view.setImage(makeImage(100, 50));             // 默认:小图 1:1
    QCOMPARE(view.zoom(), qreal(1.0));

    view.setUpscaleSmallFit(true);
    view.setImage(makeImage(100, 50));             // 开启:放大适应(≈3 倍)
    QVERIFY(view.zoom() > 1.5);

    view.setImage(makeImage(800, 600));            // 大图仍适应缩小
    QVERIFY(view.zoom() < 1.0);
}

// 小图放大只改"默认策略";锁定生效时仍按锁定沿用旧倍率。
void ImageViewLockTest::upscaleDoesNotOverrideLock() {
    ImageView view;
    prepareView(view);
    view.setUpscaleSmallFit(true);
    view.setLockZoom(true);
    view.setImage(makeImage(800, 600));
    view.setZoom(2.0);

    view.setImage(makeImage(100, 50));             // 锁定优先:保持 2.0 而非放大适应
    QCOMPARE(view.zoom(), qreal(2.0));
}

// P13d:每图视图状态记忆——宿主换图前 remember(key),回看打开后 restore(key),
// 缩放/平移比例/朝向全部还原;与锁定无关(独立生效)。
void ImageViewLockTest::viewMemoryRememberRestoreRoundTrip() {
    ImageView view;
    prepareView(view, 200, 200);
    view.setViewMemoryEnabled(true);
    view.setImage(makeImage(1000, 1000));
    view.rotateRight();                        // 90°(方图,显示尺寸不变)
    view.setZoom(2.0);
    view.setCenter(QPointF(750.0, 500.0));
    view.rememberViewState(QStringLiteral("a"));

    view.setImage(makeImage(800, 600));        // 换图:默认策略 + 朝向复位
    QCOMPARE(view.rotation(), 0);
    QVERIFY(!view.restoreViewState(QStringLiteral("unknown")));   // 无记录

    view.setImage(makeImage(1000, 1000));      // 回看 a
    QVERIFY(view.restoreViewState(QStringLiteral("a")));
    QCOMPARE(view.rotation(), 90);
    QCOMPARE(view.zoom(), qreal(2.0));
    const QPointF c = view.center();
    QVERIFY(qAbs(c.x() - 750.0) < 8.0);
    QVERIFY(qAbs(c.y() - 500.0) < 8.0);
}

// 记忆开关:关闭即清空既有记录;关闭期间 remember 为 no-op。
void ImageViewLockTest::viewMemoryDisabledClearsRecords() {
    ImageView view;
    prepareView(view);
    view.setViewMemoryEnabled(true);
    view.setImage(makeImage(800, 600));
    view.setZoom(2.0);
    view.rememberViewState(QStringLiteral("a"));

    view.setViewMemoryEnabled(false);
    QVERIFY(!view.restoreViewState(QStringLiteral("a")));   // 关闭:不还原
    view.rememberViewState(QStringLiteral("b"));            // 关闭:不记录

    view.setViewMemoryEnabled(true);
    QVERIFY(!view.restoreViewState(QStringLiteral("a")));   // 记录已清空
    QVERIFY(!view.restoreViewState(QStringLiteral("b")));
}

namespace {
void sendWheel(ImageView& view, int dy, Qt::KeyboardModifiers mods) {
    const QPointF pos = view.viewport()->rect().center();
    QWheelEvent ev(pos, view.viewport()->mapToGlobal(pos), QPoint(), QPoint(0, dy), Qt::NoButton, mods,
                   Qt::NoScrollPhase, false);
    QApplication::sendEvent(view.viewport(), &ev);
}
}  // namespace

void ImageViewLockTest::longImageFitsWidthFromTop() {
    ImageView view;
    prepareView(view, 600, 400);
    view.setImage(makeImage(300, 4000));               // 高 ≥ 3 倍宽 → 长图
    QVERIFY(view.isLongImage());
    QCOMPARE(view.fitKind(), ImageView::FitKind::Width);
    QCOMPARE(view.zoom(), qreal(1.0));                 // 比视口窄:不放大
    QVERIFY(view.verticalPosition() < 0.01);           // 从顶端开始
    view.setImage(makeImage(1000, 4000));              // 宽于视口:按宽缩
    QCOMPARE(view.fitKind(), ImageView::FitKind::Width);
    QVERIFY(qAbs(view.zoom() * 1000 - (view.viewport()->width() - 2)) < 2.0);
    view.setImage(makeImage(1200, 900));               // 普通图仍是适应窗口
    QVERIFY(!view.isLongImage());
    QCOMPARE(view.fitKind(), ImageView::FitKind::Window);
}

void ImageViewLockTest::longImageWheelPansCtrlZooms() {
    ImageView view;
    prepareView(view, 600, 400);
    view.setWheelNavigatesImages(true);                // 长图上照样是平移,不翻图
    QSignalSpy nav(&view, &ImageView::wheelNavigateRequested);
    view.setImage(makeImage(300, 4000));
    const qreal zoom = view.zoom();
    sendWheel(view, -120, Qt::NoModifier);             // 向下滚
    QVERIFY(view.verticalPosition() > 0.0);
    QCOMPARE(view.zoom(), zoom);
    QCOMPARE(nav.count(), 0);
    sendWheel(view, 120, Qt::ControlModifier);         // Ctrl+滚轮放大
    QVERIFY(view.zoom() > zoom);
    QCOMPARE(view.fitKind(), ImageView::FitKind::Free);
}

void ImageViewLockTest::longImageDoubleClickReturnsToWidth() {
    ImageView view;
    prepareView(view, 600, 400);
    view.setImage(makeImage(300, 4000));
    view.fitToWindow();
    QCOMPARE(view.fitKind(), ImageView::FitKind::Window);
    QTest::mouseDClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, view.viewport()->rect().center());
    QCOMPARE(view.fitKind(), ImageView::FitKind::Width);
    QVERIFY(view.verticalPosition() < 0.01);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewLock, ImageViewLockTest)
#include "ImageViewLockTest.moc"
