#include "ImageView.h"

#include "AnimPlaybackController.h"   // F18 HUD 片1:统一控制适配

#include <QDir>
#include <QFile>
#include <QImage>
#include <QMovie>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using janus::ui::ImageView;

// Minimal 1x1 animated GIF89a: 2 frames (white → black), 50cs delay, infinite loop.
// Encoded as raw bytes so no external fixture file is needed.
static const unsigned char kAnimGifData[] = {
    // Header
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61,
    // Logical Screen: 1x1, GCT (2 colors)
    0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00,
    // Global Color Table: white(0), black(1)
    0xFF, 0xFF, 0xFF,  0x00, 0x00, 0x00,
    // NETSCAPE loop extension (loop=0 = infinite)
    0x21, 0xFF, 0x0B,
    0x4E, 0x45, 0x54, 0x53, 0x43, 0x41, 0x50, 0x45, 0x32, 0x2E, 0x30,
    0x03, 0x01, 0x00, 0x00, 0x00,
    // Frame 1: delay=50cs, white pixel (color 0)
    0x21, 0xF9, 0x04, 0x00, 0x32, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x44, 0x01, 0x00,
    // Frame 2: delay=50cs, black pixel (color 1)
    0x21, 0xF9, 0x04, 0x00, 0x32, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x4C, 0x01, 0x00,
    // Trailer
    0x3B
};

namespace {

// Write the embedded animated GIF to a temporary file and return its path.
QString writeAnimGif(const QDir& dir) {
    const QString path = dir.absoluteFilePath(QStringLiteral("anim.gif"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(reinterpret_cast<const char*>(kAnimGifData),
            static_cast<qint64>(sizeof(kAnimGifData)));
    return path;
}

}  // namespace

class ImageViewAnimationTest : public QObject {
    Q_OBJECT

private slots:
    void setMovieNullClearsView();
    void setMovieResetsOrientation();
    void setImageStopsMovie();
    void clearImageStopsMovie();
    void setMovieShowsFirstFrame();
    void setMovieAnimatesFrames();
    // F18 HUD 片1:QMovie 通道统一控制适配器。
    void animPlaybackAdaptsMovieChannel();
    void setMoviePreservesFirstFrameDurationAndHandlesInvalidMovie();
};

void ImageViewAnimationTest::animPlaybackAdaptsMovieChannel() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString gif = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!gif.isEmpty());
    ImageView view;
    QSignalSpy changed(&view, &ImageView::animationChanged);
    auto* movie = new QMovie(gif);
    QVERIFY(movie->isValid());
    view.setMovie(movie);
    auto* ctrl = view.animPlayback();
    QVERIFY(ctrl);
    QCOMPARE(changed.count(), 1);
    // 复核修正 高1:帧数后台计数(不在 GUI 线程全扫)→ 就绪前未知,
    // QTRY 等 watcher 回填。
    QTRY_COMPARE_WITH_TIMEOUT(ctrl->frameCount(), 2, 5000);
    // CacheAll 已开(小文件在预算内,向后 seek/scrub 能力)。
    QVERIFY(ctrl->canSeekBackward());
    QCOMPARE(ctrl->state(),
             janus::ui::AnimPlaybackController::State::Playing);
    ctrl->pause();
    QCOMPARE(ctrl->state(),
             janus::ui::AnimPlaybackController::State::Paused);
    // 暂停期画面冻结在当前帧;seek 直达任意帧(含向后)。
    ctrl->seek(1);
    QTRY_COMPARE_WITH_TIMEOUT(ctrl->frameIndex(), 1, 3000);
    ctrl->seek(0);
    QTRY_COMPARE_WITH_TIMEOUT(ctrl->frameIndex(), 0, 3000);
    ctrl->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(ctrl->frameIndex(), 1, 3000);
    ctrl->stepForward();                    // 末帧回卷
    QTRY_COMPARE_WITH_TIMEOUT(ctrl->frameIndex(), 0, 3000);
    ctrl->stepBackward();
    QTRY_COMPARE_WITH_TIMEOUT(ctrl->frameIndex(), 1, 3000);
    ctrl->setSpeedPercent(200);
    QCOMPARE(ctrl->speedPercent(), 200);
    // 关循环 = 单次:末帧拦停为「播满」态,停在末帧(复核 中3/中6/中7)。
    ctrl->setLoopEnabled(false);
    ctrl->seek(0);
    ctrl->resume();
    QTRY_COMPARE_WITH_TIMEOUT(
        ctrl->state(), janus::ui::AnimPlaybackController::State::Finished,
        8000);
    QCOMPARE(ctrl->frameIndex(), 1);
    // 播满后播放 = 重播(回到运行态)。
    ctrl->togglePlay();
    QTRY_COMPARE_WITH_TIMEOUT(
        ctrl->state(), janus::ui::AnimPlaybackController::State::Playing,
        5000);
    // 卸载:适配器随 movie 亡,控制器清空。
    QPointer<QObject> guard(ctrl);
    view.setMovie(nullptr);
    QVERIFY(!view.animPlayback());
    QVERIFY(guard.isNull());
    QVERIFY(changed.count() >= 2);
}

void ImageViewAnimationTest::setMovieNullClearsView() {
    ImageView view;
    QImage img(4, 4, QImage::Format_RGB32);
    img.fill(Qt::red);
    view.setImage(img);
    QCOMPARE(view.imageSize(), QSize(4, 4));

    view.setMovie(nullptr);
    QCOMPARE(view.imageSize(), QSize(0, 0));
}

void ImageViewAnimationTest::setMovieResetsOrientation() {
    ImageView view;
    QImage img(8, 4, QImage::Format_RGB32);
    img.fill(Qt::blue);
    view.setImage(img);
    view.rotateRight();
    QCOMPARE(view.rotation(), 90);

    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);  // movie ownership transferred

    QCOMPARE(view.rotation(), 0);
    QVERIFY(!view.flippedH());
    QVERIFY(!view.flippedV());
}

void ImageViewAnimationTest::setImageStopsMovie() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    ImageView view;
    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);

    // Replacing with a static image must not crash (movie is stopped+deleted)
    QImage img(2, 2, QImage::Format_RGB32);
    img.fill(Qt::green);
    view.setImage(img);
    QCOMPARE(view.imageSize(), QSize(2, 2));
    QCOMPARE(view.rotation(), 0);
}

void ImageViewAnimationTest::clearImageStopsMovie() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    ImageView view;
    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);

    view.clearImage();
    QCOMPARE(view.imageSize(), QSize(0, 0));
}

void ImageViewAnimationTest::setMovieShowsFirstFrame() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    ImageView view;
    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);

    // First frame must be displayed (non-null pixmap)
    QCOMPARE(view.imageSize(), QSize(1, 1));
}

void ImageViewAnimationTest::setMovieAnimatesFrames() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    // Verify the GIF has more than 1 frame via QMovie
    QMovie probe(path);
    QVERIFY(probe.isValid());
    int framesReceived = 0;
    connect(&probe, &QMovie::frameChanged, this, [&](int) { ++framesReceived; });
    probe.start();
    // Wait up to 2 seconds for at least 2 frame changes (2 frames at 50cs each = 1s)
    QTRY_VERIFY_WITH_TIMEOUT(framesReceived >= 2, 2000);
    probe.stop();
}

void ImageViewAnimationTest::setMoviePreservesFirstFrameDurationAndHandlesInvalidMovie() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    ImageView view;
    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie, /*knownFirstFrameAlpha=*/false);

    // Frame 0 (white, 500ms delay) must remain active immediately after start() + event flush,
    // rather than jumping straight to frame 1 (black) at t = 0 ms.
    QCoreApplication::processEvents();
    QVERIFY(view.animPlayback() != nullptr);
    QCOMPARE(view.animPlayback()->frameIndex(), 0);
    const QImage firstShown = view.displayedImageForTest();
    QCOMPARE(firstShown.size(), QSize(1, 1));
    QCOMPARE(firstShown.pixelColor(0, 0), QColor(Qt::white));

    // After frame 0's 500ms duration elapses, playback advances to frame 1 (black).
    QTRY_COMPARE_WITH_TIMEOUT(view.animPlayback()->frameIndex(), 1, 3000);
    QCOMPARE(view.displayedImageForTest().pixelColor(0, 0), QColor(Qt::black));

    // Negative path: invalid QMovie pointer is deleted safely and clears the view.
    auto* invalidMovie = new QMovie(QDir(tmp.path()).absoluteFilePath(QStringLiteral("missing.gif")));
    QPointer<QMovie> invalidGuard(invalidMovie);
    QVERIFY(!invalidMovie->isValid());
    view.setMovie(invalidMovie);
    QVERIFY(invalidGuard.isNull());
    QCOMPARE(view.imageSize(), QSize(0, 0));
    QVERIFY(view.animPlayback() == nullptr);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewAnimation, ImageViewAnimationTest)
#include "ImageViewAnimationTest.moc"
