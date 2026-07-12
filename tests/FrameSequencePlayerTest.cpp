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
    }
};

QTEST_GUILESS_MAIN(FrameSequencePlayerTest)
#include "FrameSequencePlayerTest.moc"
