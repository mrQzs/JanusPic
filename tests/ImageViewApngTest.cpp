// F18 片3b:ImageView::setFrameSequence——APNG 帧序列接管与
// setImage/setMovie/clearImage 四向互斥(任一入口停并析构旧播放体),
// 朝向复位与逐帧推进对齐 setMovie 语义。夹具直接构造 ApngResult
// (播放通道不关心字节流,组帧正确性归 ApngDecoderTest)。

#include "ImageView.h"

#include "AnimPlaybackController.h"   // F18 HUD 片1:统一控制适配
#include "FrameSequencePlayer.h"

#include "AnimFixtures.h"

#include <QMovie>
#include <QPointer>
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
        auto* player = playerOf(view);
        QVERIFY(player);
        // 在目标帧到达时立即暂停，避免 Debug 下 QTRY 轮询总是与
        // 20ms 白/黑循环同相，从而错过短暂的黑帧。frameChanged 在
        // frameIndexChanged 前同步送达，所以暂停时画布已完成更新。
        connect(player, &FrameSequencePlayer::frameIndexChanged, player,
                [player](int index) {
                    if (index == 1) player->pause();
                });
        QTRY_COMPARE_WITH_TIMEOUT(player->frameIndex(), 1, 5000);
        QCOMPARE(view.currentSourceImage().pixelColor(0, 0), QColor(Qt::black));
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

    // ---- F18 HUD 片1:统一播放控制(APNG 通道适配器生命周期与语义) ----

    void animPlaybackLifecycleFollowsSequence() {
        ImageView view;
        QSignalSpy changed(&view, &ImageView::animationChanged);
        QVERIFY(!view.animPlayback());            // 无动画:空
        view.setFrameSequence(twoFrames(500));
        auto* ctrl = view.animPlayback();
        QVERIFY(ctrl);
        QCOMPARE(changed.count(), 1);             // 装载收敛点
        QCOMPARE(ctrl->frameCount(), 2);
        QCOMPARE(ctrl->state(), janus::ui::AnimPlaybackController::State::Playing);
        QVERIFY(ctrl->canSeekBackward());
        // 卸载:控制器清空 + 再发收敛信号;适配器随播放体销毁。
        QPointer<QObject> guard(ctrl);
        view.setImage(solid(Qt::green));
        QVERIFY(!view.animPlayback());
        QVERIFY(changed.count() >= 2);
        QVERIFY(guard.isNull());                  // 子对象随 player 亡
    }

    void animPlaybackControlsDriveSequencePlayer() {
        ImageView view;
        view.setFrameSequence(twoFrames(500));
        auto* ctrl = view.animPlayback();
        QVERIFY(ctrl);
        ctrl->pause();
        QCOMPARE(playerOf(view)->state(),
                 FrameSequencePlayer::State::Paused);
        QSignalSpy idx(ctrl,
                       &janus::ui::AnimPlaybackController::frameIndexChanged);
        ctrl->seek(1);
        QCOMPARE(playerOf(view)->frameIndex(), 1);
        QCOMPARE(idx.last().at(0).toInt(), 1);    // 适配器转发帧号
        QCOMPARE(view.currentSourceImage().pixelColor(0, 0),
                 QColor(Qt::black));              // seek 帧已上画布
        ctrl->setSpeedPercent(200);
        QCOMPARE(playerOf(view)->speedPercent(), 200);
        ctrl->setLoopEnabled(false);
        QCOMPARE(playerOf(view)->loopMode(),
                 FrameSequencePlayer::LoopMode::ForceOnce);
        QVERIFY(!ctrl->loopEnabled());
        ctrl->setLoopEnabled(true);
        QVERIFY(ctrl->loopEnabled());
        // 导出访问器:当前帧原始像素。
        QCOMPARE(ctrl->currentFrameImage().pixelColor(0, 0),
                 QColor(Qt::black));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewApng, ImageViewApngTest)
#include "ImageViewApngTest.moc"
