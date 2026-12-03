#include "PlaybackBar.h"
#include "AnimPlaybackController.h"
#include "FrameSequencePlayer.h"
#include "SegmentedControl.h"

#include "janus/core/ApngDecoder.h"

#include <QCoreApplication>
#include <QEvent>
#include <QImage>
#include <QLabel>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QSlider>
#include <QToolButton>
#include <QWidget>
#include <QtTest>

using janus::core::ApngFrame;
using janus::core::ApngResult;
using janus::ui::AnimPlaybackController;
using janus::ui::FrameSequenceAdapter;
using janus::ui::FrameSequencePlayer;
using janus::ui::PlaybackBar;
using janus::ui::SegmentedControl;

namespace {
ApngResult makeSequence(int count, int delayMs = 50) {
    ApngResult seq;
    seq.loopCount = 0;
    for (int i = 0; i < count; ++i) {
        ApngFrame f;
        f.image = QImage(8, 8, QImage::Format_ARGB32);
        f.image.fill(QColor(20 * i, 40, 200));
        f.delayMs = delayMs;
        seq.frames.append(f);
    }
    return seq;
}

class EdgeAnimController final : public AnimPlaybackController {
public:
    using AnimPlaybackController::AnimPlaybackController;
    State  state() const override { return State::Paused; }
    int    frameIndex() const override { return 0; }
    int    frameCount() const override { return m_count; }
    int    speedPercent() const override { return 100; }
    bool   loopEnabled() const override { return false; }
    bool   canSeekBackward() const override { return m_canBack; }
    int    totalDurationMs() const override { return m_duration; }
    int    elapsedMs() const override { return m_elapsed; }
    int    currentDelayMs() const override { return 40; }
    QImage currentFrameImage() const override { return {}; }
    void   togglePlay() override {}
    void   pause() override {}
    void   resume() override {}
    void   seek(int) override {}
    void   stepForward() override {}
    void   stepBackward() override {}
    void   setSpeedPercent(int) override {}
    void   setLoopEnabled(bool) override {}

    int  m_count = 0;
    bool m_canBack = false;
    int  m_duration = -1;
    int  m_elapsed = -1;
};
}  // namespace

class PlaybackBarTest : public QObject {
    Q_OBJECT
private slots:
    void nullParentAndSyncNullptrHide();
    void syncFromRealFrameSequenceAdapterAndNoFeedbackLoop();
    void edgeControllerUnknownCountAndNoBackwardSeek();
    void controlsEmitExpectedSignalsAndBubbleBehavior();
    void setAccentAndTinyParentRelayout();
};

void PlaybackBarTest::nullParentAndSyncNullptrHide() {
    PlaybackBar nullBar(nullptr);
    QCOMPARE(nullBar.objectName(), QStringLiteral("playbackBar"));
    QVERIFY(!nullBar.isVisible());
    nullBar.relayout();
    nullBar.syncFrom(nullptr);
    QVERIFY(!nullBar.isVisible());

    QWidget host;
    host.resize(960, 600);
    PlaybackBar bar(&host);
    auto* hint = host.findChild<QLabel*>(QStringLiteral("playbarKbdHint"));
    QVERIFY(hint);
    QVERIFY(!bar.isVisibleTo(&host));
    QVERIFY(!hint->isVisibleTo(&host));

    FrameSequencePlayer player(makeSequence(3));
    FrameSequenceAdapter adapter(&player);
    bar.syncFrom(&adapter);
    QVERIFY(bar.isVisibleTo(&host));

    bar.syncFrom(nullptr);
    QVERIFY(!bar.isVisibleTo(&host));
    QVERIFY(!hint->isVisibleTo(&host));
}

void PlaybackBarTest::syncFromRealFrameSequenceAdapterAndNoFeedbackLoop() {
    QWidget host;
    host.resize(960, 600);
    PlaybackBar bar(&host);

    FrameSequencePlayer player(makeSequence(4, 50));
    FrameSequenceAdapter adapter(&player);

    QSignalSpy playSpy(&bar, &PlaybackBar::playToggleRequested);
    QSignalSpy seekSpy(&bar, &PlaybackBar::seekRequested);
    QSignalSpy stepSpy(&bar, &PlaybackBar::stepRequested);
    QSignalSpy firstSpy(&bar, &PlaybackBar::firstFrameRequested);
    QSignalSpy lastSpy(&bar, &PlaybackBar::lastFrameRequested);
    QSignalSpy speedSpy(&bar, &PlaybackBar::speedPercentRequested);
    QSignalSpy loopSpy(&bar, &PlaybackBar::loopToggleRequested);
    QSignalSpy exportSpy(&bar, &PlaybackBar::exportFrameRequested);
    QSignalSpy scrubSpy(&bar, &PlaybackBar::scrubPressed);

    bar.syncFrom(&adapter);
    QVERIFY(bar.isVisibleTo(&host));

    auto* scrub = bar.findChild<QSlider*>(QStringLiteral("playbarScrub"));
    auto* frameLbl = bar.findChild<QLabel*>(QStringLiteral("playbarFrame"));
    auto* timeLbl = bar.findChild<QLabel*>(QStringLiteral("playbarTime"));
    auto* playBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarPlay"));
    auto* stepBack = bar.findChild<QToolButton*>(QStringLiteral("playbarStepBack"));
    auto* speedSeg = bar.findChild<SegmentedControl*>(QStringLiteral("playbarSpeedSeg"));
    auto* loopBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarLoop"));
    QVERIFY(scrub && frameLbl && timeLbl && playBtn && stepBack && speedSeg && loopBtn);

    QVERIFY(scrub->isEnabled());
    QCOMPARE(scrub->minimum(), 0);
    QCOMPARE(scrub->maximum(), 3);
    QVERIFY(stepBack->isEnabled());
    QVERIFY(timeLbl->isVisibleTo(&bar));
    QCOMPARE(timeLbl->text(), QStringLiteral("0.00 / 0.20 s"));
    QVERIFY(frameLbl->text().contains(QStringLiteral("/ 4")));
    QCOMPARE(speedSeg->currentIndex(), 1);
    QVERIFY(loopBtn->isChecked());

    player.start();
    adapter.setSpeedPercent(200);
    adapter.setLoopEnabled(false);
    bar.syncFrom(&adapter);
    QVERIFY(playBtn->toolTip().contains(QStringLiteral("暂停")));
    QCOMPARE(speedSeg->currentIndex(), 2);
    QVERIFY(!loopBtn->isChecked());

    // syncFrom must never bounce control signals back to the host.
    QCOMPARE(playSpy.count(), 0);
    QCOMPARE(seekSpy.count(), 0);
    QCOMPARE(stepSpy.count(), 0);
    QCOMPARE(firstSpy.count(), 0);
    QCOMPARE(lastSpy.count(), 0);
    QCOMPARE(speedSpy.count(), 0);
    QCOMPARE(loopSpy.count(), 0);
    QCOMPARE(exportSpy.count(), 0);
    QCOMPARE(scrubSpy.count(), 0);
    player.stop();
}

void PlaybackBarTest::edgeControllerUnknownCountAndNoBackwardSeek() {
    QWidget host;
    host.resize(960, 600);
    PlaybackBar bar(&host);

    EdgeAnimController edge;
    edge.m_count = 0;
    edge.m_canBack = false;
    edge.m_duration = -1;
    edge.m_elapsed = -1;
    bar.syncFrom(&edge);

    auto* scrub = bar.findChild<QSlider*>(QStringLiteral("playbarScrub"));
    auto* stepBack = bar.findChild<QToolButton*>(QStringLiteral("playbarStepBack"));
    auto* timeLbl = bar.findChild<QLabel*>(QStringLiteral("playbarTime"));
    auto* frameLbl = bar.findChild<QLabel*>(QStringLiteral("playbarFrame"));
    QVERIFY(scrub && stepBack && timeLbl && frameLbl);

    QVERIFY(!scrub->isEnabled());
    QVERIFY(!stepBack->isEnabled());
    QVERIFY(!timeLbl->isVisibleTo(&bar));
    QVERIFY(!frameLbl->text().contains(QStringLiteral(" / ")));

    // >1 frames with canSeekBackward() == false still disables scrub
    edge.m_count = 10;
    edge.m_duration = 500;
    edge.m_elapsed = 100;
    bar.syncFrom(&edge);
    QVERIFY(!scrub->isEnabled());
    QVERIFY(!stepBack->isEnabled());
    QVERIFY(timeLbl->isVisibleTo(&bar));
}

void PlaybackBarTest::controlsEmitExpectedSignalsAndBubbleBehavior() {
    QWidget host;
    host.resize(960, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    PlaybackBar bar(&host);
    FrameSequencePlayer player(makeSequence(15, 30));
    FrameSequenceAdapter adapter(&player);
    bar.syncFrom(&adapter);

    auto* scrub = bar.findChild<QSlider*>(QStringLiteral("playbarScrub"));
    auto* firstBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarFirst"));
    auto* backBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarStepBack"));
    auto* playBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarPlay"));
    auto* fwdBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarStepFwd"));
    auto* lastBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarLast"));
    auto* speedSeg = bar.findChild<SegmentedControl*>(QStringLiteral("playbarSpeedSeg"));
    auto* loopBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarLoop"));
    auto* exportBtn = bar.findChild<QToolButton*>(QStringLiteral("playbarExport"));
    auto* bubble = bar.findChild<QLabel*>(QStringLiteral("playbarBubble"));
    QVERIFY(scrub && firstBtn && backBtn && playBtn && fwdBtn && lastBtn && speedSeg && loopBtn
            && exportBtn && bubble);

    QSignalSpy playSpy(&bar, &PlaybackBar::playToggleRequested);
    QSignalSpy seekSpy(&bar, &PlaybackBar::seekRequested);
    QSignalSpy stepSpy(&bar, &PlaybackBar::stepRequested);
    QSignalSpy firstSpy(&bar, &PlaybackBar::firstFrameRequested);
    QSignalSpy lastSpy(&bar, &PlaybackBar::lastFrameRequested);
    QSignalSpy speedSpy(&bar, &PlaybackBar::speedPercentRequested);
    QSignalSpy loopSpy(&bar, &PlaybackBar::loopToggleRequested);
    QSignalSpy exportSpy(&bar, &PlaybackBar::exportFrameRequested);
    QSignalSpy scrubSpy(&bar, &PlaybackBar::scrubPressed);

    playBtn->click();
    firstBtn->click();
    lastBtn->click();
    backBtn->click();
    fwdBtn->click();
    exportBtn->click();
    loopBtn->click();
    loopBtn->click();
    speedSeg->setCurrentIndex(0);
    speedSeg->setCurrentIndex(2);

    QCOMPARE(playSpy.count(), 1);
    QCOMPARE(firstSpy.count(), 1);
    QCOMPARE(lastSpy.count(), 1);
    QCOMPARE(stepSpy.count(), 2);
    QCOMPARE(stepSpy.at(0).at(0).toInt(), -1);
    QCOMPARE(stepSpy.at(1).at(0).toInt(), 1);
    QCOMPARE(exportSpy.count(), 1);
    QCOMPARE(loopSpy.count(), 2);
    QCOMPARE(loopSpy.at(0).at(0).toBool(), false);
    QCOMPARE(loopSpy.at(1).at(0).toBool(), true);
    QCOMPARE(speedSpy.count(), 2);
    QCOMPARE(speedSpy.at(0).at(0).toInt(), 50);
    QCOMPARE(speedSpy.at(1).at(0).toInt(), 200);

    // Scrub press, hover bubble, leave, and seek
    const QPoint midPt(scrub->width() / 2, scrub->height() / 2);
    QMouseEvent pressEv(QEvent::MouseButtonPress, midPt, scrub->mapToGlobal(midPt),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(scrub, &pressEv);
    QCOMPARE(scrubSpy.count(), 1);
    QVERIFY(seekSpy.count() >= 1);

    QMouseEvent moveEv(QEvent::MouseMove, midPt, scrub->mapToGlobal(midPt),
                       Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(scrub, &moveEv);
    QVERIFY(bubble->isVisibleTo(&bar));
    QVERIFY(bubble->text().contains(QStringLiteral("帧")));

    QEvent leaveEv(QEvent::Leave);
    QCoreApplication::sendEvent(scrub, &leaveEv);
    QVERIFY(!bubble->isVisibleTo(&bar));
}

void PlaybackBarTest::setAccentAndTinyParentRelayout() {
    QWidget host;
    host.resize(500, 30);
    PlaybackBar bar(&host);
    FrameSequencePlayer player(makeSequence(5, 40));
    FrameSequenceAdapter adapter(&player);
    bar.syncFrom(&adapter);

    bar.setAccent(QColor(0xff, 0x55, 0x00), QColor(0x11, 0x11, 0x11));
    QVERIFY(bar.y() >= 0);

    const QImage rendered = bar.grab().toImage();
    QVERIFY(!rendered.isNull());

    host.resize(10, 100);
    bar.relayout();  // w <= 0 early return must not crash
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PlaybackBar, PlaybackBarTest)
#include "PlaybackBarTest.moc"
