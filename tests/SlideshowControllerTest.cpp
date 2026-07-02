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
    // P15 随机顺序:一轮遍历覆盖全集不重复;当前张打头;回顺序从当前继续。
    void shuffleVisitsAllOnce() {
        SlideshowController c;
        QStringList paths;
        for (int i = 0; i < 8; ++i) paths << QStringLiteral("p%1.png").arg(i);
        c.setPlaying(false);
        c.start(paths, 3);
        c.setOrder(SlideshowController::Order::Shuffle);
        QCOMPARE(c.index(), 3);          // 洗牌后当前张不变(表首)
        QSet<int> seen{c.index()};
        for (int i = 0; i < 7; ++i) {
            c.next();
            seen.insert(c.index());
        }
        QCOMPARE(seen.size(), 8);        // 一轮全覆盖、无重复
        c.setOrder(SlideshowController::Order::Sequential);
        const int cur = c.index();
        c.next();
        QCOMPARE(c.index(), (cur + 1) % 8);   // 顺序自然衔接
    }

    void shuffleAdvanceRebuildsAtRoundEnd() {
        SlideshowController c;
        QStringList paths{QStringLiteral("a"), QStringLiteral("b"),
                          QStringLiteral("c")};
        c.setPlaying(false);
        c.setLoop(true);
        c.start(paths, 0);
        c.setOrder(SlideshowController::Order::Shuffle);
        // 循环 + 乱序:推进 9 次跨三轮不应停,索引恒有效。
        for (int i = 0; i < 9; ++i) {
            c.advanceForTest();
            QVERIFY(c.index() >= 0 && c.index() < 3);
        }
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
