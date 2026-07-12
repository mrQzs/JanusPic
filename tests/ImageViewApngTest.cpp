// F18 片3b:ImageView::setFrameSequence——APNG 帧序列接管与
// setImage/setMovie/clearImage 四向互斥(任一入口停并析构旧播放体),
// 朝向复位与逐帧推进对齐 setMovie 语义。夹具直接构造 ApngResult
// (播放通道不关心字节流,组帧正确性归 ApngDecoderTest)。

#include "ImageView.h"

#include "FrameSequencePlayer.h"

#include "AnimFixtures.h"

#include <QMovie>
#include <QTemporaryDir>
#include <QtTest>

using janus::core::ApngFrame;
using janus::core::ApngResult;
using janus::ui::FrameSequencePlayer;
using janus::ui::ImageView;

namespace {

QImage solid(QColor c) {
    QImage img(1, 1, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

ApngResult twoFrames(int delayMs = 20) {
    ApngResult r;
    r.frames += ApngFrame{solid(Qt::white), delayMs};
    r.frames += ApngFrame{solid(Qt::black), delayMs};
    return r;
}

FrameSequencePlayer* playerOf(ImageView& v) {
    return v.findChild<FrameSequencePlayer*>();
}

}  // namespace

class ImageViewApngTest : public QObject {
    Q_OBJECT

private slots:
    void setFrameSequenceShowsFirstFrame() {
        ImageView view;
        view.setFrameSequence(twoFrames());
        QCOMPARE(view.imageSize(), QSize(1, 1));
        QCOMPARE(view.currentSourceImage().pixelColor(0, 0), QColor(Qt::white));
        QVERIFY(playerOf(view));
    }

    void framesAdvanceIntoDisplaySource() {
        ImageView view;
        view.setFrameSequence(twoFrames());
        QTRY_VERIFY_WITH_TIMEOUT(
            view.currentSourceImage().pixelColor(0, 0) == QColor(Qt::black),
            5000);
    }

    void setFrameSequenceResetsOrientation() {
        ImageView view;
        QImage img(8, 4, QImage::Format_RGB32);
        img.fill(Qt::blue);
        view.setImage(img);
        view.rotateRight();
        QCOMPARE(view.rotation(), 90);

        view.setFrameSequence(twoFrames());
        QCOMPARE(view.rotation(), 0);
        QVERIFY(!view.flippedH());
        QVERIFY(!view.flippedV());
    }

    void invalidSequenceClearsView() {
        ImageView view;
        view.setImage(solid(Qt::red));
        view.setFrameSequence(ApngResult{});
        QCOMPARE(view.imageSize(), QSize(0, 0));
        QVERIFY(!playerOf(view));
    }

    void setImageStopsSequence() {
        ImageView view;
        view.setFrameSequence(twoFrames());
        QVERIFY(playerOf(view));
        QImage img(2, 2, QImage::Format_RGB32);
        img.fill(Qt::green);
        view.setImage(img);
        QVERIFY(!playerOf(view));                 // 播放体已析构
        QCOMPARE(view.imageSize(), QSize(2, 2));
        // 静帧不再被动画覆盖。
        QTest::qWait(60);
        QCOMPARE(view.currentSourceImage().pixelColor(0, 0), QColor(Qt::green));
    }

    void setMovieStopsSequenceAndViceVersa() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString gif = animfx::writeAnimGif(QDir(tmp.path()));
        QVERIFY(!gif.isEmpty());

        ImageView view;
        view.setFrameSequence(twoFrames());
        QVERIFY(playerOf(view));
        auto* movie = new QMovie(gif);
        QVERIFY(movie->isValid());
        view.setMovie(movie);                     // 序列 → QMovie
        QVERIFY(!playerOf(view));
        QVERIFY(view.findChild<QMovie*>());

        view.setFrameSequence(twoFrames());       // QMovie → 序列
        QVERIFY(playerOf(view));
        QVERIFY(!view.findChild<QMovie*>());
    }

    void clearImageStopsSequence() {
        ImageView view;
        view.setFrameSequence(twoFrames());
        QVERIFY(playerOf(view));
        view.clearImage();
        QVERIFY(!playerOf(view));
        QCOMPARE(view.imageSize(), QSize(0, 0));
    }
};

QTEST_MAIN(ImageViewApngTest)
#include "ImageViewApngTest.moc"
