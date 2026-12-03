// F18 片3a:FrameSequencePlayer 时间语义(设计 §4,一审高3 契约)——
// 帧间隔钳最小 20ms、单次 timeout 只推进一帧(0 延时不得饿死事件循环,
// 以发射速率上界断言)、有限循环播满停末帧、stop 幂等、空序列 no-op。

#include "FrameSequencePlayer.h"

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QtTest>

using janus::core::ApngFrame;
using janus::core::ApngResult;
using janus::ui::FrameSequencePlayer;

namespace {

QImage solid(QColor c) {
    QImage img(1, 1, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

ApngResult seqOf(std::initializer_list<QColor> colors, int delayMs,
                 int loopCount = 0) {
    ApngResult r;
    for (const QColor& c : colors) r.frames += ApngFrame{solid(c), delayMs};
    r.loopCount = loopCount;
    return r;
}

}  // namespace

class FrameSequencePlayerTest : public QObject {
    Q_OBJECT

private slots:
    void emitsFirstFrameOnStart() {
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black}, 20));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        QVERIFY(spy.isValid());
        p.start();
        QCOMPARE(spy.count(), 1);                       // 起播即出首帧
        QCOMPARE(spy.at(0).at(0).value<QImage>().pixelColor(0, 0),
                 QColor(Qt::white));
        QVERIFY(p.isActive());
    }

    void advancesAndLoopsInfinitely() {
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black}, 20, /*loop=*/0));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 5, 5000);   // 2 帧序列已循环过圈
        QCOMPARE(spy.at(1).at(0).value<QImage>().pixelColor(0, 0),
                 QColor(Qt::black));
        QCOMPARE(spy.at(2).at(0).value<QImage>().pixelColor(0, 0),
                 QColor(Qt::white));                        // 回卷
        QVERIFY(p.isActive());
        p.stop();
    }

    void zeroDelayClampedNoEventLoopStarvation() {
        // 0 延时序列:发射速率受 20ms 钳制约束——200ms 窗口内上界
        // ≈200/20+首帧+裕量;无钳制会到千级。单 timeout 单帧由速率上界共证。
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black, Qt::red}, 0));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        QElapsedTimer t; t.start();
        while (t.elapsed() < 200)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        p.stop();
        QVERIFY2(spy.count() <= 14,
                 qPrintable(QStringLiteral("0 延时未被钳制:200ms 内发射 %1 次")
                                .arg(spy.count())));
        QVERIFY(spy.count() >= 2);                          // 但确实在推进
    }

    void finiteLoopsStopAtLastFrame() {
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black}, 20, /*loop=*/2));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        QTRY_VERIFY_WITH_TIMEOUT(!p.isActive(), 5000);      // 播满自停
        QCOMPARE(spy.count(), 4);                           // 2 帧 × 2 圈
        QCOMPARE(spy.at(3).at(0).value<QImage>().pixelColor(0, 0),
                 QColor(Qt::black));                        // 停在末帧
        // 停止后不再发射。
        const int settled = spy.count();
        QTest::qWait(80);
        QCOMPARE(spy.count(), settled);
    }

    void stopIsIdempotentAndSilences() {
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black}, 20));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        p.stop();
        p.stop();                                           // 幂等
        QVERIFY(!p.isActive());
        const int settled = spy.count();
        QTest::qWait(80);
        QCOMPARE(spy.count(), settled);
    }

    void emptySequenceIsNoop() {
        FrameSequencePlayer p(ApngResult{});
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        QVERIFY(!p.isActive());
        QCOMPARE(spy.count(), 0);
    }

    void singleFrameEmitsOnceAndIdles() {
        // 单帧 APNG(规范允许)=静态:出首帧后不排程,不空转重发。
        FrameSequencePlayer p(seqOf({Qt::white}, 20));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        QCOMPARE(spy.count(), 1);
        QVERIFY(!p.isActive());
        QTest::qWait(60);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(p.state(), FrameSequencePlayer::State::Idle);
        // 单帧步进/seek 为 no-op(不排程不改态)。
        p.stepForward();
        p.seek(0);
        QCOMPARE(p.state(), FrameSequencePlayer::State::Idle);
        QCOMPARE(spy.count(), 2);   // seek(0) 发了一次目标帧(允许),不排程
    }

    // ---- F18 HUD 片1:播放控制扩展(暂停/seek/逐帧/变速/循环覆写) ----

    void pauseFreezesAndResumeContinues() {
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black, Qt::red}, 20));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        QSignalSpy st(&p, &FrameSequencePlayer::stateChanged);
        QCOMPARE(p.state(), FrameSequencePlayer::State::Idle);
        p.start();
        QCOMPARE(p.state(), FrameSequencePlayer::State::Playing);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 2, 5000);
        p.pause();
        QCOMPARE(p.state(), FrameSequencePlayer::State::Paused);
        QVERIFY(!p.isActive());
        const int frozen = spy.count();
        const int at = p.frameIndex();
        QTest::qWait(90);                       // 暂停期静默
        QCOMPARE(spy.count(), frozen);
        QCOMPARE(p.frameIndex(), at);
        QSignalSpy idx(&p, &FrameSequencePlayer::frameIndexChanged);
        p.resume();                             // 不重发当前帧,从下一帧继续
        QCOMPARE(p.state(), FrameSequencePlayer::State::Playing);
        QCOMPARE(spy.count(), frozen);
        QTRY_VERIFY_WITH_TIMEOUT(idx.count() >= 1, 5000);
        // 用信号载荷断言续播首帧号——活值 frameIndex() 在 QTRY 满足后可能
        // 又推进一帧(20ms 节拍 vs 50ms 轮询),按载荷判免疫该竞态。
        QCOMPARE(idx.at(0).at(0).toInt(), (at + 1) % 3);
        QVERIFY(st.count() >= 3);               // Idle→Playing→Paused→Playing
        p.stop();
        QCOMPARE(p.state(), FrameSequencePlayer::State::Idle);
    }

    void pauseDoesNotConsumeLoops() {
        // 有限 2 圈 × 2 帧:无论中途暂停多久,总发射数仍恰为 4 且停末帧
        //(圈数只随自然越过末帧递减——精确计数契约的暂停变体)。
        // flaky 修正:末帧 500ms——QTRY 满足与 pause() 之间事件循环可能
        // 再推数拍;短延时下可自然播满进 Finished,pause 变 no-op、resume
        // 变重播(+2 圈),精确计数断言被竞态击穿。长末帧把窗口拉开;
        // 坏实现(暂停消耗圈数/还魂)仍会改变总数,判别力不损。
        ApngResult seq;
        seq.frames += ApngFrame{solid(Qt::white), 20};
        seq.frames += ApngFrame{solid(Qt::black), 500};
        seq.loopCount = 2;
        FrameSequencePlayer p(std::move(seq));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 2, 5000);
        p.pause();
        QTest::qWait(120);                      // 跨过多个帧间隔
        p.resume();
        QTRY_COMPARE_WITH_TIMEOUT(p.state(),
                                  FrameSequencePlayer::State::Finished, 5000);
        QCOMPARE(spy.count(), 4);               // 恰 2×2,不因暂停多发/少发
        QCOMPARE(spy.at(3).at(0).value<QImage>().pixelColor(0, 0),
                 QColor(Qt::black));            // 停在末帧
        QTest::qWait(80);
        QCOMPARE(spy.count(), 4);               // Finished 后静默
    }

    void seekEmitsTargetOnceAndClamps() {
        FrameSequencePlayer p(
            seqOf({Qt::white, Qt::black, Qt::red, Qt::green}, 500, /*loop=*/1));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        QSignalSpy idx(&p, &FrameSequencePlayer::frameIndexChanged);
        p.start();                               // f0,长延时防自然推进干扰
        p.pause();
        p.seek(2);
        QCOMPARE(spy.count(), 2);                // 目标帧恰一次
        QCOMPARE(p.frameIndex(), 2);
        QCOMPARE(idx.last().at(0).toInt(), 2);
        QCOMPARE(p.state(), FrameSequencePlayer::State::Paused);
        p.seek(99);                              // 越界夹到末帧
        QCOMPARE(p.frameIndex(), 3);
        p.seek(-5);                              // 负值夹到首帧
        QCOMPARE(p.frameIndex(), 0);
        // seek 不消耗圈数:loop=1 从 f0 续播,自然播满仍走完整一圈剩余帧。
        p.resume();
        QTRY_COMPARE_WITH_TIMEOUT(p.state(),
                                  FrameSequencePlayer::State::Finished, 8000);
        QCOMPARE(p.frameIndex(), 3);             // 停末帧
    }

    void stepPausesEmitsOneAndWraps() {
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black, Qt::red}, 20));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        p.stepForward();                         // 播放中步进 → 先暂停
        QCOMPARE(p.state(), FrameSequencePlayer::State::Paused);
        const int afterStep = spy.count();
        QTest::qWait(70);                        // 步进后不得继续自动推进
        QCOMPARE(spy.count(), afterStep);
        p.seek(2);
        p.stepForward();                         // 末帧前进回卷首帧
        QCOMPARE(p.frameIndex(), 0);
        p.stepBackward();                        // 首帧后退回卷末帧
        QCOMPARE(p.frameIndex(), 2);
    }

    void speedScalesDelayWithClampFloor() {
        // 高速方向:延时 20ms × 400% → 5ms,须被钳回 ≥20ms——复刻
        // zeroDelayClamped 的速率上界(200ms 窗 ≤14 次)。
        // flaky 加固:上界只认 200ms 窗内快照(钳制语义);下界改 QTRY
        // 续等——负载迟滞下窗内发射可低于名义节拍,固定窗下界必偶挂,
        // 「持续推进」与窗口无关,分开断言各取所长。
        FrameSequencePlayer fast(seqOf({Qt::white, Qt::black}, 20));
        fast.setSpeedPercent(400);
        QCOMPARE(fast.speedPercent(), 400);
        QSignalSpy fs(&fast, &FrameSequencePlayer::frameChanged);
        fast.start();
        QTest::qWait(200);
        const int fastInWindow = fs.count();
        QVERIFY2(fastInWindow <= 14, qPrintable(QString::number(fastInWindow)));
        QTRY_VERIFY_WITH_TIMEOUT(fs.count() >= 2, 2000);
        fast.stop();
        // 减速方向:20ms × 50% → 40ms 生效,200ms 窗发射显著少于原速。
        FrameSequencePlayer slow(seqOf({Qt::white, Qt::black}, 20));
        slow.setSpeedPercent(50);
        QSignalSpy ss(&slow, &FrameSequencePlayer::frameChanged);
        slow.start();
        QTest::qWait(200);
        const int slowInWindow = ss.count();
        QVERIFY2(slowInWindow <= 8, qPrintable(QString::number(slowInWindow)));
        // 复核修正(低2):补下限——「首帧后定时器不再推进」的坏实现
        // 不得靠只设上限的断言蒙混过关。
        QTRY_VERIFY_WITH_TIMEOUT(ss.count() >= 3, 2000);
        slow.stop();
        // 夹取边界。
        slow.setSpeedPercent(1);
        QCOMPARE(slow.speedPercent(), FrameSequencePlayer::kMinSpeedPercent);
        slow.setSpeedPercent(9999);
        QCOMPARE(slow.speedPercent(), FrameSequencePlayer::kMaxSpeedPercent);
    }

    void loopModeOverridesSourceSemantics() {
        // 源无限 + ForceOnce:恰播一圈(2 帧)即 Finished——循环钮「关=单次」。
        FrameSequencePlayer once(seqOf({Qt::white, Qt::black}, 20, /*loop=*/0));
        once.setLoopMode(FrameSequencePlayer::LoopMode::ForceOnce);
        QSignalSpy os(&once, &FrameSequencePlayer::frameChanged);
        once.start();
        QTRY_COMPARE_WITH_TIMEOUT(once.state(),
                                  FrameSequencePlayer::State::Finished, 5000);
        QCOMPARE(os.count(), 2);
        // 源有限(1 圈)+ ForceInfinite:越过源圈数继续循环——「开=无限」。
        FrameSequencePlayer inf(seqOf({Qt::white, Qt::black}, 20, /*loop=*/1));
        inf.setLoopMode(FrameSequencePlayer::LoopMode::ForceInfinite);
        QSignalSpy is(&inf, &FrameSequencePlayer::frameChanged);
        inf.start();
        QTRY_VERIFY_WITH_TIMEOUT(is.count() >= 5, 5000);
        QCOMPARE(inf.state(), FrameSequencePlayer::State::Playing);
        inf.stop();
    }

    void finishedResumeReplaysFromStart() {
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black}, 20, /*loop=*/1));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        p.start();
        QTRY_COMPARE_WITH_TIMEOUT(p.state(),
                                  FrameSequencePlayer::State::Finished, 5000);
        QCOMPARE(spy.count(), 2);
        p.togglePlay();                          // 播满后播放 = 重播
        QCOMPARE(p.state(), FrameSequencePlayer::State::Playing);
        QCOMPARE(spy.count(), 3);                // 重播同步发首帧
        QCOMPARE(spy.at(2).at(0).value<QImage>().pixelColor(0, 0),
                 QColor(Qt::white));
        p.stop();
    }

    void firstFrameSlotCanPauseImmediately() {
        // 复核修正(高3):首帧直连槽调 pause() 必须生效——置态在发帧
        // 之前,发完按「态仍 Playing」才排程。
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black}, 20));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        connect(&p, &FrameSequencePlayer::frameChanged, &p,
                [&p]() { p.pause(); });
        p.start();
        QCOMPARE(p.state(), FrameSequencePlayer::State::Paused);
        QVERIFY(!p.isActive());
        QTest::qWait(80);
        QCOMPARE(spy.count(), 1);   // 暂停生效:首帧后静默
    }

    void midSwitchLoopModeKeepsConsumedLoops() {
        // 复核修正(中2):Infinite 期间圈数冻结,切回 Source 续用余量——
        // 已消耗圈数不得还魂。源 2 圈×2 帧:播完第一圈(2 发射)后切
        // Infinite 再切回 Source,只应再播剩余 1 圈内的帧即 Finished,
        // 绝不允许再跑接近两整圈。
        // flaky 修正(实测 4→8 击穿)+ 复核加固中1:QTRY 轮询与 pause()
        // 之间事件循环可再推数拍——延时窗口方案下暂停点仍漂移(50ms 轮询
        // 大概率落 atSwitch=4,「切回 Source 还魂圈数」的坏实现恰 +2 压线
        // 逃逸)。改第 3 次发射的直连槽内同步 pause:定点无竞态,正确实现
        // 恢复后恰 +1;还魂坏实现 +3 必被拿下,判别力完整。
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black}, 20, /*loop=*/2));
        QSignalSpy spy(&p, &FrameSequencePlayer::frameChanged);
        connect(&p, &FrameSequencePlayer::frameChanged, &p, [&p, &spy]() {
            if (spy.count() == 3) p.pause();   // 第二圈首帧上定点暂停
        });
        p.start();
        QTRY_COMPARE_WITH_TIMEOUT(p.state(),
                                  FrameSequencePlayer::State::Paused, 5000);
        QCOMPARE(spy.count(), 3);              // 暂停点恒定,无轮询漂移
        p.setLoopMode(FrameSequencePlayer::LoopMode::ForceInfinite);
        p.setLoopMode(FrameSequencePlayer::LoopMode::Source);
        const int atSwitch = spy.count();
        p.resume();
        QTRY_COMPARE_WITH_TIMEOUT(p.state(),
                                  FrameSequencePlayer::State::Finished, 5000);
        QVERIFY2(spy.count() <= atSwitch + 2,
                 qPrintable(QStringLiteral("%1 -> %2")
                                .arg(atSwitch).arg(spy.count())));
    }

    void probesReadableViaMetaProperties() {
        // E2E 经 findChild("apngPlayer") 只拿 QObject*:属性/元调用即观察点。
        FrameSequencePlayer p(seqOf({Qt::white, Qt::black, Qt::red}, 500));
        p.start();
        p.pause();
        QCOMPARE(p.property("frameCount").toInt(), 3);
        QCOMPARE(p.property("frameIndex").toInt(), 0);
        QCOMPARE(p.property("playState").toInt(),
                 int(FrameSequencePlayer::State::Paused));
        QVERIFY(QMetaObject::invokeMethod(&p, "seek", Q_ARG(int, 2)));
        QCOMPARE(p.property("frameIndex").toInt(), 2);
        QVERIFY(QMetaObject::invokeMethod(&p, "setSpeedPercent",
                                          Q_ARG(int, 200)));
        QCOMPARE(p.property("speedPercent").toInt(), 200);
        // 帧导出访问器与时长口径。
        QCOMPARE(p.frameImage(1).pixelColor(0, 0), QColor(Qt::black));
        QVERIFY(p.frameImage(99).isNull());
        QCOMPARE(p.totalDurationMs(), 1500);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(FrameSequencePlayer, FrameSequencePlayerTest)
#include "FrameSequencePlayerTest.moc"
