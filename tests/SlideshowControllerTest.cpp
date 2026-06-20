#include "SlideshowController.h"

#include <QSignalSpy>
#include <QtTest/QtTest>

using namespace janus::ui;

namespace {
QStringList abc() { return {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}; }
}

class SlideshowControllerTest : public QObject {
    Q_OBJECT
private slots:
    void startClampsAndEmits() {
        SlideshowController c;
        QSignalSpy spy(&c, &SlideshowController::indexChanged);
        c.start(abc(), 1);
        QCOMPARE(c.index(), 1);
        QCOMPARE(c.currentPath(), QStringLiteral("b"));
        QCOMPARE(spy.count(), 1);
        c.start(abc(), 99);          // 越界钳制
        QCOMPARE(c.index(), 2);
    }
    void advanceLoopsWhenLoop() {
        SlideshowController c;
        c.setLoop(true);
        c.start(abc(), 2);           // 末张
        c.advanceForTest();
        QCOMPARE(c.index(), 0);      // 回绕
    }
    void advanceStopsAndFinishesWhenNoLoop() {
        SlideshowController c;
        c.setLoop(false);
        c.start(abc(), 2);
        QSignalSpy fin(&c, &SlideshowController::finished);
        c.advanceForTest();
        QCOMPARE(c.index(), 2);      // 停末张
        QVERIFY(!c.playing());
        QCOMPARE(fin.count(), 1);
    }
    void nextPrevWrapNoFinish() {
        SlideshowController c;
        QSignalSpy fin(&c, &SlideshowController::finished);
        c.start(abc(), 0);
        c.previous();
        QCOMPARE(c.index(), 2);      // 首→末
        c.next();
        QCOMPARE(c.index(), 0);      // 末→首
        QCOMPARE(fin.count(), 0);    // 手动翻页不触发 finished
    }
    void playPauseAndIntervalClamp() {
        SlideshowController c;
        QSignalSpy ps(&c, &SlideshowController::playingChanged);
        QVERIFY(c.playing());
        c.togglePlay();
        QVERIFY(!c.playing());
        QCOMPARE(ps.count(), 1);
        c.setIntervalSec(99);
        QCOMPARE(c.intervalSec(), 60);
        c.setIntervalSec(0);
        QCOMPARE(c.intervalSec(), 1);
    }
    void timerAutoAdvances() {
        SlideshowController c;
        c.setIntervalSec(1);
        QSignalSpy spy(&c, &SlideshowController::indexChanged);
        c.start(abc(), 0);           // 立即发一次 index 0（spy=1），启 1s 计时
        QCOMPARE(c.index(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 2, 2500);   // 自动推进一次
        QCOMPARE(c.index(), 1);
    }
};

QTEST_MAIN(SlideshowControllerTest)
#include "SlideshowControllerTest.moc"
